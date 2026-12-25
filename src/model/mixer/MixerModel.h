// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixer as the UI shows it (docs/design.md, section 8), by IDs and plain values: its channels in their order, what
// each is and holds and where its sound goes, and the handles its controls change things through. Each function takes
// the open project's context and gives nothing, or does nothing, for an ID of something that is gone. The changes are
// undo steps of their own, named as the functions in Mixer.h name them, unless they say otherwise.
#pragma once

#include "DeviceType.h"
#include "LevelSource.h"
#include "MixHandle.h"
#include "model/base/IDs.h"
#include "model/base/TrackColours.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/ParameterHandle.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
class ProjectContext;

//==============================================================================
// The channels, a strip each: the tracks in the song's order, as the playlist shows them, folders before the tracks in them.
std::vector<TrackID> getMixerChannels (const ProjectContext&);

enum class ChannelKind
{
    track,      // a track: an instrument or audio, what others play into it and send to it, effects, sends
    bus,        // a folder whose tracks' sound mixes through its own effects, fader and meter
    plainFolder // a folder that only scales its tracks' volumes, with no sound of its own
};

struct Channel
{
    TrackID id;
    juce::String name;
    TrackColourKey colour {}; // its own, or its row's in the palette (the window draws its look's hue)
    ChannelKind kind = ChannelKind::track;
    bool hasEffects = false;        // a bus with effects stays one
    bool needsInstrument = false;   // it has notes but no instrument to play them
    bool hasOutput = true;          // false for one that plays nowhere of its own (setNoOutput()), and for a plain folder
    juce::String output;            // the name of the channel its sound goes into (a bus, or a track); empty for the master
    TrackColourKey outputColour {}; // and its colour
    int tracksInside = 0;           // a folder's: the tracks in it and in its folders, those folders not counted

    // Every field compared: two reads of a channel that didn't change are equal, so a view that keeps the one it showed
    // shows it again only when it differs.
    bool operator== (const Channel&) const = default;
};

std::optional<Channel> getChannel (const ProjectContext&, TrackID);

// Whether one channel's sound reaches another's: through a send to it, or by playing into it (a bus it is in, or the
// channel its saved output names, a track or a bus, and on from there).
bool feeds (const ProjectContext&, TrackID from, TrackID to);

// The channel the lower panel shows for want of one chosen (getShownChannel()): the selected track; or the track of the
// selected clips, notes or devices; or the track live MIDI plays; or else the first track that holds clips, or the first; the
// master's ID in a song without tracks.
TrackID getInspectedChannel (const ProjectContext&);

// The channel the selection names: the first selected device's (the master's is an empty ID), else the first selected track,
// in the playlist's order, whatever it is (a folder too), or the master where it is selected (an empty ID again); nothing while
// it names none.
std::optional<TrackID> getSelectedChannel (const ProjectContext&);

// The one track the lower panel shows (docs/design/window.md, "The lower panel shows one track"): the clip editor's track and
// the Devices view's channel alike, which its tab row names once and the playlist's headers and the mixer's strips light while
// it isn't selected itself. What the selection names chooses it: a selected device's channel (the master's is an empty ID);
// else, with clips selected, the track of the clip the clip editor edits (the clip new notes go into, where it is one of
// them; else the first MIDI clip, or with none the first audio clip, in the playlist's order); else the first selected track,
// a folder or the master too. With notes, automation points, sections or nothing selected, the track chosen last:
// the channel the selection named last, or the track the clip editor moved to on its own since (followClipEditor()), while it
// is there. Else, as a project opens, or once the one chosen is gone (its adding undone), the inspected channel
// (getInspectedChannel()). Nothing without a project. A read, which changes nothing: what it reads is written as the selection
// changes and as the clip editor moves (model/project/internal/ProjectContext.h: LowerPanelChoice).
std::optional<TrackID> getShownChannel (const ProjectContext&);

// The lower panel's track as the selection or the clip editor chose it (getShownChannel()): nothing while the panel shows the
// inspected channel for want of one.
std::optional<TrackID> getChosenChannel (const ProjectContext&);

// The clip the clip editor edits, as it moved on its own, not as the selection asked: the clip new notes go into, after a press
// or a note drawn in another of the clips the piano roll shows (with a Zoom or a Slice click too); notes of other clips
// selected again; a clip opened by a double-click; the clip it shows moved to another track. Its track is the one chosen last
// (getShownChannel()), unless a device or a track is selected; with clips selected, it is their track where it is one of
// them. Where the lower panel's track is another as a result, the selection's listeners are told, as the views that show it
// follow the selection. Nothing for what isn't a clip on a track.
void followClipEditor (ProjectContext&, ClipID);

//==============================================================================
// A volume's value as its fader moves it, a position from 0 to 1, and the level in decibels that it stands for.
float faderPositionToDecibels (float position);
float decibelsToFaderPosition (float decibels);

// A channel's controls. A plain folder's volume scales its tracks' volumes; it has no pan of its own.
ParameterHandle getVolume (ProjectContext&, TrackID);
ParameterHandle getPan (ProjectContext&, TrackID);

// A channel's level, after its fader, for its meter: nothing to measure for a plain folder, which has no sound of its own.
LevelSource getLevel (ProjectContext&, TrackID);

// The inspector's edits of several tracks together, as its edits of clips (model/arrangement/AudioClipModel.h:
// changeClips()): steps of their own ("Change Volume", "Change Pan"), unless a gesture is open, whose one step they join. A
// volume in decibels, a pan from -1 to 1. Changed by an amount, each track's changes by it, kept within its range: a track that
// is silent (its fader all the way down) stays so while another is heard, and none falls silent, so that all come back as they
// went. Set to a value, each becomes it. A plain folder has no pan, which stays none.
enum class TrackProperty
{
    volume,
    pan
};

std::optional<double> getTrackProperty (ProjectContext&, TrackID, TrackProperty); // nothing for one it hasn't
void changeTracks (ProjectContext&, const std::vector<TrackID>&, TrackProperty, double amount);
void setTracksTo (ProjectContext&, const std::vector<TrackID>&, TrackProperty, double value);

ParameterHandle getMasterVolume (ProjectContext&);

// What the master plays, after its fader.
LevelSource getMasterLevel (ProjectContext&);

struct MuteSolo
{
    bool muted = false, soloed = false;
    bool silencedBySolo = false; // other tracks' solos keep it quiet

    friend bool operator== (const MuteSolo&, const MuteSolo&) = default;
};

std::optional<MuteSolo> getMuteSolo (const ProjectContext&, TrackID); // nothing for a track that is gone

// Not undo steps, as in many DAWs (model/arrangement/internal/Tracks.h).
void toggleMute (ProjectContext&, TrackID);
void toggleSolo (ProjectContext&, TrackID);      // along with the tracks soloed already
void toggleSoloAlone (ProjectContext&, TrackID); // alone, or unsolo it

void setMixedAsBus (ProjectContext&, TrackID, bool); // a folder's bus switch

//==============================================================================
// Devices, in slots: a track's instrument, then its effects; the master's effects (with an empty ID).
struct DeviceSlot
{
    DeviceID id {};
    juce::String name {};
    bool isOn = true;
    bool hasMix = false;         // an effect's mix (getMix())
    double latencySeconds = 0.0; // how late its sound comes out
    bool isContainer = false;    // a container (ContainerModel.h): of effects, or an instrument container
    bool isInstrument = false;   // an instrument (a track's, or an instrument container's chain's) or an instrument container

    // A plug-in: its own controls are in a window of its own (showDeviceWindow()). Phazite's own devices show whole in the
    // Devices view, and in a window of their own too when the user wants (popsOut); containers only there.
    bool opensWindow = false;
    bool popsOut = false;
    bool windowOpen = false; // one of Phazite's own devices, in its window now (isDeviceWindowOpen() also tells a plug-in's)

    // Its sound is in its track's frozen file (FreezeModel.h): its controls are off, and its window shut, until the track
    // is unfrozen.
    bool frozen = false;

    // A plug-in whose helper went (a crash, or a hang it was ended for), or that crashed its helper as it loaded: it plays
    // nothing (an effect silences its sound) until it is reloaded (reloadDevice()). And one still loading, in the background
    // (as its project opened, as it was added or brought back by an undo, or as it is reloaded), silent in its place until it
    // has (known bug 166).
    bool crashed = false;
    bool loading = false;

    // A plug-in whose load ended without it for another reason than a crash or its not being installed here (its helper
    // didn't start, it took too long): it plays nothing until it is reloaded, as a crashed one, which its slot shows it as,
    // with why it didn't load (its load's words).
    bool didntLoad = false;
    juce::String whyNotLoaded {};

    // It can listen to another track (a sidechain): the one it hears, if any, with its name and colour (none for Phazite's
    // compressor while it shapes transients, its key kept for when it compresses or ducks: internal/Sidechain.h,
    // hearsSidechain()). A container has none of its own: its sidechain is the first that one of its devices hears.
    bool hasSidechain = false;
    SidechainChoice sidechain {};

    // Every field compared, as Channel's. Written out, not defaulted: a defaulted one would compare the latency with a
    // floating-point ==, which GCC's -Wfloat-equal refuses.
    bool operator== (const DeviceSlot&) const noexcept;
};

std::optional<DeviceSlot> getInstrument (const ProjectContext&, TrackID);
std::vector<DeviceSlot> getEffects (const ProjectContext&, TrackID);
bool canHoldInstrument (const ProjectContext&, TrackID); // a track, not a folder

// Whether an instrument dropped on a track goes on it, in place of its instrument, by the rule that places it
// (internal/Mixer.h: takesInstrument()): a track of the playlist's that isn't a folder and holds no audio
// clips; a frozen one too, which then plays live again. Otherwise it goes on a new track below it (addDeviceTo(), and an SFZ
// instrument's addInstrumentTrack()), as the playlist says while one is dragged over it. False without a song.
bool takesInstrumentDropped (const ProjectContext&, TrackID);

// Whether an SFZ instrument dropped on a device's line in the Devices view goes on that device: a Sampler's, on any track, a
// frozen one too, which then plays live again, as on the playlist. False for any other device, one gone, or without a song.
bool takesInstrumentOn (const ProjectContext&, DeviceID);

// A plug-in's key parameters, which the Devices view shows while it shows, its own controls being in its window; none
// for Phazite's own devices, whose editors show them all, or a container, which shows its macros.
std::vector<ParameterHandle> getKeyControls (ProjectContext&, DeviceID, int maximum);
MixHandle getMix (ProjectContext&, DeviceID);

// These reach devices in containers too (ContainerModel.h), and move one among its container's devices. An instrument has
// no switch of its own and stays on (its track's switch mutes it).
void setDeviceOn (ProjectContext&, DeviceID, bool);
void moveEffect (ProjectContext&, DeviceID, int places); // earlier (negative) or later among its channel's effects
void removeDevice (ProjectContext&, DeviceID);

// "Replace Reverb with Delay": an effect taken out for a new one of another type, in its place among its channel's
// effects or its container's devices, as one undo step. (A track's instrument is replaced by chooseInstrument().)
void replaceEffect (ProjectContext&, DeviceID, const DeviceType&);

// Remove and Replace as a device's menu does them: once the plug-ins that said they changed have given their states
// (ProjectContext::withPluginStates()), where the device that goes is a plug-in or a container that holds one, so that an
// Undo brings it back as it played; at once otherwise.
void removeDeviceWithPluginStates (ProjectContext&, DeviceID);
void replaceEffectWithPluginStates (ProjectContext&, DeviceID, const DeviceType&);
// A device's window (DeviceSlot::opensWindow, popsOut), shown, or brought to the front if it shows; and whether it shows
// (its close button puts it back into the Devices view). Nothing for a device without one. A plug-in's shows once its
// editor is made, which its helper is asked for without waiting (known bug 166), once the plug-in has loaded if it still
// loads: meanwhile its window is opening (a second show changes nothing; closing it, or the device going, drops it).
void showDeviceWindow (ProjectContext&, DeviceID);
bool isDeviceWindowOpen (const ProjectContext&, DeviceID);
bool isDeviceWindowOpening (const ProjectContext&, DeviceID);

// A crashed plug-in (DeviceSlot::crashed) loaded again, in a new helper, from the state it last had, as it was, or one that
// didn't load (DeviceSlot::didntLoad) loaded again from the song: not an undo step, as nothing of the song changes. In the
// background (known bug 166): the device shows it loading meanwhile, and then is called on the message thread once it has
// reloaded (nothing) or failed (why). Nothing is called for a device that is neither, or that goes (or whose project
// closes) first.
void reloadDevice (ProjectContext&, DeviceID, std::function<void (std::optional<juce::String> problem)> then);

// Whether its last reload opened it from the settings the project holds, rather than from those it had as it crashed: it
// crashed again soon after the reload before, from its own (PluginInstances::reload()), which its notice says; the next tries its own.
bool wasReloadedFromProject (ProjectContext&, DeviceID);

// One of Phazite's own devices, for its editor (model/devices/DeviceHandle.h); a handle of nothing for another device.
DeviceHandle getDeviceHandle (ProjectContext&, DeviceID);

// The channel a device is on, the devices in its containers included: a track, or an empty ID for the master; nothing
// for a device that is gone.
std::optional<TrackID> getDeviceChannel (const ProjectContext&, DeviceID);

// What can be added, and adding it (Mixer.h): an instrument for a track, in place of the one it had; an effect after a
// channel's effects (the master's, with an empty ID); and a device dropped from the browser, where addDeviceTo() puts it,
// with whether anything was added.
std::vector<DeviceType> getDeviceTypes (const ProjectContext&);
void chooseInstrument (ProjectContext&, TrackID, const DeviceType&);
void chooseInstrumentWithPluginStates (ProjectContext&, TrackID, const DeviceType&); // the same, as Remove waits
void addEffect (ProjectContext&, TrackID, const DeviceType&);
bool addDeviceTo (ProjectContext&, TrackID, const DeviceType&);

//==============================================================================
// What comes into a channel from others: each send to it and each saved output that names it, in the song's order; not a
// folder's own tracks, which are in it.
struct Feeder
{
    TrackID from {};
    juce::String name {};
    DeviceID send {}; // none for its output

    bool operator== (const Feeder&) const = default;
};

std::vector<Feeder> getFeeders (const ProjectContext&, TrackID);

// The name of the track whose drum sampler a pad's own track plays a pad of (model/devices/internal/DrumKit.h), whose sound
// comes into it as an instrument's does; empty for any other track.
juce::String getPadSourceName (const ProjectContext&, TrackID);

// A channel's sends, each to a track or a bus, in the order they were made: a copy of its sound at a level of its own, after
// its fader or before it, beside what goes on through its output.
struct Send
{
    DeviceID id {};
    TrackID to {};
    juce::String name {}; // of the channel it goes to, and its colour
    TrackColourKey colour {};
    bool preFader = false;

    bool operator== (const Send&) const = default;
};

std::vector<Send> getSends (const ProjectContext&, TrackID);
ParameterHandle getSendLevel (ProjectContext&, DeviceID);
void setPreFader (ProjectContext&, DeviceID, bool);
void removeSend (ProjectContext&, DeviceID);

// The channels one can be joined to by a send, from either end, each with whether it is already and, for one that can't be,
// why ("its sound goes into Lead"), as what would bring a channel's sound back to it is never made. Where a channel can send:
// those that are sent to already first, as a reverb's track is what the next track sends to, then the rest, each in the song's
// order. And whom a channel can take in, in the song's order: one that comes in by its output, as a bus's track does, is
// connected, and says so, since that isn't a send's to undo. Neither lists the channel itself, nor a plain folder.
struct ConnectionChoice
{
    TrackID channel {};
    juce::String name {};
    TrackColourKey colour {};
    bool connected = false;
    juce::String whyNot {}; // empty where it can be chosen

    bool operator== (const ConnectionChoice&) const = default;
};

std::vector<ConnectionChoice> getSendChoices (const ProjectContext&, TrackID from);
std::vector<ConnectionChoice> getSourceChoices (const ProjectContext&, TrackID to);

// Each one undo step, nothing where it can't be made: a send to a channel, after the fader, at -6 dB ("Add Send"); one to a new
// track, empty, or holding an effect it is named after, which plays nothing but the effect ("Add Reverb Send"). The new tracks
// go last, and are returned.
void addSendTo (ProjectContext&, TrackID from, TrackID to);
TrackID addSendToNewTrack (ProjectContext&, TrackID from);
TrackID addSendToNewTrackWith (ProjectContext&, TrackID from, const DeviceType&);

//==============================================================================
// Where a channel's sound goes (docs/design/mixer.md, "Where the sound goes"): to the master; into a folder's bus, which a
// track or a bus gets into by going into the folder, as the playlist shows it; into a track, which adds it to its own sound
// before its effects (its saved output: Schema.h, trackOutput); or nowhere, so that it is heard only through its sends. The
// master, the buses, then the tracks, each in the song's order, then none; one whose sound comes back to the channel with why
// not ("its sound goes into Lead"), shown greyed.
struct OutputChoice
{
    enum class Kind
    {
        master,
        bus,
        track,
        none
    };

    TrackID channel; // a bus or a track, no ID for the master and for none
    juce::String name;
    Kind kind = Kind::master;
    bool chosen = false;
    juce::String whyNot {};   // empty where it can be chosen
    TrackColourKey colour {}; // a bus's or a track's

    bool operator== (const OutputChoice&) const = default;
};

std::vector<OutputChoice> getOutputChoices (const ProjectContext&, TrackID); // nothing for a plain folder or the master
bool canChooseOutput (const ProjectContext&, TrackID);                       // a track or a bus

// A step of its own, "Change Output", nothing for a choice that is greyed or chosen already. A track or a bus: into a bus,
// it goes to the end of the bus's folder (in it already, it stays); to the master, out of its buses, after the outermost;
// either takes away a saved output. Into a track, a saved output: it stays where it is, as it does with no output.
void setOutput (ProjectContext&, TrackID, TrackID output);
void setNoOutput (ProjectContext&, TrackID);

//==============================================================================
// A device's sidechain (docs/design.md, section 8), Phazite's own or a plug-in's: whether it has one, every track but its
// own with why it can't listen to one whose sound comes from its own, the one it listens to (none: the sound passing
// through it), and choosing one, as one undo step (Phazite's compressor still as it was made ducks under it then, set
// up to duck, one set its own way is keyed by it, and its vocoder plays the track as its carrier: internal/Sidechain.h).
bool hasSidechain (const ProjectContext&, DeviceID);
std::vector<SidechainChoice> getSidechainChoices (const ProjectContext&, DeviceID);
TrackID getSidechainSource (const ProjectContext&, DeviceID);
void setSidechainSource (ProjectContext&, DeviceID, TrackID source);

// Ducking a track, or a bus, under another track, as one undo step ("Duck Bass Under Kick"): Phazite's compressor after
// its effects, its sidechain listening to the other. The tracks it can duck under: every track but itself, with why not
// one whose sound comes from it; none for a plain folder, which has no effects. Returns the compressor.
std::vector<SidechainChoice> getDuckUnderChoices (const ProjectContext&, TrackID ducked);
DeviceID duckUnder (ProjectContext&, TrackID ducked, TrackID key);

//==============================================================================
// How much of each block's time a channel's devices take to process, from 0 to 1, each device's (its containers' devices
// included): what a strip's CPU meter shows, as Phazite's engine plays them (0 while it doesn't play the project). Read
// it from a timer.
float getCpuLoad (const ProjectContext&, TrackID);

// The channels whose devices take the most of it now, the master's among them, the most first: so many at most, each a percent
// at least. So that the track to freeze is found (the CPU's item in the status bar names them).
struct ChannelLoad
{
    juce::String name;
    float load = 0.0f;
};

std::vector<ChannelLoad> getHeaviestChannels (const ProjectContext&, size_t most);

//==============================================================================
// What links the channels (docs/design.md, section 8), which the mixer outlines from the selection: where each channel's
// sound goes (its bus, a track its saved output names, or the master; nowhere for one without an output), its sends, and the
// sidechains that hear it
// (not a compressor's key while it shapes transients).
struct Connection
{
    enum class Kind
    {
        output,
        send,
        sidechain
    };

    Kind kind = Kind::output;
    TrackID from {};    // the channel whose sound it carries
    TrackID to {};      // a bus, a track, or the channel of the device that listens; none for the master
    DeviceID device {}; // a send, or the device whose sidechain listens

    bool operator== (const Connection&) const = default;
};

std::vector<Connection> getConnections (const ProjectContext&);

//==============================================================================
// The master's loudness as streaming services measure it (EBU R 128), each reading until there is enough to measure.
struct Loudness
{
    std::optional<float> momentary, shortTerm, integrated; // LUFS
    std::optional<float> truePeak;                         // dBTP
};

std::optional<Loudness> getLoudness (const ProjectContext&); // nothing while Phazite's engine doesn't play the project
void resetLoudness (ProjectContext&);

//==============================================================================
// Delay compensation (docs/design.md, section 20): how long all of the song's sound waits so that every track's comes out
// with the latest device's, what is played live too; none while low latency is on, which turns it off. And the devices
// that look ahead, switched on, latest first, each named with its channel ("Limiter on Master") and its latency.
struct DelayCompensation
{
    double seconds = 0.0;
    std::vector<std::pair<juce::String, double>> devices;
};

DelayCompensation getDelayCompensation (const ProjectContext&);

// The seconds alone, as the engine has them while it plays the project (none otherwise, and none with low latency),
// without the song gone through: what a display that looks many times a second asks, to work the whole out again only
// once this has changed (a plug-in that said its latency late, Low Latency switched).
double getEngineDelaySeconds (const ProjectContext&);
} // namespace phazite
