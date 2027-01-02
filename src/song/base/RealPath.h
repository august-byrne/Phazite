// SPDX-License-Identifier: AGPL-3.0-or-later
// A path spelled as the file system spells it, so that two paths to one place compare alike by their text, as juce::File
// compares them (== and isAChildOf()): taken where a path comes in from outside Phazite, once.
#pragma once

#include <juce_core/juce_core.h>

namespace phazite
{
// The path as the file system spells it (std::filesystem::weakly_canonical()): its part that exists with its links and
// junctions followed and, on Windows, a short (8.3) name of a folder or a file in it given its long name
// ("C:\Users\RUNNER~1\..." as "C:\Users\runneradmin\..."); the rest as given, "." and ".." taken away. The path as given
// where the file system can't answer, and where it would turn a drive's path into a network share's (a mapped network
// drive), as the songs keep no full path to a share (WholeFile.h: readSongPath()). On Windows one of MAX_PATH characters
// or more is kept in the long form ("\\?\C:\..."), which opens it. Asked once where a path comes in: the temporary folder
// (getTemporaryFolder()), the folders the app keeps its projects, packs, presets, plug-ins and recordings in, a file
// dialog's choice, a drop, a project's file as it opens; what comes from those is spelled so already (a path read from the
// settings was written from one of them). It asks the disk, as the file dialog or the drop that gave the path just did:
// never on the audio thread.
juce::File getRealPath (const juce::File&);

// The system's temporary folder (juce::File::tempDirectory), as getRealPath() spells it: Windows' TEMP may spell it with
// short names.
juce::File getTemporaryFolder();
} // namespace phazite
