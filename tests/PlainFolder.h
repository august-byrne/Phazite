// SPDX-License-Identifier: AGPL-3.0-or-later
// A folder for what doesn't take every path on Linux: a socket's address, which is 107 bytes at the most, and ALSA's
// configuration, whose path ends at a space. Its own is short and has none, whatever the system's temporary folder is. It is
// deleted at the end of the test.
#pragma once

#include "TestBasics.h"

#if JUCE_LINUX || JUCE_BSD

    #include <array>
    #include <cstdlib>

namespace phazite::test
{
struct PlainFolder
{
    PlainFolder()
    {
        std::array path = std::to_array ("/tmp/phazite-XXXXXX");
        REQUIRE (mkdtemp (path.data()) != nullptr);
        folder = juce::File (juce::String (path.data()));
    }

    ~PlainFolder() { folder.deleteRecursively(); }

    juce::File folder;

    JUCE_DECLARE_NON_COPYABLE (PlainFolder)
};
} // namespace phazite::test
#endif
