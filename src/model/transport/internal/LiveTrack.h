// SPDX-License-Identifier: AGPL-3.0-or-later
// The track that what is played on a MIDI keyboard or the computer keyboard goes to, and the track that a selection is about,
// which it follows (model/engine/internal/LiveInput.h).
#pragma once

#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

namespace phazite
{
// Whether live MIDI can play a track: a track, not a folder (nor the master).
bool canPlayLive (const Song&, TrackID);

// The track that live MIDI input plays, or none: none yet, one that went, or a song without a session (none that a
// ProjectContext holds).
TrackID getLiveMidiTrack (const Song&);

// The track the selection is about: the first selected track (not a folder), or else the first selected clip's, the track
// of the clip whose notes are selected, or the track of the selected devices; none for none of these.
TrackID getSelectedTrack (const Selection&);
} // namespace phazite
