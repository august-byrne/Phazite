// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the channels' sound goes, followed from one to the next (docs/design/mixer.md, "Into a track, or nowhere"): through
// outputs (TracksValue.h: findOutput()), sends, a drum sampler's pads on tracks of their own, and, where asked, the sidechains
// that listen. Phazite's engine can't play a loop, so none is made: a choice that would bring a channel's sound back to it is
// refused where it is chosen (Mixer.h: getWhyNotOutput(), getWhyNotSend()), and what another change makes into one (a track
// moved into a bus it sends to), or a file or a merge holds, is let go of by the one rule here.
#pragma once

#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/TracksValue.h"

#include <vector>

namespace phazite
{
// The tracks whose sound comes from a track, the track itself first, then in the song's order: those it feeds (the channel it
// plays into, those it sends to, its drum sampler's pads' own tracks, the tracks whose devices' sidechains listen to it), those
// they feed, and so on. A route back to any of them would make a loop.
std::vector<TrackID> getTracksFedBy (const Song&, TrackID);

// The same through what carries sound alone, not the sidechains: what an output or a send of theirs can't lead back to, as a
// loop of sound is never made, where one that comes back only through a sidechain is made and the sidechain goes. And the other
// way round: the tracks whose sound comes into a track so, the track itself first, whose sends and outputs can't be its.
std::vector<TrackID> getTracksSoundFedBy (const Song&, TrackID);
std::vector<TrackID> getTracksFeeding (const Song&, TrackID);

// What closes a loop of sound, of the values given (a song's, or a file's as the loader makes it consistent), in the order
// it is let go of. First the pads: a drum pad's own track whose sound comes back to its sampler through folders and other
// pads' tracks alone, which no edit makes, plays its pad no more, each in the song's order that would with those before it.
// Every loop left holds a saved output (Schema.h: trackOutput) or a send. Then outputs: while a channel's saved output
// leads back to it, the first such in the song's order loses it, and its sound falls back to where it is, which may close
// another, until none does. Then sends, each in the song's order (its channel's place, then its own among the channel's):
// one whose sound would come back to its channel through what is left and the sends before it goes. So none goes that
// needn't, and the same song gives the same answer on every computer.
struct SoundLoops
{
    std::vector<TrackID> pads;
    std::vector<TrackID> outputs;
    std::vector<DeviceID> sends;
};

SoundLoops findSoundLoopsIn (const SongTracks&, const std::vector<TrackID>& order, const SongDevices&, const SongSends&);

// The sends the model never makes, of the values given: on what has no sound of its own or to what has
// none (a plain folder, the master, a track that isn't there: TrackValue::hasSound()), to its own channel, or a second one from
// a channel to another (the channel's first stays).
std::vector<DeviceID> findSendsRefusedIn (const SongTracks&, const SongSends&);

// The devices whose sidechains are loops, of the values given: each that listens to a track whose sound comes from the device's
// own, one at a time in the song's order, so that of two devices listening to each other's tracks only the first lets go.
std::vector<DeviceID> findSidechainLoopsIn (const SongTracks&, const std::vector<TrackID>& order, const SongDevices&, const SongSends&);

// Takes away what a change of where sound goes has made into loops of sound (a track moved into a folder, a folder made a bus
// or plain or ungrouped, an output taken away, which lets a channel's sound fall back to its bus), by the rule above, with what
// names a send that goes (Mixer.h: forgetWhatNamesTheGone()); then the sidechains the change made loops. Joins the caller's
// undo step.
void forgetSoundLoops (Song&);

// The sidechains alone: each that a change of where sound goes has made into a loop hears the sound passing through its device
// again, as deleting the track it listens to turns it off. Joins the caller's undo step.
void forgetSidechainLoops (Song&);
} // namespace phazite
