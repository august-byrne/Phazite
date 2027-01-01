// SPDX-License-Identifier: AGPL-3.0-or-later
// The stems a share link has beside its song (player/project/SharedSong.h), all in one file: each an Opus track of an MP4 file
// (OpusFile.h), exactly as long as the song, and with the sound the master gives the song (StemMastering.h), so that they
// are the song where all of them play, but for what one alone has over full scale, which is clipped. An export makes it
// (Export.h) from what was played of the song and of each stem.
#pragma once

#include "player/project/SharedSong.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <vector>

namespace phazite
{
// Writes such a file, on so many threads, this one of them. What was played is in WAV files at 48 kHz: the song as it leaves
// the master, and each stem as it reaches it, which is silent from its end on where it is the shorter one, and ends with the
// song where it is the longer. They are coded at 160 kbit/s each, or as much lower as it takes for the file to have no more
// bytes than a link takes; where even that doesn't do, it says so. How far it is, from 0 to 1, it says on this thread; told
// to stop, on any of them, it fails soon, and says so.
juce::Result writeSharedStems (const juce::File& song, const std::vector<juce::File>& stems, const juce::File& file, int numThreads,
                               const std::function<bool()>& shouldStop, const std::function<void (double)>& setProgress,
                               juce::int64 mostBytes = maxSharedStemsBytes);

// The bit rate for stems that sound for so many seconds in all and are silent for so many, in kbit/s: the highest of them
// with which they fit into so many bytes, with some room, as how well a sound packs isn't known before; or the lowest, where
// they may fit with that. 0 where they can't.
int chooseStemsBitRate (double soundingSeconds, double silentSeconds, juce::int64 mostBytes = maxSharedStemsBytes);
} // namespace phazite
