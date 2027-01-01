// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

namespace phazite
{
// A File that another thread may be reading or asking too, copied to ask the disk through: whether it is there, its size, its
// folder made. Any thread.
//
// On Windows JUCE turns a path into UTF-16 for each such question in the memory of the path's own text, const or not, and
// moves the text to a larger piece first where there is no room. Two threads that ask through one File can then each let go
// of the old piece, and one that only copies the File can copy a piece let go of. A copy's text moves to memory of its own
// instead. JUCE workaround W83 (docs/juce-workarounds.md).
inline juce::File copyToAsk (const juce::File& shared)
{
    return shared;
}
} // namespace phazite
