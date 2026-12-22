// SPDX-License-Identifier: AGPL-3.0-or-later
// The song as Phazite's own engine plays it: compiled into plans (engine/core/Plan.h), with what each plan points at
// and sounds on from one to the next (each track's strip and channel, each of Phazite's devices) kept by the song's
// IDs, and made anew for another sample rate or block size. Values set by hand (a device's parameter or switch, a
// channel's volume, pan, mute and solo, and a plug-in's parameter, by hand or by the plug-in itself) reach what plays
// at once, without a new plan. A playback session has one for its project (PlaybackSession.h), and a render one of its
// own. Message thread.
#pragma once

#include "devices/core/DeviceInfo.h"
#include "devices/sampler/SamplerInstrument.h"
#include "engine/audio/FileReader.h"
#include "engine/core/Plan.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/ParameterRef.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
namespace devices
{
    class Sampler;
}

class PluginInstances;
struct ClipTempo;
struct ModulatorValue;
struct PlayedClip;
struct SongModulation;
struct TrackValue;

class SongPlayer : private SongValues::Listener
{
public:
    // A song's, with its plug-ins' instances (those of its session: none play without). A sampler's instrument is taken
    // where a load holds it, never read here (a session's loads, or a render's own, which it waits for: SamplerInstruments.h).
    explicit SongPlayer (Song&, PluginInstances* = nullptr);
    ~SongPlayer() override;

    // What a render plays of the song, when not all of it through the master: one channel alone, by its ID, as it reaches
    // the master (an export's stem, model/project/Export.h); or before its fader, heard whatever its mute switch or a solo
    // says, through some of its devices and containers, by their IDs, or all of them (a freeze, a bounce:
    // model/mixer/FreezeModel.h). What feeds it plays only through it, and the master adds it up without its own devices
    // or fader.
    struct RenderOf
    {
        std::int64_t channel = 0;
        bool beforeFader = false;
        std::optional<std::set<std::int64_t>> devices {};
    };

    // What plays live, as the session sees it: whether Low Latency is on (PlaybackHost.h), and the tracks armed to record,
    // which hear their inputs (model/transport/internal/AudioRecorder.h).
    struct Live
    {
        bool lowLatency = false;
        std::set<TrackID> armed {};
    };

    // What the engine plays of the song now, at a rate and in blocks of up to so many samples: the tempo map; live, the loop
    // and the metronome (a render plays the song once, from its start, without the metronome); and its channels, with
    // their devices, plug-ins among them, their automation and the faders' and sends', into the master; or in a render, a
    // part of it.
    std::unique_ptr<engine::Plan> compile (double sampleRate, int maximumBlockSize, const std::optional<Live>& live,
                                           const std::optional<RenderOf>& of = std::nullopt);

    // Live, the audio files it plays are read ahead of the audio thread by a reading thread, and what the engine played long
    // ago is let go of after the engine's blocks pass (engine/audio/AudioFile.h); without, as in a render, each is read as it
    // is first needed and kept.
    void readLive (engine::FileReader&, const std::atomic<std::uint64_t>& blocksPlayed);

    // An instrument loaded in the background (model/devices/internal/SamplerInstruments.h), into every sampler's node that
    // names its file now, without a plan: the node a plan holds, which takes it at its next block. Message thread.
    void takeInstrument (const juce::File&, std::shared_ptr<const devices::SamplerInstrument>);

    // A render's instruments (giveInstrument()) let go of what they read from disk and no voice reads now: on the render's
    // thread, between its parts, so that a long render keeps no more than its voices read (OfflineRender.cpp).
    void letGoOfUnreadRecordings();

    // A track's or the master's volume or pan changed in place, as the song's values told it (TrackChange::mixer, TracksArea.h:
    // its value after in the song's tracks handed whole), into what plays it at once: its channel's fader, with the VCAs of
    // the plain folders it is in; a plain folder's VCA, the faders of the tracks in it (and in its folders), from the lists
    // handed. Nothing of the song is read. Whether it took something at once (what an undo's following looks at,
    // PlaybackSession.h). Never for a track added or taken out, which a plan takes.
    bool takeTracks (const std::vector<TrackChange>&, const SongTracks& now);

    // A track's mute or solo, as the song's values told it (TrackSwitchChange, TracksArea.h), into what plays it at once: what
    // is heard and which sends send (updateAudibility()), from the switches handed whole and the tracks it holds as they were
    // handed last (heldTracks), never the song. Whether it took something at once; nothing for a frozen switch or an
    // automation mode, which a plan takes.
    bool takeTrackSwitches (const std::vector<TrackSwitchChange>&, const TrackSwitches& now);

    // An entry of the devices' store that changed, as the song's values told it (SongValues::DeviceStoreChange), into what
    // plays it at once, if anything does: a plug-in's value set by hand (the value to give it: the song's, or the held one an
    // Undo of a first comes back to) set on its node; a chain's mute or solo, what its container's chains are heard as, from
    // the store as it was handed (heldStore). Whether it took something at once (what an undo's following looks at,
    // PlaybackSession.h). A plug-in's state, program, format ID and version: nothing (its instance takes them:
    // PluginInstances.h).
    bool takeStoreEntry (const SongValues::DeviceStoreChange&);

    // A device, a container or a chain changed in place, as the song's values told it (SongValues::DeviceChange: its value
    // before and after), into what plays it at once, if anything does: Phazite's own device's values that differ between the
    // two (each set on its node, the parameter's default for one set back to it) and its sounds (each pad's, oscillator's or
    // the sampler's that changed, loaded now, which the next plan doesn't load again); a container's mix; a chain's volume,
    // pan, crossover and notes; a device's switch, which needs a plan too (the delays that line the tracks up). What it took
    // at once (atOnce: what an undo's following looks at, PlaybackSession.h), whether what changed needs a plan now (its
    // switch, sidechain, type or plug-in, a plug-in's mix, a container's switch, split or kind; not a name alone), and whether
    // the values its node plays now would make its sound come later or sooner than the latency it was prepared with (the
    // plan then waits for a gesture's end). Never for a change that is no change in place (made, place), which a plan takes.
    // With the song's devices whole as they were handed with it (a chain's place among its container's).
    struct DeviceTaken
    {
        bool atOnce = false, needsPlan = false, changesLatency = false;
    };

    DeviceTaken takeDevice (const SongValues::DeviceChange&, const SongDevices& now);

    // What plays a device (by its ID), a track's strip (by its ID; 0 for the master's) and a container's chain (by its ID),
    // for what shows them (meters, editors' displays); nullptr for none.
    engine::DeviceNode* findDevice (std::int64_t id) const;
    engine::StripState* findStrip (std::int64_t id) const;
    engine::ChainState* findChain (std::int64_t id) const;

    // A parameter's automation as the plan has it, or nullptr; and its value as the engine played it last, with its
    // modulation or without (nothing for one it doesn't play). A fader's volume and a send's level are in the fader's
    // positions, as their automation is.
    const engine::Curve* findCurve (const ParameterRef&) const;
    std::optional<float> getPlayedValue (const ParameterRef&, bool withModulation) const;

    // Whether automation or modulation moves a parameter in the plan, so that its control shows what the engine played.
    bool isMoved (const ParameterRef&) const;

    // What plays a modulator or a macro (by its ID), for its editor and slot; nullptr for none.
    engine::ModulatorNode* findModulator (std::int64_t id) const;

    // A modulator's or a macro's values set by hand, its steps, its switch or a macro's value, as the song's values told it
    // (SongValues::ModulationChange::now), into what plays it at once, if anything does; the next plan takes it too.
    void takeModulator (ModulatorID, const ModulatorValue&);

    // A send's level, in decibels, as the song's values told it (SongValues::SendChange::now), into what plays it at once, if
    // anything does; the next plan takes it too.
    void takeSendLevel (DeviceID, float decibels);

    // Whether a parameter plays its value set by hand rather than its automation, while automation is written by hand
    // (AutomationWriter.h). It stays so from plan to plan, until it is written no more.
    void setWriting (const ParameterRef&, bool);

    // A plug-in's parameter set by hand, or by the plug-in itself: the value its modulation moves from, and which it plays
    // while it is written by hand.
    void takeValueSetByHand (const ParameterRef&, float value);

    // A value of an item set by hand (a device, a container, a chain, a modulator or a macro, by its ID), counted for the
    // track the plan compiled last plays it on (engine::StripState::countMoveByHand()), which plays live for a while, never
    // ahead, so that the next moves are heard at once; nothing for another item (a fader, a send: the audio device's
    // block plays those). What the song tells changed of those items counts too (takeDevice(), takeStoreEntry() for a
    // chain's switches and an Undo's or a Redo's plug-in value, takeModulator(), setWriting()); a plug-in's value its own
    // window or its process set the session counts only within the window's gesture (PlaybackSession.h).
    void countMoveByHand (std::int64_t item);

    // A sound file found written again in its place (model/engine/AudioFiles.h: FileIdentityListener), as its playback session
    // hears it: the next plan loads again the sounds of each of Phazite's own devices whose sounds name the file (a sampler's
    // sound, a drum sampler's pads', a synth's oscillators' tables), which read it as it is now, the device playing its sound
    // as it was until then; the song names the same file, and doesn't change. Whether any of its devices names it. And
    // whether its plans played a file or named a render for it (its audio clips': the next plan asks about it again).
    bool soundFileChanged (const juce::File&);
    bool playsFile (const juce::File&) const;

    // The plug-ins it plays told that nothing of them moves now, before it goes while their instances stay.
    void letGoOfPlugins();

    // What its devices were given and the audio thread has let go of since (a sound swapped out), freed now
    // (devices::Processor::releaseUnused()): its playback session asks, 30 times a second.
    void releaseUnused();

    // What plays its plug-ins made anew by the next plan, prepared again (a render prepared them for itself), while no plan
    // plays them.
    void makePluginsAnew();

    // A version's bounce compared with the song, which of the two is heard switched through its state
    // (engine/nodes/Comparison.h), in the live plans from the next on: its file, and the version's tempo map, by which each beat
    // is in it; or none. The same file again keeps the comparison as it was, its loudness so far
    // too. Its state is none while there is no comparison.
    struct Comparison
    {
        juce::File file;
        TempoMapValue tempo;
    };

    void setComparison (std::optional<Comparison>);
    engine::ComparisonState* getComparisonState() const noexcept { return comparisonState.get(); }

    // What a plan keeps from the plan before (known bugs 124 and 145: every edit read the whole song again, its devices'
    // values above all): each track's notes and audio clips, each curve, and the values set by hand of each of Phazite's own
    // devices, each kept with the values of the song it was compiled from, while what it would read now is the same
    // (KeptNotes, TrackAudio, CurveFrom and deviceFrom, below). The tests compare a plan of a player that keeps parts with a
    // fresh player's whole compile after random edits, undos, redos and songs applied (tests/PlanCheck.h: ModelFuzzTests.cpp,
    // RandomSongTests.cpp, UndoCheck.h).
    //
    // How many of Phazite's own devices had their values read from the song for a plan, how many automation curves were read,
    // and how many times the disk was asked about an audio file, by every player since the program started: for the speed
    // gates (tests/PerformanceGateTests.cpp), which count what an edit's plan reads.
    static std::uint64_t countDevicesRead() noexcept;
    static std::uint64_t countCurvesRead() noexcept;
    static std::uint64_t countFilesAsked() noexcept;

    // How many times a curve's travel was worked out for a plan (getControlTravel()), and how many clips were looked at to
    // know whether a track's notes or audio are kept, by every player since the program started: for the speed gates.
    static std::uint64_t countTravelsWorkedOut() noexcept;
    static std::uint64_t countClipsLooked() noexcept;

    // How many times a device's node had its sounds loaded (all of them, or those that changed), by every player since the
    // program started: for the tests that count a sound's loads.
    static std::uint64_t countSoundLoads() noexcept;

private:
    Song& song;
    PluginInstances* const plugins;
    double preparedRate = 0.0;
    int preparedBlockSize = 0;

    std::map<std::int64_t, std::shared_ptr<engine::DeviceNode>> devices;
    std::map<std::int64_t, std::shared_ptr<engine::ModulatorNode>> modulators;
    std::set<std::int64_t> usedModulators;
    std::set<std::pair<std::uint64_t, juce::String>> modulated;         // the parameters the plan being compiled modulates
    std::map<std::int64_t, std::shared_ptr<engine::StripState>> strips; // the master's under 0

    // Where a path takes its sound from (engine::Plan::Strip::taps): a strip, by its ID, and the point of it the sound leaves
    // at; for a drum sampler's pad on a track of its own, the sampler, by its ID, and the pad too (0 and 0 otherwise), as two
    // samplers layered on a track can each have the same pad on one.
    struct TapKey
    {
        std::int64_t strip = 0;
        engine::Plan::Strip::TapPoint point = engine::Plan::Strip::TapPoint::output;
        std::int64_t sampler = 0;
        int pad = 0;

        auto operator<=> (const TapKey&) const = default;
    };

    // What joins two: what a path goes into, by its ID (a strip; a device, for its sidechain and for its own sound held back;
    // or a container's chain, for the delay that lines it up with its container's latest), and where it comes from (ownSound,
    // in the strip's place, for a sound held back; nowhere for a chain). Each a field of its own: an ID can be so high
    // (schema::maxID) that a number made of it and the rest would not hold it.
    struct PathKey
    {
        std::int64_t into = 0;
        TapKey from {};

        auto operator<=> (const PathKey&) const = default;
    };

    // What joins paths, kept by where they join: each delay by its path; each send's level and each container's mix by their
    // IDs.
    std::map<PathKey, std::shared_ptr<engine::Delay>> delays;
    std::map<std::int64_t, std::shared_ptr<engine::SendLevel>> sendLevels;
    std::map<std::int64_t, std::vector<engine::Plan::Route>> sendModulation; // the plan being compiled's, by the sends' IDs
    std::map<std::int64_t, std::shared_ptr<engine::ContainerState>> containers;
    std::map<std::int64_t, std::shared_ptr<engine::ChainState>> chains; // each container's chain's, by its ID
    std::set<PathKey> usedDelays;                                       // every path's, those that need no delay too
    std::set<std::int64_t> usedSends, usedContainers, usedChains;

    // Each device's, container's, chain's, modulator's and macro's track, by its ID, as the plan compiled last placed it
    // (countMoveByHand()): its track's state, kept from plan to plan by the track's ID (strips), holds the count, so that a
    // device moved to another track counts on the track it plays on until the plan that moves it, and on the other after.
    std::map<std::int64_t, std::int64_t> itemTracks;

    // How long each path's delay was in the plan compiled last, by the same keys (0 for none), and the plans' delay
    // compensation, numbered (engine::Plan::alignment), which moves on when a path changes its delay.
    std::map<PathKey, int> pathLengths;
    std::uint64_t alignment = 0, departures = 0; // and the paths gone, numbered (engine::Plan::departures)
    bool compilingAfresh = false;                // no path the plan being compiled has is new to a song that plays
    bool realigned = false;                      // a path of the plan being compiled was lined up otherwise in the last
    bool compilingLive = false;                  // the plan being compiled plays live, not in a render

    // The strip each path adds its sound into, by the same keys (an input's strip, a container's chain's); and the strips
    // paths that left went into, each with when (juce::Time::getMillisecondCounter()), for a second (markWhatReadsLeaving()).
    std::map<PathKey, std::int64_t> pathDestinations;
    std::map<std::int64_t, std::uint32_t> leftInto;

    // The strips' taps: each ring, which the paths from there share, and its pad's output. And the plan being compiled's paths
    // that read one: each its tap, and whether it is new.
    struct TappedPath
    {
        TapKey tap;
        bool isNew = false;
    };

    std::map<TapKey, std::shared_ptr<engine::DelayLine>> taps;
    std::map<TapKey, std::shared_ptr<engine::PartOutput>> tapParts;
    std::map<PathKey, TappedPath> tappedPaths;

    struct PartSource
    {
        std::int64_t sampler = 0;
        int latency = 0;
    };

    // The outputs of pads on mixer channels of their own (engine/nodes/PartOutput.h), by their samplers' IDs and their pads:
    // those of this plan, by their samplers, and each one's sampler and how late it comes out of it (for its channel's delay).
    std::map<std::pair<std::int64_t, int>, std::shared_ptr<engine::PartOutput>> partOutputs;
    std::set<std::pair<std::int64_t, int>> usedPartOutputs;
    std::map<std::int64_t, std::set<int>> separatedPads; // each pad once, however many tracks name it
    std::map<const engine::PartOutput*, PartSource> partSources;
    std::set<std::int64_t> used;      // the devices the plan being compiled plays
    bool lowLatency = false;          // as the plan being compiled sees it
    std::optional<RenderOf> rendered; // what a render plays, as the plan being compiled sees it: none live

    // The audio files the plans play, by their paths and versions (getAudioFile()), and each audio clip's place in its file,
    // by its ID.
    std::map<juce::String, std::shared_ptr<engine::AudioFile>> files;
    std::map<std::int64_t, std::shared_ptr<engine::RegionState>> regions;
    std::set<juce::String> usedFiles;
    std::set<juce::String> usedSources; // by their paths: the sources of the renders the plan plays (fileKeys)
    std::set<std::int64_t> usedRegions;
    engine::FileReader* reader = nullptr;
    const std::atomic<std::uint64_t>* blocks = nullptr;

    // Without a reader (a render), each instrument a sampler plays as a render plays it, its recordings read from disk each a
    // copy of its own (makeRenderInstrument()), by the instrument loaded, made once for all the samplers that play it.
    std::map<std::shared_ptr<const devices::SamplerInstrument>, std::shared_ptr<const devices::SamplerInstrument>> renderInstruments;

    // The song's automation, each curve by its device's ID and its parameter's (those with points), as the plans play it
    // along its parameter's control's travel (getControlTravel(); one of a parameter the song hasn't from 0 to 1). Each curve
    // of the song is kept with what it was made of (curvesFrom): its points, compared by identity (comparing them by value
    // walks them, as making the curve again does), and its travel, worked out again only where what decides it
    // (CurveOwner) differs; the curve made again where its points or its travel differ from the song's now.
    using CurveKey = std::pair<std::uint64_t, juce::String>;
    std::map<CurveKey, std::shared_ptr<const engine::Curve>> curves;
    std::map<std::uint64_t, std::int64_t> faders; // each fader's track, by the fader's ID (the master's under 0)

    // What decides a parameter's travel (getControlTravel()), by the item its device's ID names (the song gives each item an
    // ID of its own: Song::makeID()): a device's form and type (its description's parameters'), and a plug-in's instance as
    // the song's session plays it (PluginInstances::getSerial(): the steps it said it has as it opened); a modulator's kind
    // (none for a macro); or, for an ID neither names, whether it is a send's and which fader it is (a track's, a VCA, the
    // master's, or none), whose travels are the same for every one of a kind (a fader's volume, a VCA's and a send's level
    // from 0 to 1 as positions, a pan from -1 to 1: describeParameter()). Compared, it is a filter that is cheap to gather:
    // where it is the same, the travel is.
    struct CurveOwner
    {
        enum class Kind : std::uint8_t
        {
            device,
            modulator,
            other
        };

        enum class Fader : std::uint8_t
        {
            none,
            track,
            vca,
            master,
            masterVCA
        };

        Kind kind = Kind::other;
        DeviceValue::Form form = DeviceValue::Form::own;
        juce::String type {};
        std::uint64_t instance = 0;
        std::optional<devices::ModulatorKind> modulator {};
        Fader fader = Fader::none;
        bool send = false;

        bool isSameAs (const CurveOwner&) const noexcept;
    };

    // Which fader each fader's or VCA's ID is, by the ID, read in one walk of the song's tracks where they aren't the value
    // they were read from last (fadersOf), for the curves' owners: so a change of the tracks walks them once, not once a curve.
    std::vector<std::pair<std::uint64_t, CurveOwner::Fader>> faderKinds; // in the IDs' order, its room kept from read to read
    SongTracks fadersOf;
    bool fadersRead = false;
    void readFaderKinds();

    struct CurveFrom
    {
        CurveValue points {};
        CurveOwner owner {};
        std::optional<devices::Travel> travel {};
    };

    std::map<CurveKey, CurveFrom> curvesFrom;
    CurveOwner findCurveOwner (const ParameterRef&) const;
    void readCurves();
    std::shared_ptr<const engine::Curve> findCurve (std::uint64_t device, const juce::String& parameter) const;
    void addFaderAutomation (engine::Plan::Strip&, const TrackValue& channelState, bool isMaster);

    // The devices whose sounds changed (SOUNDS) since the plan compiled last, as the player hears it (it listens to the song
    // itself, so that every player's plans follow it), which a node read again loads again: sounds that came whole or
    // otherwise changed under it (an undo, a song applied); those set by hand (a property of SOUNDS itself); and of those,
    // the ones its session has loaded at once (takeDevice()), which aren't loaded again. Two kinds apart, and what was
    // loaded, so that the order the song's listeners hear a change in (the player's own, the session's) doesn't matter. And
    // the devices whose sounds name a file found written again in its place (soundFileChanged()), whose sounds are loaded
    // again though their value is the same. Taken whole as a compile starts (compiling), so that a change heard meanwhile is
    // the next plan's.
    struct Changes
    {
        std::set<std::int64_t> sounds, soundsSet, soundsTaken, filesWritten;
    };

    Changes changes, compiling;

    // Each track's notes as the plans play them, by its ID, kept with what they were compiled from: each of the track's MIDI
    // clips, in its order, by its ID, with what of it the notes read (where it is, how far into its notes it starts, its
    // mute) and its notes and controllers' values, compared by identity (comparing them by value walks them, as compiling
    // them again does). In a big song a change is in one track, and its notes are many.
    struct NotesClip
    {
        ClipID id;
        BeatPosition start;
        BeatDuration length, offset;
        bool muted = false;
        ClipNotes notes;
    };

    struct KeptNotes
    {
        std::shared_ptr<const engine::NoteSequence> sequence;
        std::vector<NotesClip> from;
    };

    std::map<std::int64_t, KeptNotes> notes;
    std::set<std::int64_t> usedNotes;
    std::shared_ptr<const engine::NoteSequence> getNotes (const TrackValue& trackState);
    std::vector<NotesClip> readNotesFrom (TrackID) const;
    bool holdsNotesFrom (TrackID, const std::vector<NotesClip>&) const; // clip by clip, in place

    // The clips' and the notes' areas as this compile reads them; and the tracks (by their IDs) where they differ from those
    // the last compile read, found as the compile starts by immer's difference of the two (findTracksChanged()), which costs
    // what changed: the tracks where a clip came, went or changed, or whose clips came in another order (clipsChangedOn), and
    // those of the clips whose notes changed (notesChangedOn). Every kept part was compiled, or kept, from the last compile's
    // areas, so a track in neither keeps its notes and its audio clips unlooked at; one in either is compared clip by clip.
    SongClips clipsRead;
    NotesByClip notesRead;
    std::set<std::int64_t> clipsChangedOn, notesChangedOn;
    void findTracksChanged();

    // Nothing else of what the song's values tell marks anything for a plan: what a plan keeps is kept with the values it
    // was compiled from, which the next compile compares with the song's (above, and TrackAudio, deviceFrom below). The chord
    // lane, the MIDI links and the sections nothing a plan holds reads (the session gives the MIDI tap the links:
    // PlaybackSession.h); of the song's own, the loop and the metronome, the next compile reads (compile(): getLoop(),
    // isMetronomeOn()), which the playback session makes for a change of either (PlaybackSession.h).

    // The sends that changed (SongValues.h): the song's sends as they are now kept (heldSends), the area's value the teller
    // hands the listener; a level the session plays at once (takeSendLevel()).
    void sendsChanged (const std::vector<SongValues::SendChange>&, const std::vector<TrackID>& reordered, const SongSends& now) override;

    // The devices, containers and chains that changed (SongValues.h): the sounds of each device that came (made:
    // Changes::sounds), and of each whose sounds were set in place, its first and its last among them (soundsSet); and what
    // decides what is heard brought up to date (heldDevices). A value the session takes at once (takeDevice()).
    void devicesChanged (const std::vector<SongValues::DeviceChange>&, const std::vector<DevicePlace>& reordered,
                         const SongDevices& now) override;

    // What the devices' store changed (SongValues.h): the store as it is now kept (heldStore), which a chain's mute and solo
    // are read from.
    void deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>&, const DeviceStore& now) override;

    // The tracks that changed (SongValues.h): the song's tracks as they are now kept (heldTracks), a volume or a pan the
    // session plays at once (takeTracks()). The tracks' switches (trackSwitchesChanged()): kept (heldTracks), mute and solo
    // played at once by the session (takeTrackSwitches()), a frozen switch and an automation mode in its next plan. Nor the
    // view (tracksViewChanged()), which plays nothing.
    void tracksChanged (const std::vector<TrackChange>&, const std::vector<TrackID>& reordered, const SongTracks& now) override;
    void trackSwitchesChanged (const std::vector<TrackSwitchChange>&, const TrackSwitches& now) override;

    // What decides what is heard between plans (updateAudibility(), which a track muted or soloed asks as the song's values
    // tell it, reading nothing of the song: SongValues.h), of the tracks: the song's tracks and their switches as the last
    // compile took them (the tracks' area's, getTracksValue()), and as tracksChanged() and trackSwitchesChanged() were handed
    // them since. Copies of the values, which share what they hold; in a struct of its own (SongPlayer.cpp), so that what includes
    // this header doesn't see the tracks' values' names.
    struct HeldTracks;
    std::unique_ptr<HeldTracks> heldTracks;
    void holdTracks();                                                  // from the tracks' and the switches' areas, as the player is made
    void setChannelFrom (const SongTracks&, const TrackValue& channel); // its fader as takeTracks() takes it

    // What decides what is heard between plans (updateAudibility(), which a track muted or soloed asks as the values tell it,
    // where nothing reads the song's devices: SongValues.h), of each device: the track its sidechain listens to (0 for none)
    // and its channel (a track's ID, 0 for the master's). Read from the song's devices as the player is made, and kept as
    // devicesChanged() tells them since.
    struct HeldDevice
    {
        std::int64_t sidechain = 0, channel = 0;
    };

    std::map<std::uint64_t, HeldDevice> heldDevices;
    void holdDevices(); // from the devices' area (SongValues.h: devices), as the player is made

    // A chain's values as the song's values told them (takeDevice()), its place among its container's from the song's devices
    // handed whole (its default crossover: Containers.h, getDefaultCrossover()).
    void setChainValues (engine::ChainState&, const DeviceValue& chain, const SongDevices& all);

    // The sounds of Phazite's own device's node that differ between two values of it, loaded again (each pad's or oscillator's
    // once; a sampler's sound, or its slices alone), each from a SOUNDS element made of the value after for what it reads.
    void loadSoundsChanged (engine::DeviceNode&, const DeviceValue& was, const DeviceValue& now);

    // An instrument into a sampler: live, played live from now on (playInstrumentLive()); in a render, as a render plays it
    // (renderInstruments).
    void giveInstrument (devices::Sampler&, std::shared_ptr<const devices::SamplerInstrument>);

    // The sends that decide which of them sends (updateAudibility(), which a track muted or soloed asks as the values tell it,
    // where nothing reads the song's sends: SongValues.h): the song's sends as the last compile read them (the sends' area's
    // value, read once for the plan), and as sendsChanged() was handed them since (a send added, removed or switched before
    // its fader and then a track soloed, before the plan the first asked for). A copy of the area's value, which shares what it
    // holds.
    SongSends heldSends;

    // What decides which of a container's chains is heard (updateChainAudibility()): the store as the last compile read it (the
    // store's area's value, read once for the plan), and as deviceStoreChanged() was handed it since; and each container's
    // chains, by their IDs, in their order, as the last compile found them.
    DeviceStore heldStore;
    std::map<std::int64_t, std::vector<std::int64_t>> containerChains;

    // A track's audio clips as its strip plays them, kept from plan to plan (above): their regions, each region's clip (by
    // its ID), file (by its key in files) and the file itself; the source of each that plays a render, with its key as the
    // render was named for it (getRenderFile()); and whether every clip's file was there (one that isn't, a render not made
    // yet, is looked for again by the next plan). Kept with what it was placed from: the track's audio clips, in its order,
    // as the clips' area holds them (compared by value, as immer's values compare: by identity first, then what differs),
    // and the song's tempo map, along which they play in seconds (by value: a few entries). Made again where those differ
    // from the song's now (compared only on a track findTracksChanged() names; the disk asked about its files again where
    // its clips differ, or it had none kept: makeAudio()), for every track once the rate, the song's folders or what reads the
    // files changes, and for a track one of whose files or sources changed on the disk (isOnDiskAsKept()). A frozen track's
    // file isn't kept (it is written again in its place as the track is frozen again).
    struct TrackAudio
    {
        std::vector<engine::AudioRegion> regions;
        std::vector<std::int64_t> clips;
        std::vector<juce::String> files;
        std::vector<juce::File> played;
        std::vector<std::pair<juce::File, juce::String>> sources;
        bool whole = true;
        std::vector<ClipValue> from;
        TempoMapValue tempo;
    };

    std::map<std::int64_t, TrackAudio> audio;
    juce::String audioFolders; // the song's folders the kept tracks' files were found in
    // What this player knows of each file a plan played or named a render for (its key: its identity on the disk, from its
    // path, size and when it was written: model/engine/AudioFiles.h), by its path. The disk asked at most once for a plan
    // however many ask: for a file it doesn't know yet, the clips of a track that changed (the file a clip plays may have been
    // written again in its place), a frozen track's file and a version's bounce; for any other, only once what is known of
    // it is too old to trust (getFileIdentity(): trustFilesMilliseconds, or Phazite wrote a sound file meanwhile).
    std::map<juce::String, juce::String> fileKeys;
    std::set<juce::String> askedForPlan;
    bool filesChangedForPlan = false; // a file's key that this plan found changed (compile() makes trustedForPlan's again)
    // The tracks whose audio this plan kept, or made without asking the disk again about their files, with their elements.
    std::vector<std::pair<std::int64_t, TrackValue>> trustedForPlan;
    juce::String getFileKey (const juce::File&, bool askAgain);
    bool isOnDiskAsKept (const TrackAudio&); // each of its files and sources as the plan before knew it (getFileKey())
    std::shared_ptr<engine::AudioFile> getAudioFile (const juce::File&, bool askAgain, juce::String* key = nullptr);
    engine::AudioRegion makeRegion (std::int64_t id, std::shared_ptr<engine::AudioFile>);
    void placeRegion (engine::AudioRegion&, const ClipValue&, const PlayedClip&) const;
    template <typename Each>
    void forEachAudioClip (TrackID, Each&&) const;
    std::vector<ClipValue> readAudioFrom (TrackID) const;
    bool holdsAudioFrom (TrackID, const std::vector<ClipValue>&) const;
    TrackAudio makeAudio (const TrackValue& trackState, std::optional<ClipTempo>&, bool askAgain); // the tempo read once
    void addAudio (engine::Plan::Strip&, const TrackValue& trackState, std::optional<ClipTempo>&);
    bool addFrozenFile (engine::Plan::Strip&, const TrackValue& trackState);

    // The comparison, and what plays it from plan to plan: made anew for another rate or block size, still hearing what it
    // heard.
    std::optional<Comparison> comparison;
    std::shared_ptr<engine::ComparisonState> comparisonState;
    std::shared_ptr<engine::RegionState> comparisonRegion;
    void prepareComparison (double sampleRate, int maximumBlockSize);
    void addComparison (engine::Plan&, double sampleRate);

    // The audio device's inputs a track hears: its input, while it is armed or always hears it (RecordingModel.h).
    std::vector<int> getHeardInput (const TrackValue& trackState) const;

    std::shared_ptr<engine::StripState> getStrip (std::int64_t id);

    // What plays a device. One of Phazite's own is kept with the device's value its node's values set by hand, switch and
    // sounds were set from (deviceFrom, by its ID), compared by value (DeviceValue's ==: its maps by identity first, then
    // node by node, the entries where they differ alone); read again from the song where it differs, or where something
    // else set its node meanwhile (takeDevice(), which forgets what the node was set from).
    std::map<std::int64_t, DeviceValue> deviceFrom;
    std::shared_ptr<engine::DeviceNode> getDevice (const DeviceValue& device);
    std::shared_ptr<engine::DeviceNode> getPluginDevice (const DeviceValue& device);
    static int findParameter (const engine::DeviceNode&, const juce::String& id); // its index, or -1

    // A device's values set by hand, in its description's order, as the song holds them (DevicesValue.h: each by its index in
    // its values' map, the parameter's default for none).
    std::vector<float> readValues (const devices::DeviceInfo&, const DeviceValue& device);

    // A plug-in in a helper: the parameters whose values the engine sends it with each block, which the plan's automation
    // (but while written by hand) and modulation move.
    void tellWhatMoves (const engine::Plan::Strip&);
    std::vector<int> moved;  // the plug-in's being told
    std::set<TrackID> armed; // as the plan being compiled sees them
    // A track or a bus: where its sound goes (a bus's or a track's ID, or 0 for the master, or for nowhere:
    // TrackValue::noOutput), what it takes in (what plays into it, what sends to it, what its sidechains listen to), and
    // what of that it refuses, which would feed itself round a loop.
    struct ChannelInfo
    {
        TrackValue value {};
        std::int64_t id = 0, output = 0;
        std::vector<SendValue> sends {}; // its sends, from the song's sends read once for the plan
        std::vector<std::int64_t> needs {};
        std::set<std::int64_t> refused {};
        std::int64_t padDevice = 0; // a pad track's drum sampler, by its ID, and its pad (schema::trackPadDevice, trackPad)
        int pad = -1;
        std::int64_t padSource = 0; // the track the sampler is on

        // 0 for one that needs nothing (none of its needs among the channels, or each refused), else one past the deepest of
        // what it needs. What it takes in is among what it needs (a sidechain on a device that doesn't play is a need too), so
        // it comes after all it takes in.
        int depth = 0;

        bool refuses (std::int64_t other) const { return refused.contains (other); }
    };

    // In an order in which each comes after what it takes in (the tracks' order, each after what it needs), each with its
    // depth, and each track's sends from the song's sends given (the compile's one reading of the sends' area: SendsValue.h,
    // getSendsValue()).
    std::vector<ChannelInfo> getChannels (const SongTracks&, const SongSends&) const;
    void addInputs (engine::Plan&, engine::Plan::Strip&, std::vector<engine::Plan::Input>);
    // One for every path (none for a render's that needs none): reading a strip's tap, or with a ring of its own. One that
    // doesn't come and go with what the song routes (a device's own sound held back) never fades in as a new path does.
    std::shared_ptr<engine::Delay> getDelay (const PathKey&, int length, std::optional<TapKey> tap = std::nullopt,
                                             std::shared_ptr<engine::PartOutput> part = {}, bool comesAndGoes = true);
    void leaveOutWhatIsNotHeard (engine::Plan&); // a render's
    void finishRings (engine::Plan&);            // the taps the plan's paths read, on their strips, and the rings made
    void markWhatReadsLeaving (engine::Plan&);   // the delays whose growth would play again what paths that left added (live)
    void replace (std::shared_ptr<engine::Delay>& kept, std::shared_ptr<engine::Delay> by) const; // a path's delay
    std::shared_ptr<engine::SendLevel> getSendLevel (const SendValue&);
    // Their IDs. ownSoundDone, given, is called where the strip's own sound is whole among them (after its instrument or its
    // instrument container, or before its first effect): where a track adds what plays into it (Plan::Strip::inputsAt).
    std::vector<std::int64_t> addDevices (engine::Plan&, const std::map<std::int64_t, int>& places, const ChannelInfo&,
                                          engine::Plan::Strip&, const TrackValue& channelState, bool skipFrozen = false,
                                          const std::set<std::int64_t>* only = nullptr, const std::function<void()>& ownSoundDone = {});

    // A container on a strip, its chains' devices each added as add() adds a device; each chain's state, kept by its ID,
    // with its values set (its fader's volume and pan, its crossover, the notes it plays), and whether each is heard; and
    // a chain of the plan being compiled, by its ID, or nullptr.
    void addContainer (engine::Plan::Strip&, const DeviceValue& container, const SongDevices& all,
                       const std::function<void (const DeviceValue&)>& add);
    std::shared_ptr<engine::ChainState> getChain (const DeviceValue& chain, const SongDevices& all);
    void updateChainAudibility (std::int64_t container);
    static engine::Plan::Container::Chain* findPlannedChain (engine::Plan::Strip&, std::int64_t id);
    // A modulator or a macro as the song holds it (model/base/internal/ModulationValue.h), its node kept by its ID; and a
    // channel's own and its containers' from the song's modulation, which the compile reads once.
    std::shared_ptr<engine::ModulatorNode> getModulator (const ModulatorValue&);
    void setModulatorValues (engine::ModulatorNode&, const ModulatorValue&);
    void addModulation (engine::Plan::Strip&, const SongModulation&, const TrackValue& channelState,
                        const std::vector<std::int64_t>& deviceIDs);
    void loadSounds (engine::DeviceNode&, const DeviceValue& device);
    void updateAudibility();
};

// A file's samples as JUCE's formats read them, for the engine's reading threads (or a render's): the song's, and the
// previews' (model/engine/Preview.cpp).
std::unique_ptr<engine::SampleReader> makeSampleReader (std::unique_ptr<juce::AudioFormatReader>);
} // namespace phazite
