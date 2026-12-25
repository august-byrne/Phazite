// SPDX-License-Identifier: AGPL-3.0-or-later
// What the tracks without a name of their own are called (the owner, 2026-12-22): after the instrument on each, by what its
// sound is called, the preset it was given last ("Warm Pad"), else the instrument ("Synth"), and an instrument container that
// was given no name by the first instrument in it; and where that name is taken already, with a number from 2 on ("Synth
// 2"), so that no two tracks read alike: taken by the tracks that have it as their own, then in the order the tracks were
// made (their IDs), so that moving a track renames none. Worked out of the song and never saved: a name follows the
// instrument as it is swapped, and goes as one is typed. A track without an instrument is called by its number ("Track 3":
// TracksValue.h, TrackOrder). Any thread, but for the song's own.
#pragma once

#include "model/base/IDs.h"
#include "model/base/internal/TracksValue.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace phazite
{
class Song;
struct SongDevices;

// A track as its name is worked out: its own name, and what the sound of its instrument is called, each empty for none.
struct TrackToName
{
    TrackID id {};
    juce::String ownName {}, sound {};
};

TrackNames makeTrackNames (std::vector<TrackToName>);
TrackNames makeTrackNames (const SongTracks&, const SongDevices&);

// What the sound of a channel's instrument is called, for its track; empty for a channel without one.
juce::String getTrackSound (const SongDevices&, TrackID);

// The song's, kept with its values (SongValues.h: keptTrackNames) and made again only once a name or an instrument is another:
// a knob turned and a clip moved make none. Valid until the next change of the tracks or the devices. Message thread.
const TrackNames& getTrackNames (const Song&);
} // namespace phazite
