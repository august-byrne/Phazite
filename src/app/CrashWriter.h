// SPDX-License-Identifier: AGPL-3.0-or-later
// Where Phazite stopped, written down as it crashes, for the question that it asks the next time it opens
// (services/CrashReports.h; docs/design/privacy-licences.md). A program that crashed may hold any lock and have damaged any of
// its memory, so all that a report needs is made ready as Phazite starts, its file open among it, and the crash itself only
// writes lines: Phazite's version, the system, the day, how long Phazite was open, what happened, whether on the message
// thread, and the place of each call that led there, in its program or library, by that file's name alone. So there is nothing
// of a song in it, no path and no name. Then Phazite ends as it would have ended without this: with the system's own dump of
// it, where the computer keeps those.
#pragma once

#include <juce_core/juce_core.h>

namespace phazite
{
// Called once, on the message thread, as Phazite starts, with its version. The file, whose folder is there, is empty from then
// on until there is a crash to write, and stays empty if Phazite ends in any other way. Without effect in a build with a
// sanitizer, whose own reports say more, and where a stack can't be read (anything but Linux and Windows for x64).
void writeCrashesTo (const juce::File&, const juce::String& version);
} // namespace phazite
