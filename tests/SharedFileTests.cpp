// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "model/base/SharedFile.h"

TEST_CASE ("Asking the disk through a copy leaves the memory of the File that threads share as it is")
{
    const phazite::test::TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Four Bytes.txt");
    REQUIRE (file.replaceWithText ("four"));

    // A File whose path's memory no other holds, as a finished load's files are (SamplerInstruments.cpp).
    const juce::File shared (juce::String::fromUTF8 (file.getFullPathName().toRawUTF8()));
    const auto* before = shared.getFullPathName().toRawUTF8();
    CHECK (phazite::copyToAsk (shared).getSize() == 4);
    CHECK (phazite::copyToAsk (shared).existsAsFile());
    CHECK (shared.getFullPathName().toRawUTF8() == before);

#if JUCE_WINDOWS
    // Asked itself, it moves its text, though it is const (JUCE workaround W83). Where this fails, JUCE no longer does so, and
    // copyToAsk() can go.
    CHECK (shared.getSize() == 4);
    CHECK (shared.getFullPathName().toRawUTF8() != before);
#endif
}
