// SPDX-License-Identifier: AGPL-3.0-or-later
// Sidechains (docs/design.md, section 9): a device that listens to another track's sound rather than to the sound
// passing through it, such as a compressor that turns a bass down while the kick plays ("ducking"). Phazite's devices
// that have one say so (devices/core/DeviceInfo.h); a plug-in has one if it has inputs for one. The source keeps
// feeding the sidechain while muted, so a muted "ghost" kick can still duck the bass. The song holds the track each device
// listens to (Schema.h: deviceSidechain).
#pragma once

#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/TracksValue.h"
#include "model/mixer/SidechainChoice.h"

#include <string_view>
#include <vector>

namespace phazite
{
// The tracks whose sound comes from a track, the track itself first: those it feeds (the channel it plays into, a bus or a
// track: TracksValue.h, findOutput(); the returns it sends to, the tracks whose devices' sidechains listen to it), those
// they feed, and so on. A route back to any of them would make a loop.
std::vector<TrackID> getTracksFedBy (const Song&, TrackID);

// The same through what carries sound alone (the channels sound plays into, sends, a drum pad's own track), not the
// sidechains: what an output or a send can't lead back to (getOutputChoices(), setSavedOutput(), addSend()), as a loop of
// sound is never made, where one that comes back only through a sidechain is made and the sidechain goes.
std::vector<TrackID> getTracksSoundFedBy (const Song&, TrackID);

// Whether a device has a sidechain to route a track into: one of a channel's or of a container's chain, alike.
bool hasSidechain (const Song&, DeviceID);

// The tracks a device's sidechain can listen to, in the song's order: every track with sound of its own (a track, a return
// or a bus, not a plain folder, which only scales its tracks' volumes) but the device's own and those whose sound comes from
// the device's track (through a bus, a send or another sidechain), which would make a loop.
std::vector<TrackID> getSidechainSources (const Song&, DeviceID);

// The track a device's sidechain listens to, or none when it listens to the sound passing through it; and the same, with
// its name and colour, as the Devices view and the mixer show it.
TrackID getSidechainSource (const Song&, DeviceID);
SidechainChoice describeSidechainSource (const Song&, DeviceID);

// Whether a device hears the track its sidechain listens to now, as the mixer shows it (a stripe of the track's colour, a
// link to its channel): one that has a source does, but Phazite's compressor only while it compresses or ducks; shaping
// transients (its Transient mode), it hears its own sound, its key kept for when it compresses or ducks again. And whether
// a change of a value set by hand of one of Phazite's own devices, by its type and its parameter's index among its
// description's, turns that on or off, as the compressor's mode does: what the devices' area asks of each value
// that changed (model/base/internal/DevicesArea.h: DeviceChange::sidechainSwitched), so that no listener reads a device's type.
bool hearsSidechain (const Song&, DeviceID);
bool switchesSidechain (std::string_view typeID, int parameterIndex);

// Every track but one, in the song's order, with its colour, and why a device on that one couldn't listen to it: its sound
// comes from that track, which would make a loop (getSidechainSources()), or it is a plain folder, with no sound of its own.
// With none, every track, as a device on the master hears them. describeSidechainChoices() gives them for a device's
// sidechain, if it has one.
std::vector<SidechainChoice> describeTracksToListenTo (const Song&, TrackID listener);
std::vector<SidechainChoice> describeSidechainChoices (const Song&, DeviceID);

// Makes a device's sidechain listen to a track, one of getSidechainSources(), or with none to the sound passing through
// it, as one undo step. Phazite's compressor still as it was made but for its mode ducks under the track chosen, in the
// same step (its Duck mode), set up to pump under a kick (one set its own way keeps its mode, and compressing is keyed by
// the track): from -14 dB, 14 dB down, in 1 ms, held 120 ms from the
// hit and while the key stays over -14 dB, and back in a straight line over 80 ms; hearing only 60 to 150 Hz when the source
// plays a drum sampler, its kick's body, so that a long kick's boom doesn't hold it down through the beat and the snare,
// clap and hats don't move it. Phazite's multiband, still as it was made, ducks its lows under it. Phazite's vocoder plays
// the track as its carrier (Track).
void setSidechainSource (Song&, DeviceID, TrackID source);

// Puts Phazite's compressor after a track's effects, ducking under another track (setSidechainSource(): its Duck mode), as
// one undo step ("Duck Bass Under Kick"). Returns the compressor, or none when the key would make a loop.
DeviceID duckUnder (Song&, TrackID ducked, TrackID key);

// Points the sidechains that listen to these tracks, or to tracks inside them, back at the sound passing through each
// device: for tracks about to be deleted. Joins the caller's undo step.
void forgetSidechainSources (Song&, const std::vector<TrackID>& tracks);

// The same for the sidechains that listen to a bus itself, as it becomes a plain folder, with no sound of its own
// (Buses.h: makePlainFolder()), or as it goes, its tracks staying (ungroupFolder()). Joins the caller's undo step.
void forgetSidechainsOfBus (Song&, TrackID bus);

// Points the sidechains that a change of where sound goes has made into loops back at the sound passing through each
// device: each that listens to a track whose sound now comes from the device's own, as a track moved into the bus it listens
// to, or a send to the return it listens to, makes it. Phazite's engine can't play a loop, and the device's picker would go on
// naming what it no longer hears (FL Studio refuses such a routing; deleting a track a sidechain listens to turns it off
// alike). Joins the caller's undo step.
void forgetSidechainLoops (Song&);

// The devices whose sidechains are loops by the same rule, of the values given (a file's song's, as the loader makes it
// consistent: model/project/internal/SongLoader.h): its tracks and their order, its devices' own fields and its sends.
std::vector<DeviceID> findSidechainLoopsIn (const SongTracks&, const std::vector<TrackID>& order, SongDevices, const SongSends&);

// The channels whose saved outputs (Schema.h: trackOutput) close a loop of sound, of the values given (a song's, or a file's
// as the loader makes it consistent), in the order they are let go of: while a channel's output leads back to it (through
// outputs, buses, sends and drum pads' own tracks), the first such in the song's order loses it, and its sound falls back to
// where it is (findOutput()), which may close another, until none does. Every loop of sound but one of returns sending to
// each other holds a saved output (a bus is no folder inside itself, and a return's sound goes on only through one or a
// send, which only a return takes in), so none of those is left; those of returns are findSendLoopsIn()'s. None for a song
// without one.
std::vector<TrackID> findOutputLoopsIn (const SongTracks&, const std::vector<TrackID>& order, const SongDevices&, const SongSends&);

// Takes away, by that rule, the saved outputs that a change of where sound goes has made into loops (a track moved into a
// folder, a folder made a bus or plain or ungrouped, an output taken away, which lets a channel's sound fall back to its
// bus), then the sidechains such a change made loops (forgetSidechainLoops()). Joins the caller's undo step.
void forgetOutputLoops (Song&);

// The sends of returns that send to each other round a loop, which no edit makes (a send that would is refused) but a file or
// a merge of two lines can (one side's Reverb sending to Delay, the other's Delay to Reverb), of the values given: while a
// return's send reaches it again through returns' sends, the first such send in the song's order (its return's place, then
// its own in the return's list) goes, until none does. None for a song whose returns send nowhere.
std::vector<DeviceID> findSendLoopsIn (const SongTracks&, const std::vector<TrackID>& order, const SongSends&);

// Takes those sends away, with what names them (Mixer.h: forgetWhatNamesTheGone()), as a merge, a version or a line applied
// does (model/versions/internal/ApplySong.h: removeBrokenReferences()); how many. Joins the caller's undo step.
int forgetSendLoops (Song&);

} // namespace phazite
