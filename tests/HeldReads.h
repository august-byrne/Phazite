// SPDX-License-Identifier: AGPL-3.0-or-later
// The library's reads of folders held, as a drive asleep holds them, for tests of what shows until a folder's rows are in.
#pragma once

#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/Library.h"

#include <atomic>
#include <memory>
#include <optional>

namespace phazite::test
{
// A hold on the reads of some folders (all of them, with none named): let go of as it goes, and waited for until no read of
// the library's is under way, so that nothing reads its flag after it (a shared flag). It begins once none is under way
// either: a folder listed from the index is read from the disk as well, and a listing started under the hold would join that
// read, which nothing holds, its rows in before a test looks (known bug 290, seen twice on CI). The clock stands still
// meanwhile (HeldClock), unless the test holds it already, so that the line of a folder being read doesn't turn by itself
// into the one of a drive that isn't answering.
struct HeldReads
{
    HeldReads (const Library& l, juce::Array<juce::File> heldFolders = {})
        : library (l)
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! library.isReadingFolders(); }));

        if (! devices::Clock::isHeld())
            clock.emplace();

        library.setBeforeListing (
            [going = goOn, folders = std::move (heldFolders), inHold = holding, heldReads = held] (const juce::File& folder)
            {
                if (! folders.isEmpty() && ! folders.contains (folder))
                    return;

                ++*inHold;
                ++*heldReads;

                while (! going->load())
                    juce::Thread::sleep (1);

                --*inHold;
            });
    }

    ~HeldReads()
    {
        letGo();
        dispatchMessagesUntil ([this] { return ! library.isReadingFolders(); });
        library.setBeforeListing (nullptr);
    }

    void letGo() { *goOn = true; }
    int countHolding() const { return holding->load(); } // reads inside the hold now: in their system call, as it were
    int countHeldReads() const { return held->load(); }  // reads of the folders held, ever

    const Library& library;
    std::optional<HeldClock> clock;
    const std::shared_ptr<std::atomic<bool>> goOn = std::make_shared<std::atomic<bool>> (false);
    const std::shared_ptr<std::atomic<int>> holding = std::make_shared<std::atomic<int>> (0);
    const std::shared_ptr<std::atomic<int>> held = std::make_shared<std::atomic<int>> (0);

    JUCE_DECLARE_NON_COPYABLE (HeldReads)
};
} // namespace phazite::test
