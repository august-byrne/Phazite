// SPDX-License-Identifier: AGPL-3.0-or-later
// What of the song an export takes (player/project/Export.h): the time it covers, the song's or a part's, the parts there are
// to choose from, and the channels heard in it, which its stems are. Not for the UI.
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "player/project/ExportPart.h"

#include <optional>
#include <vector>

namespace phazite
{
// The song's time that an export covers: from its start to its end (model/transport/internal/Playhead.h: getSongEnd()); or a
// part's, which ends with the song at the latest unless it is exported as a loop, which is as long as it is.
BeatRange getExportRange (const Song&, const std::optional<ExportPart>& = std::nullopt);

// When what plays in the song can be heard in an export: while it covers the song, and for a part as the song has it, which
// what rings on from before is heard in, in the tailSeconds before it too, the longest a tail is exported.
BeatRange getHeardRange (const Song&, const std::optional<ExportPart>& = std::nullopt);

// Whether a channel has something to play in a part of the song: a clip of its own, or of a channel whose sound comes into it,
// however many steps on (SoundLoops.h: a bus's tracks, what plays into it or sends to it, the drum sampler's whose pad it
// plays).
bool hasSomethingToPlay (const Song&, TrackID channel, BeatRange);

// Whether a channel plays straight into the master (model/mixer/internal/Mixer.h: getOutput(); not into a bus or a track, nor
// nowhere) and is on: not muted, nor left silent by a solo.
bool reachesMaster (const Song&, TrackID channel);

// The channels that an export of stems writes a file for, by their tracks' IDs, in the mixer's order: each that reaches the
// master (reachesMaster()), a track outside a bus, a bus with the tracks in it, a track with the channels that play into it
// (Schema.h: trackOutput) as a bus is, and that has something to play while it can be heard (getHeardRange()). A plain folder
// has no sound of its own: its tracks are stems; a channel that plays into a bus or a track is in that one's stem.
std::vector<TrackID> getStemChannels (const Song&, const std::optional<ExportPart>& = std::nullopt);

// The parts there are to export: the loop, where a range was looped on purpose (Loop.h: doesLoopFollowSong()), whether or not
// looping is on, then the sections in the song's order; each only if it starts before the song ends.
std::vector<SongPart> getSongParts (const Song&);
} // namespace phazite
