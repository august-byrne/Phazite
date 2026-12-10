// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "model/base/RealPath.h"

#include <juce_core/juce_core.h>

namespace phazite::test
{
// A file as the file system spells its path, its links followed: what a test compares with a path the model names by
// where a file really lies (an instrument's load, the SFZ reader), and the target it gives a link, as a user's own link
// names a folder. The temporary folder isn't always spelled so: GitHub's Windows runners spell theirs by its short name
// (C:\Users\RUNNER~1\...). The file itself where the file system can't say (model/base/RealPath.h: getRealPath()).
inline juce::File asTheFileSystemSpells (const juce::File& file)
{
    return getRealPath (file);
}
} // namespace phazite::test
