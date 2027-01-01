// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/PlaybackSession.h"
#include "internal/PlaybackHost.h"
#include "model/base/ParameterRef.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/TracksArea.h"
#include "model/commands/internal/Undo.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "player/engine/internal/AudioIO.h"
#include "player/transport/internal/AudioRecorder.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Take.h"
#include "player/transport/internal/TakeJournal.h"

#include <PhaziteText/player-playback.h>
#include <PhaziteText/player-transport.h>
#include <PhaziteText/units.h>
#include <algorithm>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::player::playback;

namespace
{
    // Every session, for findSession(). Message thread only.
    std::vector<PlaybackSession*>& getSessions()
    {
        static std::vector<PlaybackSession*> sessions;
        return sessions;
    }
} // namespace

PlaybackSession::PlaybackSession (Song& s, PlaybackHost& h)
    : song (&s),
      host (h),
      plugins (s, h.getPluginHost(), h.getEngine().getSampleRate()),
      player (s, &plugins),
      writer (s, *this),
      instruments (
          s, h.getInstrumentLoads(), [this] (const juce::File& file, std::shared_ptr<const devices::SamplerInstrument> instrument)
          { player.takeInstrument (file, std::move (instrument)); },
          [this] (const juce::String& title, const juce::String& message)
          {
              if (onProblem != nullptr)
                  onProblem (title, message);
          })
{
    journals = std::make_unique<TakeJournals> (s);
    recorder = std::make_unique<AudioRecorder> (*this);
    plugins.setListener (this);
    player.readLive (host.getFileReader(), host.getEngine().getBlocksPlayed());
    song->addParameterListener (this);
    song->addHistoryListener (this);
    song->addPlayedFilesListener (this);
    song->getValues()->addListener (this);
    addFileIdentityListener (*this);
    getSessions().push_back (this);
    song->setPlaying (&playing);
    host.add (*this);

    // The engine plays this song from now on: stopped, from where its playback starts.
    host.getEngine().stop();
    host.getEngine().locate (getPlayStartBeat (s).inBeats());
    update();
    startTimerHz (30);
}

PlaybackSession::~PlaybackSession()
{
    stopTimer();
    linksFollower.cancelPendingUpdate();
    take = nullptr; // a take not finished keeps nothing
    Gesture::forget (this);
    onProblem = nullptr; // what owns the reporter may be going too
    placeTakesNow();     // ended, and kept (a fall-back: ProjectSession places them before it closes the project)
    cancelPendingUpdate();
    song->removeParameterListener (this);
    song->removeHistoryListener (this);
    song->removePlayedFilesListener (this);
    song->getValues()->removeListener (this);
    removeFileIdentityListener (*this);
    plugins.setListener (nullptr);
    recorder = nullptr; // what it opened for the tracks closes

    // Live MIDI goes nowhere until the session the engine plays next (if any) sends it there again (host.remove()), and no
    // controller is taken for this song's links any more.
    if (host.getPlayingSession() == this)
        getAudioIO().stopLiveMidi (host.getEngine());

    letGoOfMidiTap();

    player.letGoOfPlugins();
    host.remove (*this);
    song->setPlaying (nullptr);
    std::erase (getSessions(), this);
}

AudioIO& PlaybackSession::getAudioIO() const noexcept
{
    return host.getAudioIO();
}

void PlaybackSession::tracksChanged (const std::vector<TrackChange>& tracks, const std::vector<TrackID>& reordered, const SongTracks& now)
{
    // A volume or a pan in place plays at once, and an undo's or a redo's is what a pass writing it writes from then (known bug
    // 174), once the undo or the redo is whole (followAfterMove); anything else, in a new plan.
    auto plan = ! reordered.empty();

    for (const auto& track : tracks)
        if (! track.wasThere || ! track.isThere || track.parts != TrackChange::mixer)
            plan = true;

    const auto taken = player.takeTracks (tracks, now);

    if (plan)
        triggerAsyncUpdate();

    if (taken && song->getHistory().isMoving())
        followAfterMove = true;
}

void PlaybackSession::trackSwitchesChanged (const std::vector<TrackSwitchChange>& switches, const TrackSwitches& now)
{
    // A mute and a solo play at once, followed after an undo or a redo as a volume is; a frozen switch and an automation mode
    // in a new plan, which reads them.
    using Field = TrackSwitchChange::Field;
    const auto plan = std::any_of (switches.begin(), switches.end(), [] (const TrackSwitchChange& change)
                                   { return change.field == Field::frozen || change.field == Field::automationMode; });

    const auto taken = player.takeTrackSwitches (switches, now);

    if (plan)
        triggerAsyncUpdate();

    if (taken && song->getHistory().isMoving())
        followAfterMove = true;
}

void PlaybackSession::devicesChanged (const std::vector<SongValues::DeviceChange>& devices, const std::vector<DevicePlace>& reordered,
                                      const SongDevices& now)
{
    using Change = SongValues::DeviceChange;
    auto plan = ! reordered.empty(), taken = false, latency = false;

    for (const auto& device : devices)
    {
        const auto inPlace = device.wasThere && device.isThere && ! device.has (Change::made) && ! device.has (Change::place);

        if (! inPlace || device.has (Change::valuesAppeared) || device.has (Change::soundsAppeared))
            plan = true;

        if (! inPlace)
            continue;

        const auto took = player.takeDevice (device, now);
        plan = plan || took.needsPlan;
        taken = taken || took.atOnce;
        latency = latency || took.changesLatency;
    }

    // Values that change a device's latency (a compressor's Look-Ahead) make the device anew in the new plan, which starts it
    // again from silence: while a gesture drags them (a knob's), the plan waits for the gesture's end, so that a drag remakes
    // it once, and not at each of its steps (meanwhile it plays the value within the latency it has).
    if (latency)
    {
        if (Gesture::isInProgress (*song))
        {
            if (! std::exchange (latencyWaits, true))
                Gesture::whenEnded (*song, this,
                                    [this]
                                    {
                                        latencyWaits = false;
                                        triggerAsyncUpdate();
                                    });
        }
        else
        {
            plan = true;
        }
    }

    if (plan)
        triggerAsyncUpdate();

    if (taken && song->getHistory().isMoving())
        followAfterMove = true;
}

void PlaybackSession::deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>& entries, const DeviceStore&)
{
    // A plug-in's value set by hand plays at once, and its first that came or its last that went makes a new plan too, as a
    // VALUE added or taken out made one; a chain's mute and solo play at once (takeStoreEntry()); a plug-in's state, program,
    // format ID and version, which its instance takes (PluginInstances.h), nothing. What an undo or a redo took at once is
    // what a pass writing it writes from then, once the history's move is whole (followAfterMove).
    using Kind = SongValues::DeviceStoreChange::Kind;
    auto plan = false, taken = false;

    for (const auto& entry : entries)
    {
        if (entry.kind == Kind::pluginValue && (entry.appeared || entry.went))
            plan = true;

        taken = player.takeStoreEntry (entry) || taken;
    }

    if (plan)
        triggerAsyncUpdate();

    if (taken && song->getHistory().isMoving())
        followAfterMove = true;
}

void PlaybackSession::modulationChanged (const std::vector<SongValues::ModulationChange>& modulators,
                                         const std::vector<ModulatorPlace>& reordered)
{
    using Change = SongValues::ModulationChange;
    auto plan = ! reordered.empty(), taken = false;

    for (const auto& modulator : modulators)
    {
        const auto inPlace = modulator.wasThere && modulator.isThere && ! modulator.has (Change::made) && ! modulator.has (Change::kind);

        if (! inPlace || modulator.has (Change::modulations) || modulator.has (Change::valuesAppeared))
            plan = true;

        if (! inPlace)
            continue;

        if (modulator.now != nullptr
            && modulator.has ((std::uint16_t) (Change::valuesSetByHand | Change::steps | Change::off | Change::macroValue)))
        {
            player.takeModulator (modulator.id, *modulator.now);
            taken = true;
        }

        if (modulator.has (Change::name))
            taken = true; // nothing plays it, but what a pass writes follows an undo of it, as of a value taken
    }

    if (plan)
        triggerAsyncUpdate();

    if (taken && song->getHistory().isMoving())
        followAfterMove = true;
}

void PlaybackSession::sendsChanged (const std::vector<SongValues::SendChange>& sends, const std::vector<TrackID>& reordered,
                                    const SongSends&)
{
    // A send's level changed in place plays at once, from the value it is told; a send added, taken out, come to another
    // track or routed elsewhere (to another channel, before or after its fader), and sends in another order: a new plan, as the
    // tree's changes of them made one.
    using Change = SongValues::SendChange;
    auto plan = ! reordered.empty(), taken = false;

    for (const auto& send : sends)
    {
        if (send.has (Change::made) || send.has (Change::route))
            plan = true;

        if (send.has (Change::level) && ! send.has (Change::made) && send.now != nullptr)
        {
            player.takeSendLevel (send.id, send.now->level);
            taken = true;
        }
    }

    if (plan)
        triggerAsyncUpdate();

    if (taken && song->getHistory().isMoving())
        followAfterMove = true;
}

void PlaybackSession::historyMoved()
{
    // What a pass writing automation writes from then (known bug 174): the values an undo or a redo set by hand, read once
    // the step is whole, in the call that moved the history, never while its listeners are told (during an undo the rest of
    // the step may not be back yet). Asked by what the move set that plays at once, as before.
    if (std::exchange (followAfterMove, false))
        writer.followValuesSetByHand();
}

void PlaybackSession::valueSetByHand (const ParameterRef& parameter, float value, bool byPlugin)
{
    // A plug-in's value set in its own window plays at once (a value set by a control is in the song: takeValue()).
    if (byPlugin)
        player.takeValueSetByHand (parameter, value);

    // Its track plays live for a while: for a value a control set, and for one a plug-in told within its window's gesture
    // alone, so that what a plug-in tells of itself as it plays (a meter, a value it moves by itself, a program of its own
    // loaded) keeps no track from playing ahead.
    if (! byPlugin || pluginGestures.contains ({ parameter.device.getRaw(), parameter.parameter }))
        player.countMoveByHand ((std::int64_t) parameter.device.getRaw());

    writer.parameterChanged (parameter, value);
}

void PlaybackSession::valueSetByProgram (const ParameterRef& parameter, float value)
{
    player.takeValueSetByHand (parameter, value);
}

void PlaybackSession::pluginGestureChanged (const ParameterRef& parameter, bool starting)
{
    const std::pair key (parameter.device.getRaw(), parameter.parameter);

    if (starting)
    {
        pluginGestures.insert (key);
        player.countMoveByHand ((std::int64_t) parameter.device.getRaw()); // grabbed: a move may follow at once
    }
    else
    {
        pluginGestures.erase (key);
    }

    writer.pluginGestureChanged (parameter, starting);
}

void PlaybackSession::pluginProgramChanged (DeviceID device)
{
    if (auto* node = player.findDevice ((std::int64_t) device.getRaw()))
        node->forgetProgramsSent();
}

bool PlaybackSession::isPlayingProject() const
{
    return host.getPlayingSession() == this;
}

engine::Engine& PlaybackSession::getEngine() noexcept
{
    return host.getEngine();
}

bool PlaybackSession::isPlaying() const
{
    return host.getEngine().isPlaying();
}

void PlaybackSession::play (bool countIn)
{
    update(); // what it plays as the song is now, should a change still be on its way
    host.getEngine().play (countIn);
    playStartClock = host.getEngine().getClock();
    lastPlayhead.reset();
    writer.playbackStarted();
}

bool PlaybackSession::startTake()
{
    return startTake (TakeStart {});
}

bool PlaybackSession::startTake (const RecordFrom& from)
{
    return startTake (TakeStart { .from = from });
}

bool PlaybackSession::startTake (const TakeStart& how)
{
    if (take == nullptr)
    {
        update(); // the song as it is now, whose tempo and delays the take starts with
        take = Take::start (*this, how);
        update(); // its loop
    }

    return take != nullptr;
}

bool PlaybackSession::startTakeAgain (const RecordFrom& from, bool countIn)
{
    if (take == nullptr)
        return false;

    // As at a stop, while the song is heard where it was; and the song as it is now, for the next take to start with, looped
    // as the take loops it still (the song's own loop would take a playhead past the song's end back to its start).
    writer.playbackStopped();
    update();

    // The take goes before the next starts, no longer the session's: the inputs of the tracks armed since it started are
    // opened then, so that the next records them too. An audio device opened anew for them may come back at another rate, for
    // which the engine is given the song first: a take starts at no other.
    const auto deviceStarts = host.getDeviceStarts();
    const auto dropped = std::exchange (take, nullptr);
    dropped->drop();

    if (host.getDeviceStarts() != deviceStarts)
        update();

    take = Take::start (*this, { .from = from, .inPlaceOf = dropped.get() });
    update(); // its loop, or the song's own again

    if (take == nullptr)
        return false;

    host.getEngine().startAgain (from.plays.inBeats(), countIn); // the locate the take waits for
    playStartClock = host.getEngine().getClock();
    lastPlayhead.reset();
    writer.playbackStarted();
    return true;
}

std::unique_ptr<Take> PlaybackSession::releaseTake()
{
    auto released = std::move (take);
    update(); // the song's loop again
    return released;
}

void PlaybackSession::placeTake (std::unique_ptr<Take> ended)
{
    if (ended == nullptr)
        return;

    takesToPlace.push_back (std::move (ended));
    Gesture::whenEnded (*song, this, [this] { placeTakesNow(); });
}

void PlaybackSession::placeTakesNow()
{
    for (auto& ended : std::exchange (takesToPlace, {}))
    {
        const UndoStep step (*song, words::steps::record);
        ended->place();
    }
}

void PlaybackSession::writeJournalNow()
{
    if (take != nullptr)
        take->keepJournal();

    journals->waitUntilWritten();
}

std::vector<Take*> PlaybackSession::getTakesShown()
{
    std::vector<Take*> shown;

    for (const auto& waiting : takesToPlace)
        shown.push_back (waiting.get());

    if (take != nullptr)
        shown.push_back (take.get());

    return shown;
}

void PlaybackSession::locateWhileRecording (BeatPosition beat, const std::function<void (std::unique_ptr<Take>)>& finish)
{
    if (take == nullptr)
    {
        locate (beat);
        return;
    }

    // The next take first, whole (its files, its buffers), given to the engine before the jump is asked for, which it waits
    // for: the audio thread may take the jump within a block of being asked, and the take starts where the playhead lands,
    // to the sample, however long the message thread takes meanwhile, this one handing it what the engine records from the
    // jump on (Take.h). It records the inputs this one did: the audio device's inputs stay as they are while a take records
    // (AudioRecorder::update()), so a track armed meanwhile has none open, and waits for Stop as it did before the jump.
    auto next = Take::start (*this, { .from = RecordFrom { beat, beat }, .goesOnFrom = take.get() });

    // The jump: the engine ends what this one records as it takes it.
    locate (beat);

    if (onJumpAsked != nullptr)
        onJumpAsked();

    // This one ended, and its clips placed (now, or after the drag under way), which the engine loops as the take looped it
    // still (the song's own loop would take a playhead past the song's end back to its start). The next hears from it what
    // it lets go of where it ended, as it is placed, which the next may carry on.
    const auto restarted = take->getDeviceStarts() != host.getDeviceStarts();
    const auto was = take->getSampleRate();

    if (next != nullptr)
        next->followOn (*take);

    finish (std::move (take));
    take = std::move (next);
    update();

    // None goes on, the audio device having started again meanwhile at another rate (Take::start() starts none until the
    // song is given for it): recording stopped, as deviceStarted() would have said.
    if (take == nullptr && restarted)
        tellDeviceStarted (was);

    // The next keeps the notes played, once this one has taken those it needed; or nothing records any more: the inputs as
    // the tracks need them now, which the take that ended left to the next.
    if (take != nullptr)
        take->keepPlayed();
    else
        recorder->update();
}

int PlaybackSession::getNumInputs() const noexcept
{
    return host.getNumInputs();
}

int PlaybackSession::getInputLatency() const noexcept
{
    return host.getInputLatency();
}

int PlaybackSession::getOutputLatency() const noexcept
{
    return host.getOutputLatency();
}

const std::deque<engine::Engine::PlayedEvent>& PlaybackSession::getPlayedEvents()
{
    return host.getPlayedEvents();
}

std::uint64_t PlaybackSession::countPlayedEvents() const noexcept
{
    return host.countPlayedEvents();
}

void PlaybackSession::keepPlayedFrom (std::optional<std::int64_t> clock)
{
    host.keepPlayedFrom (clock);
}

void PlaybackSession::stop()
{
    writer.playbackStopped(); // where the playhead is as it stops
    host.getEngine().stop();
}

void PlaybackSession::locate (BeatPosition beat)
{
    jump (beat, false);
}

void PlaybackSession::returnTo (BeatPosition beat)
{
    jump (beat, true);
}

void PlaybackSession::jump (BeatPosition beat, bool keepsPlace)
{
    writer.playheadJumped (beat); // while the playhead heard is still where the song was

    if (keepsPlace)
        host.getEngine().returnTo (beat.inBeats());
    else
        host.getEngine().locate (beat.inBeats());

    lastPlayhead.reset();
}

BeatPosition PlaybackSession::getPlayhead() const
{
    return BeatPosition::fromBeats (host.getEngine().getPlayheadBeat());
}

double PlaybackSession::getHeardDelay() const
{
    const auto* plan = host.getEngine().getPlan();
    const auto samples = host.getOutputLatency() + (plan != nullptr ? engine::Engine::getOutputLatency (*plan) : 0);
    return samples * 1000.0 / host.getEngine().getSampleRate();
}

BeatPosition PlaybackSession::getHeardPlayhead (double milliseconds) const
{
    return BeatPosition::fromBeats (host.getEngine().getPlayheadBeatAt (milliseconds - getHeardDelay()));
}

double PlaybackSession::getLatencySeconds (DeviceID id)
{
    if (! isDeviceOn (*song, id))
        return 0.0;

    auto latency = 0.0;

    if (isPlayingProject())
    {
        const auto* node = player.findDevice ((std::int64_t) id.getRaw());
        latency = node != nullptr && node->isOn() ? (double) node->getRunner().getLatencySamples() / getEngine().getSampleRate() : 0.0;
    }
    else if (const auto instance = plugins.find (id); instance != nullptr && instance->getPreparedRate() > 0.0)
    {
        latency = (double) instance->getRemote().getLatencySamples() / instance->getPreparedRate();
    }

    return host.isLowLatency() && latency > lowLatencyLimitSeconds ? 0.0 : latency;
}

void PlaybackSession::deviceStarted()
{
    // A take goes on only on the device as it started: at another rate its sound would play at the wrong speed, and what it
    // has recorded would be placed by the wrong clock; at the same, its buffer and delays may have changed, which would place
    // what comes after wrongly. Ended as Stop ends it, where the device stopped. A start the take began after (one asked for
    // just before Record) leaves it.
    if (take != nullptr && take->getDeviceStarts() != host.getDeviceStarts())
    {
        const auto was = take->getSampleRate();
        stopPlaying (*song);
        tellDeviceStarted (was);
    }

    update();
}

void PlaybackSession::tellDeviceStarted (double recordedAt)
{
    if (onProblem == nullptr)
        return;

    const auto kilohertz = [] (double rate)
    {
        return juce::String (
            ::phazite::text::units::kilohertz (juce::String (rate / 1000.0, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")));
    };
    const auto now = getEngine().getSampleRate();

    onProblem (::phazite::text::player::transport::recording::stopped,
               juce::exactlyEqual (recordedAt, now)
                   ? juce::String (words::deviceStarted::again)
                   : juce::String (words::deviceStarted::atAnotherRate (kilohertz (now), kilohertz (recordedAt))));
}

void PlaybackSession::timerCallback()
{
    // A take whose files can't be written any more (a full drive, one that went away) stops, keeping what was written, and
    // says so (Take.h); playback stops with it, where it is.
    if (take != nullptr && take->hasFailedWriting())
    {
        stopPlaying (*song);
        return;
    }

    if (take != nullptr)
        take->keepJournal();

    // What the song's devices let go of on the audio thread (a sound swapped out), freed without waiting for the next given.
    player.releaseUnused();

    // The samplers' instruments: those named since, begun, and those loaded since, handed to the player.
    instruments.poll();

    // Playing on with nothing looped, and nothing recorded: it stops as the playhead crosses the song's end, and goes back
    // to where playback starts. Playback started past the end plays on, there being nothing to cut short.
    if (! isPlayingProject() || ! isPlaying() || isLoopOn (*song) || take != nullptr)
    {
        lastPlayhead.reset();
        return;
    }

    const auto playhead = getPlayhead();

    if (lastPlayhead.has_value() && *lastPlayhead < songEnd && playhead >= songEnd)
    {
        stop();
        returnTo (getPlayStartBeat (*song));
        return;
    }

    lastPlayhead = playhead;
}

void PlaybackSession::setLiveTrack (TrackID track)
{
    // A track live MIDI starts playing records it, as Ableton Live arms the selected MIDI track by itself.
    if (track == liveTrack)
    {
        followLiveMidi();
        return;
    }

    liveTrackRecords = true;
    const auto before = liveTrack;
    liveTrack = track;
    followLiveMidi();

    // What was held on the track it played lets go, its pedal too: their ends would go to the new one (once live MIDI goes
    // there, so that nothing played meanwhile is left behind).
    if (before.isValid() && isPlayingProject())
        host.getEngine().endLive ((std::int64_t) before.getRaw());
}

void PlaybackSession::followLiveMidi()
{
    // While the engine plays this project, into its track.
    if (isPlayingProject())
        getAudioIO().setLiveMidi (&host.getEngine(), (std::int64_t) liveTrack.getRaw());

    followMidiLinks();
}

void PlaybackSession::setMidiLearning (bool learning)
{
    midiLearning = learning;

    if (isPlayingProject())
        getAudioIO().getMidiTap().setLearning (learning);
}

void PlaybackSession::followMidiLinks()
{
    if (! isPlayingProject())
        return;

    auto& tap = getAudioIO().getMidiTap();

    // What another session left waiting is none of this song's.
    if (tap.takenBy != this)
    {
        tap.clear();
        tap.takenBy = this;
        tap.onArrived = [this] { takeMidiControllers(); };
        linksToFollow = true;
    }

    tap.setLearning (midiLearning);

    if (! std::exchange (linksToFollow, false))
        return;

    // The song's links' controllers, as the MIDI links' code gives them (MidiLinks.h).
    const auto links = getMidiLinksValue (*song);
    std::vector<std::pair<int, int>> controllers;
    controllers.reserve (links.links.size());

    for (const auto& link : links.links)
        controllers.emplace_back (link.channel, link.number);

    tap.setDiverted (controllers);
}

void PlaybackSession::letGoOfMidiTap()
{
    auto& tap = getAudioIO().getMidiTap();

    if (tap.takenBy != this)
        return;

    tap.setDiverted ({});
    tap.setLearning (false);
    tap.onArrived = nullptr;
    tap.takenBy = nullptr;
    tap.clear();
}

void PlaybackSession::takeMidiControllers()
{
    auto& tap = getAudioIO().getMidiTap();
    std::vector<MidiTap::Value> values;

    // The last of each controller's values that came together, in the order the controllers came.
    for (MidiTap::Value value; tap.pop (value);)
    {
        const auto same = std::find_if (values.begin(), values.end(), [&value] (const MidiTap::Value& each)
                                        { return each.channel == value.channel && each.number == value.number; });

        if (same != values.end())
            same->value = value.value;
        else
            values.push_back (value);
    }

    for (const auto& value : values)
        if (onMidiController != nullptr && tap.takenBy == this)
            onMidiController (value.channel, value.number, value.value);
}

void PlaybackSession::playGuideNotes (std::int64_t track, const std::vector<int>& pitches, int velocity, int channel)
{
    const auto engineChannel = juce::jlimit (1, 16, channel) - 1;

    for (const auto pitch : pitches)
    {
        // Not recordable: Capture and a take leave them out.
        host.getEngine().playLive (
            track, { devices::NoteEvent::Type::noteOn, 0, pitch, (float) juce::jlimit (1, 127, velocity) / 127.0f, engineChannel }, false,
            AudioIO::onScreenKeysSource);
        guideNotes.push_back ({ track, pitch, engineChannel });
    }
}

void PlaybackSession::stopGuideNotes (std::int64_t track)
{
    for (const auto& note : guideNotes)
        if (note.track == track)
            host.getEngine().playLive (track, { devices::NoteEvent::Type::noteOff, 0, note.pitch, 0.0f, note.channel }, false,
                                       AudioIO::onScreenKeysSource);

    std::erase_if (guideNotes, [track] (const GuideNote& note) { return note.track == track; });
}

void PlaybackSession::update()
{
    // What waits to be written into the song first (a frozen track whose clip changed played live again: Song::writePending()),
    // so that the plan follows it, and the update it asks for is this one.
    song->writePending();
    cancelPendingUpdate();
    auto& engine = host.getEngine();
    songEnd = getSongLoopBeats (*song).getEnd();
    plugins.sync();

    if (isPlayingProject() && ! lentToRender)
    {
        SongPlayer::Live live;
        live.lowLatency = host.isLowLatency();

        if (recorder != nullptr)
            for (const auto track : recorder->getArmedTracks())
                live.armed.insert (track);

        plugins.setSampleRate (engine.getSampleRate());
        const juce::ScopedValueSetter<bool> compiling (updating, true);
        auto plan = player.compile (engine.getSampleRate(), engine.getMaximumBlockSize(), live);

        // A take loops the range looped on purpose, or nothing (Take.h).
        if (take != nullptr)
        {
            const auto loop = take->getLoop();
            plan->loop = loop.has_value() ? std::optional (engine::Plan::BeatRange { loop->getStart().inBeats(), loop->getEnd().inBeats() })
                                          : std::nullopt;
        }

        engine.setPlan (std::move (plan));
    }

    followLiveMidi();
}

void PlaybackSession::chaseControls()
{
    player.chaseControls();
    triggerAsyncUpdate();
}

void PlaybackSession::fileIdentityChanged (const juce::File& file)
{
    if (const auto devicesName = player.soundFileChanged (file); devicesName || (! updating && player.playsFile (file)))
        triggerAsyncUpdate();
}

bool PlaybackSession::lendToRender (bool lent)
{
    if (lentToRender == lent)
        return true;

    if (lent)
    {
        // Never beside a block still in its plug-ins: one that stalls is waited for as long as a render waits, and past
        // that the session plays the song again, the plans it let go of left to the handover until the block has finished.
        if (isPlayingProject() && ! host.dropPlan (host.getRenderWait()))
        {
            update();
            return false;
        }

        lentToRender = true;
        return true;
    }

    lentToRender = false;
    player.makePluginsAnew();
    update();
    return true;
}

//==============================================================================
PlaybackSession* findSession (const Song& song)
{
    for (auto* session : getSessions())
        if (&session->getSong() == &song)
            return session;

    return nullptr;
}

PlaybackSession* findPlayingSession (const Song& song)
{
    for (auto* session : getSessions())
        if (&session->getSong() == &song && session->isPlayingProject())
            return session;

    return nullptr;
}

PlaybackSession* getSession (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? findSession (*song) : nullptr;
}

juce::AudioBuffer<float> renderWithOwnEngine (Song& song, int numSamples, double sampleRate, int blockSize, int numThreads)
{
    // With the song's plug-ins, which its engine plays none of meanwhile; nothing while a block it plays stalls past a
    // render's wait.
    auto* session = findSession (song);

    if (session != nullptr && ! session->lendToRender (true))
        return {};

    juce::AudioBuffer<float> audio;

    {
        engine::Engine engine;
        engine.setNumThreads (numThreads, engine::Workers::Use::render);
        engine.prepare (sampleRate, blockSize);
        SongPlayer player (song, session != nullptr ? &session->getPlugins() : nullptr);
        engine.setPlan (player.compile (sampleRate, blockSize, std::nullopt));
        engine.locate (0.0);
        audio = engine.render (numSamples);
    }

    if (session != nullptr)
        session->lendToRender (false);

    return audio;
}
} // namespace phazite
