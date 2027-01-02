// SPDX-License-Identifier: AGPL-3.0-or-later
// The plug-ins a song holds, each an instance in its helper (HostedPlugin.h), by its device's ID: made from the
// device's element in the song (Schema.h: DEVICE, a plug-in's), which names the plug-in, and what the song stores of it
// (DeviceStore.h: its state and its program), whose values set by hand it then takes; made again when the song gets the
// device back (an undo), and let go of when the song no longer has it. A playback session owns one for its project
// (player/playback/internal/PlaybackSession.h).
// What a plug-in changes itself (in its own window) comes back to the song: its values set by hand, which a VALUE the song
// has takes in without an undo step; its gestures; its state, which isn't stored until the song is saved or copied, but
// counts as an unsaved change (Song::markChangedOutsideHistory()); and its latency, which needs a new plan. What the song
// changes of a plug-in (a preset loaded into it, an undo, a value set by a control) goes to its instance. The song's store
// of its devices' states (Song::setDeviceStateStore()) is this one's while it lives. Message thread only, but for what it
// opens in the background.
//
// Nothing here keeps the message thread waiting for a helper (known bugs 69, 89 and 166): every plug-in a session's song
// holds opens in the background, each in its helper, beside each other (those it holds as it opens, one added, one an undo
// brings back, one scanning finds, one reloaded), the song playing meanwhile without it (silent in its place), each coming in
// as it is ready (the session's plan made again) with what the song set it to meanwhile; a save asks
// them all for their states at once and writes once the answers are in or their time is up (whenStatesIn()), a plug-in
// that doesn't answer keeping the state it last gave (getOlderStates() names it); a store that isn't a save (a copy, a
// commit, a preset, a window closed) writes what each gave last, asking those that may have changed, and a plug-in that
// says it changed is asked once it is quiet, so that what it gave last is its own (known bug 166); and an instance let go
// of closes in its helper, which goes on a thread of the host's, without anything waiting for either (PluginHost.h).
#pragma once

#include "HostedPlugin.h"
#include "PluginHost.h"
#include "model/base/IDs.h"
#include "model/base/ParameterRef.h"
#include "model/base/PluginIdentity.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/SongValues.h"
#include "model/plugins/internal/LoadedPlugins.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace phazite
{
class PluginHost;
class Song;

class PluginInstances final : public LoadedPlugins,         // what the song asks of them, as what plays it has them
                              private SongValues::Listener, // what the song stores of its plug-ins (deviceStoreChanged())
                              private juce::ChangeListener, // the plug-ins scanning found, which a missing one may now be among
                              private juce::Timer           // what opens in the background, and the states asked for
{
public:
    // For the plug-ins a song holds, at a sample rate: each made as it is first found or synced.
    PluginInstances (Song&, PluginHost&, double sampleRate);
    ~PluginInstances() override;

    // A device's instance, its opening begun from its element if it hasn't begun (in the background once the session has
    // synced; at once for a song no session plays, whose render, on a thread of its own, has its own instances); nullptr for
    // a device that isn't a plug-in, or one that doesn't load (still loading, missing, crashed as it loaded, or off:
    // getStatus()).
    std::shared_ptr<HostedPlugin> find (DeviceID);
    LoadedPlugin* findPlugin (DeviceID) override; // the same, for the song

    // Begins to open the plug-ins the song holds and has none for, in the background (the song's session's: known bug 166,
    // one added or brought back by an undo opened while the message thread waited), and lets go of those it no longer holds,
    // abandoning any still opening.
    void sync();

    // How a plug-in plays: in its helper; still loading, in the background (as the song opened, as it was added or brought
    // back, or as it is reloaded); crashed (its helper went, a crash or a hang it was ended for, and it keeps the state it
    // last had); crashed as it loaded, which keeps it off until it is reloaded; its load ended without it for another
    // reason than either (its helper didn't start, or stopped as it started, it took too long, its helper refused it:
    // getError() says which), until it is reloaded; missing (not installed here, until scanning finds it); or off, while
    // plug-ins don't load after a crash of Phazite's (PluginHost::setLoadsPlugins()). Nothing for a device that isn't a
    // plug-in.
    enum class Status
    {
        playing,
        loading,
        crashed,
        crashedWhileLoading,
        failedToLoad,
        missing,
        off
    };

    // Whether any plug-in is still loading, or one; and which, by the names the song gives them. And what to do once none is,
    // called on the message thread (at once if none is), each once, unless this goes first.
    bool isLoading() const;
    bool isLoading (DeviceID) const;
    juce::StringArray getLoading() const override;
    void whenLoaded (std::function<void()>);

    // The plug-ins' states asked for at once, without waiting: every plug-in's (a save by hand, closing), or those whose state
    // may have changed since they last gave or were given it (Auto Save). Then called back once on the message thread, with
    // true once every answer is in or given up on as its time passed, or with false at once if this goes first (a version
    // switched to, the project closed) or the wait is given up by hand (giveUpStates(): the states the plug-ins gave last
    // are kept, as for a time-out). What it calls must not take this down then and there: it posts what does. And the
    // plug-ins whose states the song holds are older than theirs as they didn't give them: they didn't answer when they were
    // asked last, or their helper went first (one that merely changed since it gave its own isn't among them).
    void whenStatesIn (bool all, std::function<void (bool allIn)>) override;
    void whenStatesIn (HostedPlugin::Ask, std::function<void (bool allIn)>); // asking as askState() does
    void giveUpStates();
    juce::StringArray getOlderStates() const override;
    juce::StringArray getAsked() const; // those whose answers are still to come, by name

    // Whether it still looks at its plug-ins (one opening, asked for its state, answering a store, or still to be asked): for
    // the tests, which wait until it doesn't, when whatever was to come of them has come.
    bool isLooking() const noexcept { return isTimerRunning(); }

    // For the tests: its timer's looks so far, and whether anything waits for the states (whenStatesIn()).
    int countLooks() const noexcept { return looks; }
    bool isWaitingForStates() const noexcept { return ! waitingForStates.empty(); }

    // The same asked for, again as they change (none asked twice while its answer is to come), without a call: whether every
    // answer is in, or given up on, now.
    bool askStates (bool all) override;

    std::optional<Status> getStatus (DeviceID);
    std::optional<PluginState> getState (DeviceID) override; // the same, for the song: a crash while it loaded is a crash

    // Why a plug-in that has no instance didn't load, as its last opening said (not installed, its helper didn't start, it
    // took too long, it crashed as it loaded, its helper went); none while it loads, or once it has loaded.
    juce::String getError (DeviceID) const override;

    // A crashed plug-in, or one whose load ended without it (failedToLoad), opened again, in the background (known bug 166:
    // the message thread waited for its helper to start and the plug-in to open): in a new helper from the state it last
    // had, then with what the song set of it since it went, as the same instance, unless another version of it, installed
    // meanwhile, has other parameters or has them in other places (then as one of its own: known bug 293); or, one that
    // crashed or failed as it loaded, loaded again from the song; loading meanwhile (getStatus()). False, calling nothing,
    // for one that is neither or is reloading; else then is called once it has reloaded (true) or failed (false, with why),
    // unless the device or this goes first. Its windows make its editor again (getGeneration()).
    using Reloaded = std::function<void (bool reloaded, const juce::String& error)>;
    bool reload (DeviceID, Reloaded then);
    int getGeneration (DeviceID) const; // one more at each reload

    // Which instance a device's plug-in has, as a number: a new one, never given before by any of these, each time its
    // instance is set (opened, opened in the background, reloaded in a new helper, or taken away as it opens anew); 0 for a
    // device it holds nothing of. What plays it keys what it reads of the instance (its parameters' steps) by it.
    std::uint64_t getSerial (DeviceID) const;

    // Whether the last reload of a crashed one opened it from the state the song holds, rather than its own last: it crashed
    // again soon after a reload from its own (within so many milliseconds: five seconds; shorter or longer in a test), so
    // that its own may be what it crashes for; the next reload tries its own again.
    bool wasReloadedFromSong (DeviceID) const;
    static void setSoonAfterReload (double milliseconds) noexcept;

    // How many of the changes a plug-in told the store still keeps, to say how far a state holds them (the tests' measure).
    size_t countReportsKept (DeviceID) const;
    static double getSoonAfterReload() noexcept;

    // For the tests: what is called once, on the message thread, as a wait for the states (whenStatesIn(), Auto Save's
    // askStates()) has asked a plug-in and before it looks at the answer, where an answer to an earlier ask can land (a test
    // lets one through there); then forgotten.
    static void setBetweenAskAndLook (std::function<void()>);

    // What the plug-ins keep of their own, stored into their elements in the song, outside the undo history, where it
    // differs from what is there: a plug-in's state, its program, and the values set by hand of the parameters automation or
    // modulation moves (VALUE). One device, a track's (its folder's tracks' and its containers' too), or every one. Nothing
    // waits for a plug-in (known bug 166): each state is the one the plug-in gave last, which is its own unless it changed a
    // moment ago (a plug-in that says it changed is asked for its state once it is quiet, unasked) or doesn't answer; and
    // those that said they changed since are asked at once, their answers written into the same elements as they come.
    // What needs every plug-in's own state now asks first, and goes on once the answers are in (whenStatesIn(), then
    // this): a save, and every command that reads them (Command::needsPluginStates).
    void store (DeviceID) override;
    void storeTrack (TrackID);
    void storeAll();

    // A device's program and state as the song holds them, given to its instance though they may not have changed in the
    // song: what a preset loaded into it sets may be what a store just wrote, the state the plug-in gave last, which needn't
    // be its own.
    void giveSongState (DeviceID) override;

    // For what moves the song through several of its steps at once (PluginsGivenOnce): what the store's changes and
    // giveSongState() would give meanwhile, given once at the end, by what the store holds then against what it held at first,
    // and by what else had changed each plug-in (HostedPlugin::getStrayed()).
    void beginGivingOnce() override;
    bool endGivingOnce() override;
    void keepAsSong() override; // LoadedPlugins.h

    // Hears what the plug-ins change themselves.
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void pluginGestureChanged (const ParameterRef&, bool starting) = 0;
        virtual void pluginLatencyChanged() = 0; // what plays needs a new plan

        // A plug-in's program changed otherwise than by a program change the song played (HostedPlugin::
        // onProgramChanged): what plays it forgets the program it sent it last.
        virtual void pluginProgramChanged (DeviceID) = 0;
    };

    void setListener (Listener* l) noexcept { listener = l; }

    // The sample rate new instances open at (the engine's).
    void setSampleRate (double);

    // A render begins: the plug-ins that came in a moment ago fade in no more as the first processor made of them plays
    // (HostedPlugin::joinLate()), the render's.
    void forgetJoinsLate();

    // A plug-in of a frozen track lent to a render that plays it again (SongPlayer::playFrozenLive()), while the song plays
    // its track's file: what it does to itself from then on, a control or a program that its notes turned, is no change of
    // the song's, which holds it as it was frozen (HostedPlugin::lend()); and it isn't asked for its state, nor does a store
    // write what it has. As the render ends, takeBackFrozen(): nothing moves it any more. But its helper tells what it did
    // on the render's last notes a moment later, so the loan ends only once it has (endLoans()): then it is as the song holds
    // it again (HostedPlugin::takeBack()), with the song's state where it had left its program. A wait for the states waits
    // for that too.
    void lendFrozen (DeviceID);
    void takeBackFrozen();

    // One that is on its way back from a render, if any is: still to answer that it plays live again, or, lent to it, to be as
    // the song holds it. The next render begins only once none is. Otherwise it would play one as the last render left it, and
    // one told in the middle of it that it plays live would be prepared anew there.
    HostedPlugin* findComingBack() const;

private:
    struct Opening; // a plug-in opening in the background

    struct Entry
    {
        std::shared_ptr<HostedPlugin> instance;
        Status unloaded = Status::missing; // why it has no instance, if it has none
        bool wasKnown = false;             // whether scanning had found it as it was opened
        juce::String error;                // why it didn't load
        int generation = 0;
        std::uint64_t serial = 0;                  // getSerial(): renewed by takeSerial() wherever instance is set
        std::shared_ptr<Opening> opening;          // while it loads
        std::optional<double> reloadedTime;        // as it was last reloaded after a crash (juce::Time::getMillisecondCounterHiRes())
        bool reloadedFromSong = false;             // that reload opened it from the song's state, not its own (reload())
        std::optional<juce::MemoryBlock> ownState; // its own last state, kept aside as it was reloaded
        juce::MemoryBlock songStateTried;          // the song's, which that reload opened it from
        bool isGivenOnce = false;                  // its settings were given last by endGivingOnce() or endLoans()

        // lendFrozen(): lent to a render, or given back by it and still to tell what it did there.
        enum class Loan
        {
            none,
            lent,
            returning
        };

        Loan loan = Loan::none;
    };

    Song& song;
    PluginHost& host;
    double sampleRate;
    Listener* listener = nullptr;
    std::map<DeviceID, Entry> entries;
    bool storing = false; // while it writes into the song, which it doesn't take back from it
    bool synced = false;  // the first sync() done
    int looks = 0;        // countLooks()
    std::vector<std::function<void (bool)>> waitingForStates;
    std::vector<std::function<void()>> waitingForLoads;

    void callWaiting (bool allIn);   // what waits for the states, each once
    static void takeSerial (Entry&); // a serial never given before, as its instance is set

    Entry* open (DeviceID, const PluginIdentity&, bool inBackground, Reloaded then = {});
    void startOpening (Entry&, std::shared_ptr<Opening>, const PluginHost::Reopening&);
    void finishOpening (DeviceID, Entry&);
    void finishReloading (DeviceID, Entry&);
    void replaceInstance (DeviceID, Entry&, PluginHost::Opened&); // a crashed one's, by one of what opened (another version)
    void setUp (HostedPlugin&, DeviceID, const juce::MemoryBlock& openedFrom, int openedProgram);
    void listen (DeviceID, HostedPlugin&);
    bool isOnLoan (DeviceID) const; // to a render, or still to tell what it did there
    void store (const std::vector<DeviceID>&);
    // What it keeps, as it last gave it, into the song, by the device's ID (with the plug-in's identity as the song names it).
    void write (DeviceID, const PluginIdentity&, HostedPlugin&);
    void timerCallback() override;
    void lookSoon(); // the timer started, unless it runs

    // The changes each plug-in said it made, by the count of its state's changes each came at and the song's count of its
    // reports then; and the song's count as far as the state it last had holds them (Song::setDeviceChangesHeld()).
    std::map<DeviceID, std::vector<std::pair<int, int>>> reports;
    void noteReport (DeviceID, const HostedPlugin&, bool isGiven);
    void pruneReports (DeviceID, const HostedPlugin&);
    int countReportsHeld (DeviceID, const HostedPlugin&);

    // The answers a store asked for, still to come: for a device, to be written into the song's store by its ID (DeviceStore.h),
    // where the Undo of a step that took the device away meanwhile finds it (the store keeps a removed device's entries); from
    // its instance (kept until then), with the plug-in's identity as the song named it then. Which device of that ID it is
    // for is told by the identity of the store's state entry as it was when the answer was asked for (PluginBytes, by its
    // pointer: model/base/internal/DeviceStoreValue.h, rule (e)): the Undo of the removal brings back that same entry; a
    // version or a preset brings other bytes, and the answer is no longer that device's. An answer to an ask from before the
    // plug-in's changes as the store counted them (one still to come as it stored) is not its state: it is asked again, and
    // that answer is the one written (the rule askAgainIfOlder() holds for the waits).
    struct Answering
    {
        DeviceID id {};
        PluginIdentity identity {};
        PluginBytes stateAsked {};
        std::shared_ptr<HostedPlugin> instance {};
        int changes = 0; // the instance's count of changes as it was stored
    };

    std::vector<Answering> answering;
    void takeAnswers();

    // While a save waits (whenStatesIn()): the plug-ins it asked, by how many changes each had then (asked again, once, if
    // the answer it waits for is to an older ask), which it waits for alone.
    struct Wanted
    {
        int changes = 0;
        bool askedAgain = false;
    };

    std::map<DeviceID, Wanted> wantedStates;
    bool askStates (HostedPlugin::Ask);

    // A plug-in a wait wants whose answer, taken in, is older than its changes as the wait asked (an answer to an ask before
    // it: a store's, or one asked unasked) asked again, once: whether it was. The one rule of both the first look
    // (askStates()) and the timer's (known bug 261: an older answer that came between the first look's ask and its look was
    // taken for the wait's, which went on with the state from before the change).
    bool askAgainIfOlder (DeviceID, HostedPlugin&);
    void endLoans(); // of those that a render gave back and that have told all by now (lendFrozen()): at each of the timer's looks
    // What the song changed of a plug-in (a preset loaded into it, an Undo, a version applied, a value set by hand), given to
    // its instance from the store as it is handed: its program if it differs, its state, then the values set by hand
    // (takeFromSong()); a value set by hand, or the value an Undo of a first one gives back (takeValueFromSong()). Its own
    // writes, inside storing, aside.
    void takeFromSong (DeviceID, const DeviceStore&, bool once = false); // once: as beginGivingOnce()'s hold or a loan ends
    void takeValueFromSong (DeviceID, const juce::String& parameter, float value);
    void deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>&, const DeviceStore& now) override;

    // While beginGivingOnce() holds it: how often it was begun, the song as the first found it, and those named since.
    struct GivingOnce
    {
        int begun = 0;
        SongState before {};
        std::set<DeviceID> named {};
    };

    GivingOnce givingOnce;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE (PluginInstances)
};

// A song's plug-in instance by its device's ID, through its session (none while no session plays it, nor for a device that
// isn't a plug-in or doesn't load); whether a plug-in doesn't play because it crashed (its helper went, or it crashed as it
// loaded); whether it doesn't play until it is reloaded (it crashed, or its load ended without it: Status::failedToLoad);
// and its reload (PluginInstances::reload(), in the background: the engine is given the song again once it is in).
HostedPlugin* findPluginInstance (const Song&, DeviceID);
std::uint64_t getPluginSerial (const Song&, DeviceID); // PluginInstances::getSerial(), 0 without a session
bool hasCrashed (const Song&, DeviceID);
bool needsReload (const Song&, DeviceID);
bool reloadPlugin (Song&, DeviceID, PluginInstances::Reloaded then);

// How a song's plug-in plays (PluginInstances::getStatus()), through its session: nothing without one, or for a device
// that isn't a plug-in.
std::optional<PluginInstances::Status> getPluginStatus (const Song&, DeviceID);

// Through the song's session (none: nothing to wait for): its plug-ins' states asked for as askState() does, and a call once
// they are in (PluginInstances::whenStatesIn(): with true at once without a session); the wait given up; and the plug-ins
// still answering, by name. What editing asks of the song's plug-ins is LoadedPlugins.h's.
void whenPluginStatesIn (const Song&, HostedPlugin::Ask, std::function<void (bool allIn)>);
void giveUpPluginStates (const Song&);
juce::StringArray getPluginsAnswering (const Song&);
} // namespace phazite
