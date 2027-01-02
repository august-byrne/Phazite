// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/PluginInstances.h"
#include "devices/core/Clock.h"
#include "internal/PluginHost.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/PluginIdentity.h"
#include "model/base/internal/Schema.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/NoteElements.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/transport/internal/Playhead.h"
#include "player/playback/internal/PlaybackSession.h"
#include "sandbox/core/Vst3State.h"

#include <PhaziteText/player-plugins.h>
#include <algorithm>
#include <atomic>
#include <juce_events/juce_events.h>
#include <set>
#include <tuple>

namespace phazite
{
namespace words = ::phazite::text::player::plugins;

namespace
{
    std::function<void()> betweenAskAndLook; // the tests' (PluginInstances::setBetweenAskAndLook()); message thread
    constexpr double defaultSampleRate = 44100.0;
    constexpr int openBlockSize = 512;     // what a new instance is opened for, before the engine prepares it
    constexpr int lookMilliseconds = 10;   // how often what opens in the background, and the states asked for, are looked at
    constexpr size_t maxReportsKept = 256; // the changes a plug-in told that it hasn't given its state for, at most

    // The program the song keeps a plug-in on, or -1 for none (by its ID: DeviceStore.h).
    int readPluginProgram (const Song& song, DeviceID id)
    {
        const auto program = getPluginProgram (song, id);
        return program.has_value() ? std::max (0, *program) : -1;
    }

    // The song's plug-ins, each by its ID with which plug-in it is, in the outline's order (Mixer.h: getSongDeviceOutline():
    // every track's, those in its containers' chains too, then the master's): one missed here would be made anew from what its
    // device stored at each change of the song, and never store what it keeps of its own.
    std::vector<DeviceOutline> findPlugins (const Song& song)
    {
        auto found = getSongDeviceOutline (song);
        std::erase_if (found, [] (const DeviceOutline& each) { return each.form != DeviceValue::Form::plugin; });
        return found;
    }

    // Which plug-in a device of the song's is, by its ID: none for one the song hasn't, or that is no plug-in.
    std::optional<PluginIdentity> findIdentity (const Song& song, DeviceID id)
    {
        const auto* device = findDevice (song, id);
        return device != nullptr && device->isPlugin() ? std::optional (device->plugin) : std::nullopt;
    }

    juce::String findName (const Song& song, DeviceID id)
    {
        const auto identity = findIdentity (song, id);
        return identity.has_value() ? identity->name : juce::String();
    }

    // An instance that plays the song's device no more, or whose song goes: told of nothing more, though what plays it may
    // hold it a little longer (known bug 166: one kept for an answer still to come told its changes to the song), and what
    // was asked of its texts answered with nothing (one typed for it is set on nothing).
    void letGoOf (HostedPlugin& instance)
    {
        instance.onParameterChanged = nullptr;
        instance.onParameterSetByProgram = nullptr;
        instance.onGesture = nullptr;
        instance.onStateChanged = nullptr;
        instance.onProgramChanged = nullptr;
        instance.onLatencyChanged = nullptr;
        instance.onStateMayChange = nullptr;
        instance.answerTextsAsGone();
    }

    // Values set by hand, each with the plug-in's own ID of its parameter, given to an instance: none of a parameter it
    // hasn't.
    template <typename Values>
    void giveValues (HostedPlugin& instance, const Values& values)
    {
        for (const auto& [parameter, value] : values)
            if (const auto index = instance.findParameter (parameter); index >= 0)
                instance.setParameterValue (index, value);
    }

    // The program changes that a song plays on the track a device is on, as they play: each its beat, its channel and its
    // number, those of the track's MIDI clips that play (SongPlayer.cpp: compileNotes()).
    std::vector<std::tuple<double, int, int>> getProgramChanges (const SongState& song, DeviceID id)
    {
        std::vector<std::tuple<double, int, int>> changes;
        const auto* device = song.devices.find (id);
        const auto* clips = device != nullptr ? song.clips.tracks.find (device->place.track.getRaw()) : nullptr;

        if (clips == nullptr)
            return changes;

        for (const auto clipID : *clips)
        {
            const auto* clip = song.clips.find (clipID);
            const auto* notes = song.notes.find (clipID);

            if (clip == nullptr || notes == nullptr || ! clip->isMidi() || clip->muted)
                continue;

            const auto start = clip->start.inBeats();
            const auto end = start + clip->length.inBeats();
            const auto contentStart = start - clip->offset.inBeats();

            forEachControl (*notes,
                            [&] (size_t, const ControlValues& control)
                            {
                                const auto beat = contentStart + control.beat;

                                if (control.kind == ControlKind::programChange && beat >= start && beat < end)
                                    changes.emplace_back (beat, control.channel, control.value);
                            });
        }

        std::stable_sort (changes.begin(), changes.end(), [] (const auto& a, const auto& b) { return std::get<0> (a) < std::get<0> (b); });
        return changes;
    }

    // Why a plug-in has no instance, by why its load ended without it (PluginHost::Opened::Failure): not installed here,
    // crashed as it loaded, or another reason, which a reload tries again.
    PluginInstances::Status getUnloaded (PluginHost::Opened::Failure failure)
    {
        switch (failure)
        {
            case PluginHost::Opened::Failure::notInstalled:
                return PluginInstances::Status::missing;
            case PluginHost::Opened::Failure::crashedLoading:
                return PluginInstances::Status::crashedWhileLoading;
            case PluginHost::Opened::Failure::none:
            case PluginHost::Opened::Failure::other:
                break;
        }

        return PluginInstances::Status::failedToLoad;
    }
} // namespace

// A plug-in opening in the background: what its job made, once done, which the message thread makes an instance of; and the
// program it opens on. A reload's besides: what it calls once done; whether what opened comes in place of a crashed
// instance's (else it opens anew one that crashed as it loaded), and at what rate; and the states it chose between
// (reload()).
struct PluginInstances::Opening
{
    PluginHost::Opened opened;
    int program = -1;
    std::atomic<bool> done { false };

    Reloaded then;
    bool replaces = false;
    double sampleRate = 0.0;
    bool fromSong = false;
    juce::MemoryBlock own, tried;
};

namespace
{
    // What a reload calls, on the message thread, a message later: nothing of what it was called from is touched then.
    void tellReloaded (const PluginInstances::Reloaded& then, bool reloaded, const juce::String& error)
    {
        if (then != nullptr)
            juce::MessageManager::callAsync ([then, reloaded, error] { then (reloaded, error); });
    }
} // namespace

PluginInstances::PluginInstances (Song& s, PluginHost& h, double rate)
    : song (s),
      host (h),
      sampleRate (rate > 0.0 ? rate : defaultSampleRate)
{
    song.setDeviceStateStore (
        [this] (std::uint64_t track)
        {
            if (track == 0)
                storeAll();
            else
                storeTrack (TrackID::fromRaw (track));
        });

    song.getValues()->addListener (this);
    host.addChangeListener (this);
}

PluginInstances::~PluginInstances()
{
    // What still opens is abandoned (its jobs see their openings gone) and closed in the background: nothing waits for it.
    // What waits for the states is told that not all came, so that a close goes on.
    stopTimer();
    callWaiting (false);
    host.removeChangeListener (this);
    song.getValues()->removeListener (this);
    song.setDeviceStateStore ({});

    for (const auto& [id, entry] : entries)
        if (entry.instance != nullptr)
            letGoOf (*entry.instance);

    for (const auto& waiting : answering)
        letGoOf (*waiting.instance);
}

void PluginInstances::setSampleRate (double rate)
{
    if (rate > 0.0)
        sampleRate = rate;
}

void PluginInstances::forgetJoinsLate()
{
    for (auto& [id, entry] : entries)
        if (entry.instance != nullptr)
            entry.instance->takeJoinLate();
}

std::shared_ptr<HostedPlugin> PluginInstances::find (DeviceID id)
{
    if (const auto found = entries.find (id); found != entries.end())
        return found->second.instance;

    const auto identity = findIdentity (song, id);

    if (! identity.has_value())
        return nullptr;

    // In the background, as sync() opens them (known bug 166: one added opened while the message thread waited); at once for
    // a song no session plays, which a render's own thread opens.
    auto* entry = open (id, *identity, synced);
    return entry != nullptr ? entry->instance : nullptr;
}

LoadedPlugin* PluginInstances::findPlugin (DeviceID id)
{
    return find (id).get();
}

bool PluginInstances::isLoading() const
{
    return std::any_of (entries.begin(), entries.end(), [] (const auto& entry) { return entry.second.opening != nullptr; });
}

void PluginInstances::whenLoaded (std::function<void()> then)
{
    if (then == nullptr)
        return;

    if (! isLoading())
    {
        then();
        return;
    }

    waitingForLoads.push_back (std::move (then));
    startTimer (lookMilliseconds);
}

bool PluginInstances::isLoading (DeviceID id) const
{
    const auto found = entries.find (id);
    return found != entries.end() && found->second.opening != nullptr;
}

PluginInstances::Entry* PluginInstances::open (DeviceID id, const PluginIdentity& plugin, bool inBackground, Reloaded then)
{
    auto& entry = entries[id];
    entry.instance = nullptr;
    takeSerial (entry);
    entry.opening = nullptr;
    entry.error = {};
    const auto known = findKnownPlugin (host, plugin);
    entry.wasKnown = known.has_value();

    if (! host.loadsPlugins())
    {
        entry.unloaded = Status::off;
        entry.error = words::loading::offAfterCrash;
        tellReloaded (then, false, entry.error);
        return &entry;
    }

    if (! known.has_value())
    {
        entry.unloaded = Status::missing;
        entry.error = words::loading::notInstalled (plugin.name);
        tellReloaded (then, false, entry.error);
        return &entry;
    }

    // From the state the song keeps of it; where that left another program than the song's, the song's program, then the
    // state again, so that the settings are never overridden by a program set after them (a plug-in's state needn't say
    // which program it is on: PluginHost::open()); then the values the song sets by hand under its automation.
    const auto stored = getPluginState (song, id);
    const auto program = readPluginProgram (song, id);

    if (inBackground)
    {
        auto opening = std::make_shared<Opening>();
        opening->program = program;
        opening->then = std::move (then);
        startOpening (entry, std::move (opening), { *known, stored, program, sampleRate, openBlockSize });
        return &entry;
    }

    auto opened = host.open (*known, stored, program, sampleRate, openBlockSize);
    std::unique_ptr<HostedPlugin> made = host.makeInstance (opened);
    entry.error = opened.error;

    if (made == nullptr)
    {
        entry.unloaded = getUnloaded (opened.failure);
        tellReloaded (then, false, entry.error);
        return &entry;
    }

    setUp (*made, id, stored, program);
    entry.instance = std::move (made);
    takeSerial (entry);
    listen (id, *entry.instance);
    tellReloaded (then, true, {});
    return &entry;
}

void PluginInstances::startOpening (Entry& entry, std::shared_ptr<Opening> opening, const PluginHost::Reopening& what)
{
    // In its helper, on a thread of the host's, after those before it in the same helper and beside the other helpers: the
    // song plays meanwhile without it (silent in its place: SongPlayer). Abandoned if this lets go of it first (the project
    // closed, the device taken away), before it opens or between its steps; what it opened for nothing is closed there and
    // then.
    entry.opening = opening;
    entry.unloaded = Status::loading;
    host.runInBackground (PluginHost::getHelperKey (what.description),
                          [wanted = std::weak_ptr<Opening> (opening), &plugins = host, what] (const BackgroundJobs::ShouldStop& shouldStop)
                          {
                              const auto abandoned = [&wanted, &shouldStop] { return wanted.expired() || shouldStop(); };

                              if (abandoned())
                                  return;

                              auto opened =
                                  plugins.open (what.description, what.state, what.program, what.sampleRate, what.blockSize, abandoned);

                              if (const auto kept = wanted.lock())
                              {
                                  kept->opened = std::move (opened);
                                  kept->done.store (true, std::memory_order_release);
                              }
                          });

    startTimer (lookMilliseconds);
}

void PluginInstances::setUp (HostedPlugin& made, DeviceID id, const juce::MemoryBlock& openedFrom, int openedProgram)
{
    // What the song changed of it while it opened (an undo, a preset loaded): its program, then its settings, as the song has
    // them now, by its ID (DeviceStore.h).
    const auto stored = getPluginState (song, id);

    if (const auto program = readPluginProgram (song, id); stored != openedFrom || program != openedProgram)
    {
        if (program >= 0 && program != made.getProgram())
            made.setProgram (program);

        if (! stored.isEmpty())
            made.setState (stored);
    }

    // The values the song sets by hand under its automation, as it has them now.
    giveValues (made, getPluginValues (song, id));
    made.keepStateAsOpened();
    made.keepAsSong();
}

void PluginInstances::finishOpening (DeviceID id, Entry& entry)
{
    const auto opening = std::exchange (entry.opening, nullptr);
    auto made = host.makeInstance (opening->opened);
    const auto& then = opening->then;

    if (made == nullptr)
    {
        entry.error = opening->opened.error;
        entry.unloaded = getUnloaded (opening->opened.failure);
        tellReloaded (then, false, entry.error);
        return;
    }

    // What the song set it to meanwhile (a preset, an undo, its values), as it has them now: what a window or a control set
    // while it loaded reaches it so.
    setUp (*made, id, opening->opened.state, opening->program);
    made->joinLate(); // the engine played silence in its place: its sound fades in
    entry.instance = std::move (made);
    takeSerial (entry);
    listen (id, *entry.instance);

    if (then != nullptr)
        ++entry.generation; // a reload of one that crashed as it loaded: its windows make their editors again

    tellReloaded (then, true, {});
}

void PluginInstances::finishReloading (DeviceID id, Entry& entry)
{
    const auto opening = std::exchange (entry.opening, nullptr);
    const auto crashed = entry.instance;

    if (crashed == nullptr || opening->opened.remote == nullptr)
    {
        // It keeps the state it had before the reload chose another (reload()), unless the song gave it one meanwhile.
        if (crashed != nullptr && crashed->getLastState() == opening->tried)
            crashed->setLastState (opening->own);

        entry.reloadedFromSong = false;
        entry.ownState.reset();
        const auto& error = opening->opened.error;
        tellReloaded (opening->then, false, error.isNotEmpty() ? error : juce::String (words::loading::didntLoad));
        return;
    }

    // What it was given while its helper was gone (a preset loaded, an undo, a value set), which reached only the crashed
    // instance, as setUp() gives one opened in the background what the song set meanwhile: else it would play what it
    // reloaded from while Phazite holds the song's (the review of known bug 166). The state as the song gave it, else what it
    // reloaded from; and the values set by hand that this state doesn't hold, with those the song sets of parameters that the
    // version of the plug-in that crashed hadn't.
    const auto state = crashed->getLastState();
    const auto program = crashed->getProgram();
    auto values = crashed->getValuesKept();

    for (const auto& [parameter, value] : getPluginValues (song, id))
        if (crashed->findParameter (parameter) < 0)
            values.emplace_back (parameter, value);

    // What opened in the new helper, given to the crashed instance in place of its remote (the engine skips it meanwhile); or
    // as an instance of its own, where another version of the plug-in, installed since, opened with other parameters or with
    // them in other places (known bug 293). The values it opened with, which it tells then, may be a change.
    entry.isGivenOnce = false;

    if (crashed->hasParametersOf (*opening->opened.remote))
        host.replaceRemote (*crashed, opening->opened, opening->sampleRate);
    else
        replaceInstance (id, entry, opening->opened);

    takeSerial (entry); // another remote: what it said of itself as it opened is said anew
    entry.reloadedFromSong = opening->fromSong;
    entry.ownState = opening->own;
    entry.songStateTried = opening->fromSong ? opening->tried : juce::MemoryBlock();
    entry.reloadedTime = devices::Clock::getMilliseconds();

    // Its program, then the state again, so that the settings are never overridden by a program set after them, then the
    // values. Compared with what it reloaded from, not with what the song held as the reload began: a preset loaded and
    // undone leaves the song as it was, but Phazite holds the song's state, which needn't be the plug-in's own it reloaded
    // from (the second review of known bug 166).
    auto& instance = *entry.instance;

    if (program != opening->program)
        instance.setProgram (program);

    if ((state != opening->tried || program != opening->program) && ! state.isEmpty())
        instance.setState (state);

    giveValues (instance, values);
    ++entry.generation;
    tellReloaded (opening->then, true, {});
}

void PluginInstances::replaceInstance (DeviceID id, Entry& entry, PluginHost::Opened& opened)
{
    const auto crashed = std::exchange (entry.instance, host.makeInstance (opened));
    letGoOf (*crashed);

    // What was counted of the crashed one's changes: this one counts its own.
    reports.erase (id);
    wantedStates.erase (id);

    entry.instance->joinLate(); // the engine played silence in its place: its sound fades in
    listen (id, *entry.instance);
    entry.instance->takeOverFrom (*crashed);
}

juce::StringArray PluginInstances::getLoading() const
{
    juce::StringArray names;

    for (const auto& [id, entry] : entries)
        if (entry.opening != nullptr)
            names.add (findName (song, id));

    return names;
}

void PluginInstances::timerCallback()
{
    ++looks;

    // Those opened in the background, each coming in as it is ready: what plays the song makes its plan again, and the
    // views hear of it as of a plug-in reloaded.
    auto anyOpening = false, anyOpened = false;

    for (auto& [id, entry] : entries)
    {
        if (entry.opening == nullptr)
            continue;

        if (entry.opening->done.load (std::memory_order_acquire))
        {
            if (entry.opening->replaces)
                finishReloading (id, entry);
            else
                finishOpening (id, entry);

            anyOpened = true;
        }
        else
        {
            anyOpening = true;
        }
    }

    // Those that a render gave back, once they have told what they did there; the answers that came; then those that said they
    // changed and are quiet since asked unasked, so that a store, which doesn't wait, finds their own states (known bug 166).
    // Looked at again while any is asked, or may be, or is still to come back.
    endLoans();
    takeAnswers();
    auto statesIn = true, anyUnasked = false, anyReturning = false;

    for (auto& [id, entry] : entries)
    {
        if (entry.instance == nullptr)
            continue;

        pruneReports (id, *entry.instance);
        const auto waitedFor = ! waitingForStates.empty() && wantedStates.contains (id);

        if (entry.loan != Entry::Loan::none)
        {
            const auto isReturning = entry.loan == Entry::Loan::returning;
            anyReturning = anyReturning || isReturning;
            statesIn = statesIn && ! (waitedFor && isReturning);
            continue;
        }

        // At once while a save waits: one it waits for whose answer is older than its changes as the save asked is asked
        // again, once (askAgainIfOlder()). The save waits for its own asks alone (known bug 166: one asked unasked meanwhile
        // held it off).
        const auto askedAgain = waitedFor && askAgainIfOlder (id, *entry.instance);

        if (! askedAgain && entry.instance->shouldBeAsked())
            entry.instance->askState (HostedPlugin::Ask::changedAndAnswering, true);

        statesIn = statesIn && ! (waitedFor && entry.instance->isAskingState());
        anyUnasked = anyUnasked || entry.instance->isAskingState() || entry.instance->isStateUnasked();
    }

    if (! anyOpening && ! anyUnasked && ! anyReturning && answering.empty() && (waitingForStates.empty() || statesIn))
        stopTimer();

    if (anyOpened)
    {
        if (listener != nullptr)
            listener->pluginLatencyChanged();

        host.sendChangeMessage();
    }

    // Last, what waited for the loads taken out first: what is called may let go of this.
    const auto loaded = anyOpening ? std::vector<std::function<void()>>() : std::exchange (waitingForLoads, {});

    if (! waitingForStates.empty() && statesIn)
        callWaiting (true);

    for (const auto& then : loaded)
        then();
}

void PluginInstances::callWaiting (bool allIn)
{
    // Each once, taken out first; and nothing of this touched after them, which one may let go of all the same.
    wantedStates.clear();

    for (const auto& then : std::exchange (waitingForStates, {}))
        then (allIn);
}

bool PluginInstances::askStates (bool all)
{
    return askStates (all ? HostedPlugin::Ask::all : HostedPlugin::Ask::changed);
}

bool PluginInstances::askStates (HostedPlugin::Ask which)
{
    auto statesIn = true;

    // The plug-ins asked now are those a wait waits for (known bug 166: one asked unasked meanwhile isn't), each by its
    // count of changes as it was asked.
    if (waitingForStates.empty())
        wantedStates.clear();

    for (auto& [id, entry] : entries)
    {
        if (entry.instance != nullptr && entry.loan != Entry::Loan::none)
        {
            // The song holds one that a render has as it was frozen. One that the render gave back is waited for until it has
            // told what it did there, and asked then, if it did anything (endLoans(), timerCallback()).
            if (entry.loan == Entry::Loan::returning)
            {
                wantedStates.try_emplace (id, Wanted { entry.instance->countStateChanges(), false });
                statesIn = false;
            }
        }
        else if (entry.instance != nullptr)
        {
            // An answer to an earlier ask taken in first, so that this one asks again (a store's or one asked unasked, which
            // may be older than the plug-in's changes since); one still to come is asked again, once, when it is in, if the
            // plug-in changed after it was asked (timerCallback()). Auto Save asks again one that didn't answer before,
            // which a store doesn't (store()).
            entry.instance->takeAskedStateIfIn(); // never given up on here: it would be asked again at once, for ever
            entry.instance->askState (which);

            if (betweenAskAndLook != nullptr)
                std::exchange (betweenAskAndLook, nullptr)();

            if (entry.instance->isAskingState() && ! wantedStates.contains (id))
                wantedStates[id] = { entry.instance->countStateChanges(), false };

            // An answer to an earlier ask that came since the look above is in only if it is as new as the changes asked for.
            const auto in = entry.instance->takeAskedState() && ! askAgainIfOlder (id, *entry.instance);
            statesIn = in && statesIn;
        }
    }

    return statesIn;
}

bool PluginInstances::askAgainIfOlder (DeviceID id, HostedPlugin& instance)
{
    const auto wanted = wantedStates.find (id);

    if (wanted == wantedStates.end() || wanted->second.askedAgain || instance.isAskingState()
        || instance.hasGivenStateSince (wanted->second.changes))
        return false;

    wanted->second.askedAgain = true;
    instance.askState (HostedPlugin::Ask::all);
    return instance.isAskingState(); // not one whose helper has gone
}

void PluginInstances::whenStatesIn (bool all, std::function<void (bool)> then)
{
    whenStatesIn (all ? HostedPlugin::Ask::all : HostedPlugin::Ask::changed, std::move (then));
}

void PluginInstances::whenStatesIn (HostedPlugin::Ask which, std::function<void (bool)> then)
{
    if (askStates (which) && waitingForStates.empty())
    {
        then (true);
        return;
    }

    waitingForStates.push_back (std::move (then));
    startTimer (lookMilliseconds);
}

void PluginInstances::giveUpStates()
{
    // As for a time-out: the states the plug-ins gave last stay.
    for (auto& [id, entry] : entries)
        if (entry.instance != nullptr)
            entry.instance->takeAskedState (0.0, true);

    callWaiting (false);
}

juce::StringArray PluginInstances::getAsked() const
{
    juce::StringArray names;

    for (const auto& [id, entry] : entries)
        if (entry.instance != nullptr
            && (entry.instance->isAskingState() || (entry.loan == Entry::Loan::returning && wantedStates.contains (id))))
            names.addIfNotAlreadyThere (findName (song, id));

    return names;
}

juce::StringArray PluginInstances::getOlderStates() const
{
    juce::StringArray names;

    for (const auto& [id, entry] : entries)
        if (entry.instance != nullptr && entry.instance->hasMissedState())
            names.addIfNotAlreadyThere (findName (song, id));

    return names;
}

void PluginInstances::listen (DeviceID id, HostedPlugin& instance)
{
    const auto refOf = [&instance, id] (int parameter)
    {
        const auto& infos = instance.getParameterInfos();
        return juce::isPositiveAndBelow (parameter, (int) infos.size()) ? ParameterRef { id, infos[(size_t) parameter].id }
                                                                        : ParameterRef {};
    };

    // A value it set itself: a VALUE of the song's takes it in, without an undo step, and the song tells what listens to it.
    // No automation begins to be written of the values that a state or a program set, or that it came back with after a crash.
    instance.onParameterChanged = [this, id, refOf, &instance] (int parameter, float value, bool isGiven)
    {
        const auto ref = refOf (parameter);

        if (! ref.isValid())
            return;

        {
            const juce::ScopedValueSetter<bool> writing (storing, true);
            setPluginValueOutsideHistory (song, id, ref.parameter, value); // by ID: it holds no element
        }

        // A change of its own (the helper tells no value set by hand it was given), which the next save stores: an unsaved
        // change.
        noteReport (id, instance, isGiven);
        std::optional<Song::ManyValuesSetByHand> many;

        if (isGiven)
            many.emplace (song);

        song.tellValueSetByHand (ref, value, true);
        lookSoon();
    };

    // A value a program the song set set: the song's own, as the program is (which the next save stores with the plug-in's
    // state), for what plays the song alone: no unsaved change, no undo step, and no one's touch.
    instance.onParameterSetByProgram = [this, refOf] (int parameter, float value)
    {
        if (const auto ref = refOf (parameter); ref.isValid())
            song.tellValueSetByProgram (ref, value);
    };

    instance.onGesture = [this, refOf] (int parameter, bool starting)
    {
        if (const auto ref = refOf (parameter); ref.isValid() && listener != nullptr)
            listener->pluginGestureChanged (ref, starting);
    };

    // Its own settings changed: an unsaved change, which the next save stores.
    instance.onStateChanged = [this, id, &instance] (bool isGiven)
    {
        noteReport (id, instance, isGiven);
        lookSoon();
    };

    instance.onLatencyChanged = [this]
    {
        if (listener != nullptr)
            listener->pluginLatencyChanged();
    };

    // Its program changed otherwise than by the song's program changes: what plays it sends the song's again at the next chase.
    instance.onProgramChanged = [this, id]
    {
        if (listener != nullptr)
            listener->pluginProgramChanged (id);
    };

    // Asked for its state once it is quiet after a change, whoever made it.
    instance.onStateMayChange = [this] { lookSoon(); };
    lookSoon(); // one opened from no state of the song's is asked for its own
}

bool PluginInstances::isOnLoan (DeviceID id) const
{
    const auto found = entries.find (id);
    return found != entries.end() && found->second.loan != Entry::Loan::none;
}

void PluginInstances::lendFrozen (DeviceID id)
{
    if (const auto found = entries.find (id); found != entries.end() && found->second.instance != nullptr)
    {
        found->second.loan = Entry::Loan::lent;
        found->second.instance->lend();
    }
}

void PluginInstances::takeBackFrozen()
{
    for (auto& [id, entry] : entries)
    {
        if (entry.loan != Entry::Loan::lent)
            continue;

        // What automation or modulation moved goes back to its value set by hand now: nothing moves it any more.
        if (entry.instance != nullptr)
            entry.instance->setMovedByEngine (std::span<const int>());

        entry.loan = Entry::Loan::returning;
        lookSoon();
    }
}

HostedPlugin* PluginInstances::findComingBack() const
{
    for (const auto& [id, entry] : entries)
        if (entry.instance != nullptr && (entry.loan == Entry::Loan::returning || entry.instance->isComingBack()))
            return entry.instance.get();

    return nullptr;
}

void PluginInstances::endLoans()
{
    // Found first: one that is given the song's state again is looked for among the entries.
    std::vector<DeviceID> back;

    for (const auto& [id, entry] : entries)
        if (entry.loan == Entry::Loan::returning && (entry.instance == nullptr || entry.instance->hasToldRender()))
            back.push_back (id);

    for (const auto id : back)
    {
        auto& entry = entries.at (id);
        const auto returned = entry.instance != nullptr ? entry.instance->takeBack() : HostedPlugin::Returned::asLent;

        // Given its values, and still to tell what that did.
        if (returned == HostedPlugin::Returned::stillTelling)
            continue;

        entry.loan = Entry::Loan::none;

        if (entry.instance == nullptr)
            continue;

        // One that isn't on its program any more is given the song's settings again, as a version's are given: what it says of
        // them as it takes them is no change, as the song has them. Where the song has only its program yet, as it was frozen,
        // it is asked for the settings that it has on that, for the next save.
        if (returned == HostedPlugin::Returned::onAnotherProgram)
        {
            takeFromSong (id, song.getValues()->deviceStore.get(), true);

            if (getPluginStateBytes (song, id).get().isEmpty())
                entry.instance->askState (HostedPlugin::Ask::all, true);
        }

        // A state it was asked for before this may be one from the middle of the render: whatever waits for it, or is to write
        // it, waits for the one it has now.
        const auto changes = entry.instance->countStateChanges();

        for (auto& waiting : answering)
            if (waiting.id == id && waiting.instance == entry.instance)
                waiting.changes = changes;

        if (const auto wanted = wantedStates.find (id); wanted != wantedStates.end())
            wanted->second.changes = changes;
    }
}

void PluginInstances::sync()
{
    // Those the song no longer holds go (what plays them may hold them until its plan is handed back).
    std::set<DeviceID> held;

    for (const auto& device : findPlugins (song))
        held.insert (device.id);

    std::erase_if (entries,
                   [&held] (const auto& entry)
                   {
                       if (held.contains (entry.first))
                           return false;

                       if (entry.second.instance != nullptr)
                           letGoOf (*entry.second.instance);

                       return true;
                   });

    // In the background, beside each other (known bugs 69 and 166): as the song opens, as one is added, and as an undo or a
    // redo brings one back.
    for (const auto& device : findPlugins (song))
        if (! entries.contains (device.id))
            open (device.id, device.plugin, true);

    synced = true;
}

std::optional<PluginInstances::Status> PluginInstances::getStatus (DeviceID id)
{
    if (! isPlugin (song, id))
        return {};

    const auto instance = find (id);
    const auto found = entries.find (id);

    if (found != entries.end() && found->second.opening != nullptr)
        return Status::loading; // a crashed one reloading too

    if (instance != nullptr)
        return instance->hasCrashed() ? Status::crashed : Status::playing;

    return found != entries.end() ? found->second.unloaded : Status::missing;
}

std::optional<PluginState> PluginInstances::getState (DeviceID id)
{
    const auto status = getStatus (id);

    if (! status.has_value())
        return {};

    switch (*status)
    {
        case Status::playing:
            return PluginState::playing;
        case Status::loading:
            return PluginState::loading;
        case Status::crashed:
        case Status::crashedWhileLoading:
            return PluginState::crashed;
        case Status::failedToLoad:
            return PluginState::didntLoad;
        case Status::missing:
            return PluginState::missing;
        case Status::off:
            return PluginState::off;
    }

    return {};
}

juce::String PluginInstances::getError (DeviceID id) const
{
    const auto found = entries.find (id);
    return found != entries.end() && found->second.instance == nullptr && found->second.opening == nullptr ? found->second.error
                                                                                                           : juce::String();
}

bool PluginInstances::reload (DeviceID id, Reloaded then)
{
    const auto identity = findIdentity (song, id);
    const auto status = getStatus (id);

    if (! identity.has_value() || ! status.has_value()
        || (*status != Status::crashed && *status != Status::crashedWhileLoading && *status != Status::failedToLoad))
        return false;

    // One whose helper went opens in a new one, the same instance, from the state it last had: its own, the user's latest
    // settings; unless it crashed again since it was reloaded so, before anything of it changed, when those settings may be
    // what it crashes for: from the state the song holds then (known bug 166), which its notice says. In the background
    // (known bug 166: the message thread waited for the helper to start and the plug-in to open): it loads meanwhile, the
    // engine skipping it as a crashed one.
    if (*status == Status::crashed)
    {
        // Its own last state kept aside whatever is tried (the one kept already, if the last reload opened it from the
        // song's); the song's tried in its place only for a crash soon after a reload from its own, which its own may be
        // what it crashes for; the next reload tries its own again, as does one that fails (finishReloading()). By hand, it
        // is tried though it crashed as it reloaded before.
        auto& entry = entries[id];
        auto& instance = *entry.instance;
        host.forgetCrashWhileLoading (instance.getDescription());
        const auto now = devices::Clock::getMilliseconds();
        const auto keptAside = entry.reloadedFromSong && entry.ownState.has_value() && instance.getLastState() == entry.songStateTried;
        const auto own = keptAside ? *entry.ownState : instance.getLastState(); // its newer one, if it gave one since
        const auto fromSong =
            ! entry.reloadedFromSong && entry.reloadedTime.has_value() && now - *entry.reloadedTime < getSoonAfterReload();
        const auto tried = fromSong ? getPluginState (song, id) : own;
        instance.setLastState (tried);

        auto opening = std::make_shared<Opening>();
        opening->then = std::move (then);
        opening->replaces = true;
        opening->fromSong = fromSong;
        opening->own = own;
        opening->tried = tried;
        const auto what = PluginHost::describeReopening (instance, tried);
        opening->sampleRate = what.sampleRate;
        opening->program = what.program;
        startOpening (entry, std::move (opening), what);
    }
    else
    {
        if (const auto known = findKnownPlugin (host, *identity))
            host.forgetCrashWhileLoading (*known);

        open (id, *identity, true, std::move (then));
    }

    host.sendChangeMessage(); // what shows it shows it loading
    return true;
}

namespace
{
    constexpr double defaultSoonAfterReload = 5000.0; // how soon a crash after a reload from its own state falls back
    std::atomic<double> soonAfterReload { defaultSoonAfterReload };
} // namespace

void PluginInstances::setSoonAfterReload (double milliseconds) noexcept
{
    soonAfterReload = milliseconds >= 0.0 ? milliseconds : defaultSoonAfterReload;
}

double PluginInstances::getSoonAfterReload() noexcept
{
    return soonAfterReload.load();
}

void PluginInstances::setBetweenAskAndLook (std::function<void()> call)
{
    betweenAskAndLook = std::move (call);
}

bool PluginInstances::wasReloadedFromSong (DeviceID id) const
{
    const auto found = entries.find (id);
    return found != entries.end() && found->second.reloadedFromSong;
}

int PluginInstances::getGeneration (DeviceID id) const
{
    const auto found = entries.find (id);
    return found != entries.end() ? found->second.generation : 0;
}

std::uint64_t PluginInstances::getSerial (DeviceID id) const
{
    const auto found = entries.find (id);
    return found != entries.end() ? found->second.serial : 0;
}

void PluginInstances::takeSerial (Entry& entry)
{
    // One count for every song's instances, so that no entry, made anew after one went, has another's; atomic, as a render
    // without a session opens its instances on its own thread.
    static std::atomic<std::uint64_t> next { 0 };
    entry.serial = ++next;
}

void PluginInstances::store (DeviceID id)
{
    store (std::vector { id });
}

void PluginInstances::store (const std::vector<DeviceID>& ids)
{
    // Nothing waits for a plug-in (known bug 166: these waited for those whose states may have changed, up to 10 seconds):
    // what each gave last is written now, which is its own state unless it changed a moment ago (it is asked as it changes:
    // timerCallback()); and those that said they changed since, and answered when last asked (a save just before took the
    // rest, and asks again one that didn't), are asked at once, their answers written into the same
    // elements as they come (outside the undo history, as this is: a device taken away gets its answer where an undo
    // brings it back from). One that doesn't answer keeps the state it gave last. One whose answer to an earlier ask (a
    // save's, or one asked unasked) is still to come is asked again once that answer is in, if it changed since that ask,
    // and has the later answer written (takeAnswers()).
    for (const auto id : ids)
    {
        if (const auto found = entries.find (id);
            found != entries.end() && found->second.instance != nullptr && found->second.loan == Entry::Loan::none)
        {
            const auto identity = findIdentity (song, id);

            if (! identity.has_value())
                continue;

            auto& instance = *found->second.instance;
            instance.askState (HostedPlugin::Ask::changedAndAnswering);
            write (id, *identity, instance);

            // Asked: which device of the ID it is for, by the store's state entry as it holds it now.
            if (instance.isAskingState())
                answering.push_back ({ .id = id,
                                       .identity = *identity,
                                       .stateAsked = getPluginStateBytes (song, id),
                                       .instance = found->second.instance,
                                       .changes = instance.countStateChanges() });
        }
    }

    if (! answering.empty())
        startTimer (lookMilliseconds);
}

void PluginInstances::takeAnswers()
{
    // Every answer that came, taken in; those a store asked for, written where it stored them. Where the song has another
    // instance of it by then (an undo brought the device back, opened from what was there), that one is given what came.
    // Given up on once their time has passed only while a save waits for them, or a store: Auto Save gives up on its own
    // asks itself, and would ask again one given up on here before it looked (AutosaveTimer).
    for (auto& [id, entry] : entries)
        if (entry.instance != nullptr)
        {
            if (waitingForStates.empty())
                entry.instance->takeAskedStateIfIn();
            else
                entry.instance->takeAskedState();
        }

    for (auto& waiting : std::exchange (answering, {}))
    {
        // That of one lent to a render, from before it, is written once it is as the song holds it again (endLoans()).
        if (isOnLoan (waiting.id) || ! waiting.instance->takeAskedState())
        {
            answering.push_back (std::move (waiting));
            continue;
        }

        // An answer to an ask from before the changes the store counted is older than the plug-in's state as it was stored: it
        // is asked again, at its present count, and that answer is the one written. One whose helper has gone, or that didn't
        // answer in time (then counted as given: hasGivenStateSince()), keeps what it gave last.
        if (! waiting.instance->hasGivenStateSince (waiting.changes))
        {
            waiting.instance->askState (HostedPlugin::Ask::all);

            if (waiting.instance->isAskingState())
            {
                answering.push_back (std::move (waiting));
                continue;
            }
        }

        // An answer is written, by the device's ID, only for the device it was asked for: while the store's state entry of the
        // ID is still the one it held as the answer was asked for (by its identity: the Undo of the device's removal brings
        // back that same entry; a version or a preset brings other bytes, whether the same instance plays the device or not).
        const auto found = entries.find (waiting.id);
        const auto now = found != entries.end() ? found->second.instance : nullptr;
        const auto* values = song.getValues();
        const auto* held = values->deviceStore.get().states.find (waiting.id.getRaw());
        const auto heldBytes = held != nullptr ? *held : PluginBytes();
        const auto isTheSongs = heldBytes.bytes == waiting.stateAsked.bytes;

        if (now == waiting.instance)
        {
            if (isTheSongs)
                write (waiting.id, waiting.identity, *waiting.instance);

            continue;
        }

        // Another instance plays the device now (an undo brought it back), or none (a step took it away): the old one's
        // answer given to another instance only while it is as it opened, from what the store holds; one changed since keeps
        // its own (known bug 166: the old answer overwrote what was set in the new one).
        if (isTheSongs && (now == nullptr || (! now->hasChangedSinceOpened() && heldBytes.get() == now->getLastState())))
        {
            write (waiting.id, waiting.identity, *waiting.instance);

            if (now != nullptr)
                takeFromSong (waiting.id, values->deviceStore.get());
        }

        letGoOf (*waiting.instance);
    }
}

void PluginInstances::write (DeviceID id, const PluginIdentity& identity, HostedPlugin& instance)
{
    const juce::ScopedValueSetter<bool> writing (storing, true);
    StoredPlugin stored;

    // Its settings, as it last gave them, or as it last had them, if its helper went or didn't give them in time: then the
    // song keeps what it holds rather than nothing (none taken away but for a state of its own now). And its program.
    const auto& block = instance.getLastState();

    if (block.getSize() > 0 || ! instance.isStateOlder())
        stored.state = &block; // the instance's, for this call alone

    // How far it holds the changes the plug-in said it made: the versions count those after as still to commit (known bug
    // 166), as its answer, written in later, then shows.
    song.setDeviceChangesHeld (id.getRaw(), countReportsHeld (id, instance));

    // With it, the plug-in's ID in its format (a VST3's class ID, from its preset file), and the version of the plug-in that
    // made it, which the versions name when it changes (each where there is one).
    stored.formatID = sandbox::readVst3ClassID (block);

    if (const auto known = findKnownPlugin (host, identity); known.has_value())
        stored.version = known->version;

    stored.program = instance.getPrograms().size() > 1 ? instance.getProgram() : -1;

    // Its values set by hand, each a VALUE: those the song holds, which a program that the song's MIDI set may have set since;
    // and those that automation or modulation moves, which its settings don't hold as set by hand (the engine plays the moved
    // ones). As the instance has them, not as what plays in its place has: that may still be the silence it loaded behind, or
    // the version of it that crashed, until the next plan. None that a state given set and the plug-in is still to tell: this
    // has it from before that state. And of an instance that is the device's no more (an answer that came late), none that the
    // song holds: it holds them as they were as the instance went, or as they were set since.
    const auto found = entries.find (id);
    const auto isDevices = found != entries.end() && found->second.instance.get() == &instance;
    const auto keep = [&stored, &instance] (int index)
    {
        if (instance.knowsValueSetByHand (index))
            stored.values.push_back (
                { .parameter = instance.getParameterInfos()[(size_t) index].id, .value = instance.getParameterValue (index) });
    };

    if (isDevices)
        for (const auto& held : getPluginValues (song, id))
            if (const auto index = instance.findParameter (held.parameter); index >= 0)
                keep (index);

    if (auto* session = findSession (song))
    {
        const auto& infos = instance.getParameterInfos();

        for (size_t i = 0; i < infos.size(); ++i)
            if (session->getPlayer().isMoved ({ id, infos[i].id }) && (isDevices || ! findPluginValue (song, id, infos[i].id).has_value()))
                keep ((int) i);
    }

    // Into the store, by the device's ID (DeviceStore.h): for a device a step took out of the song meanwhile (an answer that
    // came after it went) too, which the store keeps for an Undo of the step.
    storePluginOutsideHistory (song, id, stored);
}

void PluginInstances::storeTrack (TrackID track)
{
    auto tracks = getTracksInFolder (song, track);
    tracks.insert (tracks.begin(), track);
    std::vector<DeviceID> ids;

    // Each one's plug-ins by their IDs, in its devices' order, those in its containers' chains too (Mixer.h: getDeviceOutline()).
    for (const auto id : tracks)
        for (const auto& device : getDeviceOutline (song, id))
            if (device.form == DeviceValue::Form::plugin)
                ids.push_back (device.id);

    store (ids);
}

void PluginInstances::storeAll()
{
    std::vector<DeviceID> ids;

    for (const auto& device : findPlugins (song))
        ids.push_back (device.id);

    store (ids);
}

//==============================================================================
void PluginInstances::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // The plug-ins scanning found changed, or one crashed or was reloaded: one that wasn't installed may load now (one kept
    // off, or that crashed as it loaded, waits for a reload by hand).
    for (const auto& device : findPlugins (song))
    {
        if (const auto found = entries.find (device.id); found != entries.end() && found->second.instance == nullptr)
            if (found->second.unloaded == Status::missing && ! found->second.wasKnown && findKnownPlugin (host, device.plugin).has_value())
                open (device.id, device.plugin, synced);
    }
}

void PluginInstances::takeFromSong (DeviceID id, const DeviceStore& store, bool once)
{
    // A preset loaded into it, or an undo of one: its program, then its settings, whichever of them changed, so that the
    // settings are never overridden by a program set after them (an undo takes back the settings first); then the values set by
    // hand, as setUp() gives them: its settings have them where they were moved to, or from before they were set. All from the
    // store as it is handed (DeviceStore.h).
    const auto found = entries.find (id);

    if (found == entries.end() || found->second.instance == nullptr)
        return;

    auto& instance = *found->second.instance;
    found->second.isGivenOnce = once;

    if (const auto* wanted = store.programs.find (id.getRaw()); wanted != nullptr && *wanted != instance.getProgram())
        instance.setProgram (*wanted);

    const auto* state = store.states.find (id.getRaw());
    const juce::MemoryBlock none;
    instance.setState (state != nullptr ? state->get() : none);
    giveValues (instance, getPluginValues (store, id));
    instance.keepAsSong();
    lookSoon();
}

void PluginInstances::giveSongState (DeviceID id)
{
    if (! isPlugin (song, id))
        return;

    if (givingOnce.begun > 0)
        givingOnce.named.insert (id);
    else
        takeFromSong (id, song.getValues()->deviceStore.get());
}

void PluginInstances::beginGivingOnce()
{
    if (givingOnce.begun++ == 0)
        givingOnce.before = getSongState (song);
}

bool PluginInstances::endGivingOnce()
{
    if (--givingOnce.begun > 0)
        return false;

    // By what the song holds alone: a value a plug-in held as the song first set one is for that step's own Undo
    // (DeviceStoreValue.h: rule (a)), which gives it where this doesn't hold it.
    const auto before = std::exchange (givingOnce.before, {});
    auto settings = std::exchange (givingOnce.named, {});
    const auto after = getSongState (song);
    const auto& now = after.deviceStore;
    const auto changes = findChanges (before.deviceStore, now);
    const auto isSongs = [] (const std::optional<PluginValueEntry>& entry) { return entry.has_value() && entry->isSongs; };

    for (const auto& change : changes.states)
        settings.insert (DeviceID::fromRaw (change.key));

    for (const auto& change : changes.programs)
        settings.insert (DeviceID::fromRaw (change.key));

    for (const auto& change : changes.pluginValues)
        if (isSongs (change.before) && ! isSongs (change.after))
            settings.insert (change.key.device);

    // Those too that something else than the song's steps changed, though the song may hold of them what it held before. But
    // where the song plays on with the same program changes for a plug-in, it stays on the program they put it on: what the
    // song stores of it may be from before them.
    auto anyStrayed = false;

    for (const auto& [id, entry] : entries)
    {
        if (entry.instance == nullptr || ! isPlugin (song, id))
            continue;

        const auto strayed = entry.instance->getStrayed();
        const auto playsOnAlike =
            strayed.byPrograms && isSongPlaying (song) && getProgramChanges (before, id) == getProgramChanges (after, id);

        if (strayed.byItself || (strayed.byPrograms && ! playsOnAlike))
        {
            settings.insert (id);
            anyStrayed = true;
        }
    }

    for (const auto id : settings)
        takeFromSong (id, now, true);

    for (const auto& change : changes.pluginValues)
        if (isSongs (change.after) && ! settings.contains (change.key.device))
            takeValueFromSong (change.key.device, change.key.parameter, change.after->value);

    return anyStrayed;
}

void PluginInstances::keepAsSong()
{
    // Without the program changes they were sent while the song plays, as one may still be on its way.
    for (const auto& [id, entry] : entries)
        if (entry.instance != nullptr)
            entry.instance->keepAsSong (! isSongPlaying (song));
}

void PluginInstances::takeValueFromSong (DeviceID id, const juce::String& parameter, float value)
{
    const auto found = entries.find (id);

    if (found == entries.end() || found->second.instance == nullptr)
        return;

    if (const auto index = found->second.instance->findParameter (parameter); index >= 0)
        found->second.instance->setParameterValue (index, value);

    lookSoon();
}

void PluginInstances::deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>& changes, const DeviceStore& now)
{
    // What the song changed of a plug-in, given to its instance as the store tells it: a state, a program, or a value set by
    // hand that went and left nothing to give (its settings' again): the device's program, its state and the values set by
    // hand, once for each device the call names; then the values set by hand that changed (or the held one an Undo of a first
    // comes back to), after them: a state given after a value set by hand would override it (a version brought back, and its
    // Redo). Nothing of its own writes (storing), which the store tells inside them; nor of a move through several steps,
    // which gives them once at its end (endGivingOnce()).
    if (storing || givingOnce.begun > 0)
        return;

    using Kind = SongValues::DeviceStoreChange::Kind;
    std::vector<DeviceID> settings;

    for (const auto& change : changes)
        if ((change.kind == Kind::state || change.kind == Kind::program
             || (change.kind == Kind::pluginValue && change.went && ! change.valueToGive.has_value()))
            && std::find (settings.begin(), settings.end(), change.item) == settings.end())
            settings.push_back (change.item);

    for (const auto id : settings)
        takeFromSong (id, now);

    for (const auto& change : changes)
        if (change.kind == Kind::pluginValue && change.valueToGive.has_value())
            takeValueFromSong (change.item, change.parameter, *change.valueToGive);
}

void PluginInstances::noteReport (DeviceID id, const HostedPlugin& instance, bool isGiven)
{
    // An unsaved change, counted by the song: but for what it tells of the settings it was given as a version was shown, as
    // Now came back or as a render gave it back, which the song has.
    if (const auto found = entries.find (id); isGiven && found != entries.end() && found->second.isGivenOnce)
        song.markDeviceReported (id.getRaw());
    else
        song.markChangedOutsideHistory (id.getRaw());

    // And which of the plug-in's changes it came with, so that a state written later says how far it holds them (write()).
    auto& noted = reports[id];
    noted.push_back ({ instance.countStateChanges(), song.getChangesOutsideHistory (id.getRaw()) });

    // Of one that never answers, as a knob turns dozens of times a second: the first and the latest kept, those between
    // let go (a state held is then taken to hold fewer of them, which shows a change to commit at worst).
    if (noted.size() > maxReportsKept)
        noted.erase (noted.begin() + 1, noted.end() - (std::ptrdiff_t) (maxReportsKept / 2));
}

void PluginInstances::pruneReports (DeviceID id, const HostedPlugin& instance)
{
    // As answers come in: those the state it last had holds forgotten but the last of them, which says how many it holds.
    const auto found = reports.find (id);

    if (found == reports.end())
        return;

    auto& noted = found->second;

    if (! instance.isStateOlder())
    {
        noted.clear();
        return;
    }

    auto keepFrom = noted.begin();

    for (auto it = noted.begin(); it != noted.end(); ++it)
        if (it->first <= instance.getStateTakenAt())
            keepFrom = it;

    noted.erase (noted.begin(), keepFrom);
}

size_t PluginInstances::countReportsKept (DeviceID id) const
{
    const auto found = reports.find (id);
    return found != reports.end() ? found->second.size() : 0;
}

int PluginInstances::countReportsHeld (DeviceID id, const HostedPlugin& instance)
{
    // The song's count of the plug-in's own changes as of the state it last had: all of them for one that is its own (and
    // the reports before it forgotten), else those that came with changes up to the one it was taken at.
    const auto now = song.getChangesOutsideHistory (id.getRaw());
    auto& noted = reports[id];

    if (! instance.isStateOlder())
    {
        noted.clear();
        return now;
    }

    auto held = noted.empty() ? now : noted.front().second - 1;

    for (const auto& [changes, count] : noted)
        if (changes <= instance.getStateTakenAt())
            held = count;

    return held;
}

void PluginInstances::lookSoon()
{
    // Not started again while it runs: changes many times a second would put it off for ever.
    if (! isTimerRunning())
        startTimer (lookMilliseconds);
}

//==============================================================================
HostedPlugin* findPluginInstance (const Song& song, DeviceID id)
{
    auto* session = findSession (song);
    return session != nullptr ? session->getPlugins().find (id).get() : nullptr;
}

std::uint64_t getPluginSerial (const Song& song, DeviceID id)
{
    auto* session = findSession (song);
    return session != nullptr ? session->getPlugins().getSerial (id) : 0;
}

bool hasCrashed (const Song& song, DeviceID id)
{
    const auto status = getPluginStatus (song, id);
    return status == PluginInstances::Status::crashed || status == PluginInstances::Status::crashedWhileLoading;
}

bool needsReload (const Song& song, DeviceID id)
{
    return hasCrashed (song, id) || getPluginStatus (song, id) == PluginInstances::Status::failedToLoad;
}

std::optional<PluginInstances::Status> getPluginStatus (const Song& song, DeviceID id)
{
    auto* session = findSession (song);
    return session != nullptr ? session->getPlugins().getStatus (id) : std::nullopt;
}

void whenPluginStatesIn (const Song& song, HostedPlugin::Ask which, std::function<void (bool)> then)
{
    if (auto* session = findSession (song))
        session->getPlugins().whenStatesIn (which, std::move (then));
    else
        then (true);
}

void giveUpPluginStates (const Song& song)
{
    if (auto* session = findSession (song))
        session->getPlugins().giveUpStates();
}

juce::StringArray getPluginsAnswering (const Song& song)
{
    auto* session = findSession (song);
    return session != nullptr ? session->getPlugins().getAsked() : juce::StringArray();
}

bool reloadPlugin (Song& song, DeviceID id, PluginInstances::Reloaded then)
{
    auto* session = findSession (song);
    return session != nullptr && session->getPlugins().reload (id, std::move (then));
}
} // namespace phazite
