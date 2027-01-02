// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in hosted in a helper process (docs/design.md, section 19), as the song has it: a song's PluginInstances owns it
// (PluginInstances.h). What the model asks of a plug-in (its parameters by their own IDs, how their values read, its
// programs, its state) goes to the helper's instance of it (sandbox/client/RemoteInstance.h), whose own facts (its latency,
// its tail, whether it takes a sidechain) are read there (getRemote()). Phazite's engine plays the instance's channel itself
// (SandboxedProcessor.h), live and in its renders (exports, stems, freezing, bouncing), which wait for the plug-in for as
// long as it takes. One block at a time goes through the channel: the engine never waits for a render to be done with it,
// and skips the block instead. What the plug-in changes itself (its parameters, with the gestures around them, its latency,
// its state) is told on the message thread, through the functions set here (onParameterChanged and those after it). Its
// editor is a window of the helper's, which a window of the app's shows (app/SandboxedEditor.h). If its helper goes (a
// crash, or ended for a hang), it is crashed: it plays nothing, shows no editor, and keeps the state it last had.
#pragma once

#include "model/plugins/internal/LoadedPlugins.h"
#include "sandbox/client/RemoteInstance.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace phazite
{
class HostedPlugin final : public LoadedPlugin,
                           private sandbox::RemoteInstance::Listener,
                           private juce::AsyncUpdater,
                           private juce::Timer
{
public:
    // The instance opened in a helper, which this owns from now on, as the plug-in described, from a state (the one it has
    // until it gives or is given another); what keeps its helper (which it keeps until the instance has closed there), and
    // what it calls first as it goes.
    HostedPlugin (std::unique_ptr<sandbox::RemoteInstance>, const juce::PluginDescription&, const juce::MemoryBlock& openedFrom,
                  std::shared_ptr<void> keepHelper, std::function<void()> onGone);
    ~HostedPlugin() override;

    sandbox::RemoteInstance& getRemote() noexcept { return *remote; }

    // The channel, for one block: held while it plays, which the audio thread never waits for (tryHold()), and a render
    // does (hold()). let() gives it back. The message thread waits for it only to put a reloaded plug-in in place of a
    // crashed one (replaceRemote()), which a render lets go of within a slice of its wait (waitForAnswer()); its preparing
    // doesn't wait for a render that holds it for as long as a plug-in takes (prepareToPlay()).
    bool tryHold() noexcept;
    void hold() noexcept;
    void let() noexcept;
    bool isHeld() const noexcept { return held.load (std::memory_order_acquire); } // for the tests (a render that waits holds it)

    // The blocks handed over to its helper so far, by whatever plays it (live playback, a render: any thread), so that one
    // that handed a block over can tell whether others went through the channel before it took the answer.
    std::uint64_t countHandOvers() const noexcept { return handOvers.load (std::memory_order_acquire); }
    void noteHandOver() noexcept { handOvers.fetch_add (1, std::memory_order_acq_rel); }

    // The program changes of the song's MIDI among those blocks' events (any thread), counted before each is handed over: what
    // one sets of the plug-in is neither a step of the song's nor a change of the plug-in's own.
    std::uint32_t countProgramsSent() const noexcept { return programsSent.load (std::memory_order_acquire); }
    void noteProgramsSent (std::uint32_t number) noexcept { programsSent.fetch_add (number, std::memory_order_acq_rel); }

    // What else than the song's steps changed it since it was last as the song holds it (keepAsSong()): itself, in its own
    // window say, but not what it tells as it takes a state or a program given to it; and the program changes it was sent. It is
    // as the song holds it once it has been given all that the song holds of it, and where what it is by then is taken for the
    // song's (PluginInstances::keepAsSong()). Message thread.
    struct Strayed
    {
        bool byItself = false, byPrograms = false;
    };

    Strayed getStrayed() const noexcept;
    void keepAsSong (bool withPrograms = true) noexcept; // or its own changes alone

    // Whether its helper has gone (any thread), and its being told so (by the plug-in host, on any thread); then what it
    // calls on the message thread (the plug-in host's, which tells the views).
    bool hasCrashed() const noexcept { return crashed.load (std::memory_order_acquire); }
    void helperLost();
    std::function<void()> onLost;

    // Whether the helper it is in now still runs, asked later from anywhere on the message thread, after this has gone too
    // (a socket of its editor's that waits for the helper's window to leave it: app/SandboxedEditor.h).
    std::function<bool()> watchHelper() const;

    // Its plug-in opened again in another helper (at a sample rate, for its channel's limits), in place of the one whose
    // helper went, with what keeps that helper and what it calls as it goes: the song's instances, what the engine plays and
    // its window keep this instance (PluginInstances::reload()), and with it the places of its parameters. So only one that
    // opened with the parameters this has, each in its place: another version of the plug-in, installed meanwhile, may have
    // others, and plays as an instance of its own, which takes over from this one (known bug 293). The engine skips its
    // blocks meanwhile. Each tells the values it opened with, where they differ from those this had (onParameterChanged), but
    // for those that stay Phazite's (getValuesKept()). What it reopens from: its plug-in, the
    // state it last had, its program, and the sample rate and longest block it was last prepared for (none before it was),
    // which a crashed one keeps too, so that one that went in a render at another rate comes back at the rate it plays at
    // now.
    bool hasParametersOf (const sandbox::RemoteInstance&) const noexcept;
    void replaceRemote (std::unique_ptr<sandbox::RemoteInstance>, double openedAtRate, std::shared_ptr<void> keepHelper,
                        std::function<void()> onGone);
    void takeOverFrom (const HostedPlugin& gone); // with what had changed the crashed one since it was as the song holds it
    const juce::PluginDescription& getDescription() const noexcept { return description; }
    const juce::MemoryBlock& getLastState() const noexcept { return lastState; }

    // The values set by hand that the state it last had doesn't hold, by their parameters' own IDs, which a reload gives the
    // plug-in after that state (message thread): of the parameters Phazite's engine moves, which are in its state where they
    // were moved to; and those set since its helper went, which reached no plug-in (one set before may be what it crashed
    // for, and goes). Of a state given to it since, which sets those moved too, the ones set after it alone.
    std::vector<std::pair<juce::String, float>> getValuesKept() const;

    // Whether Phazite has a parameter's value set by hand (message thread): not while it is one that a state given to the
    // plug-in set, which the plug-in is still to tell (setState()).
    bool knowsValueSetByHand (int parameter) const noexcept;

    // Prepared by a live plan's processor (SandboxedProcessor) for the rate and longest block it plays at live (message
    // thread): its channel, without waiting (isPreparing()), unless its helper has gone or a render holds it (playLive()
    // prepares it then). And the two it was last prepared for so, which a reload opens it at (any thread).
    void prepareToPlay (double sampleRate, int maximumBlockSize);
    double getPreparedRate() const noexcept { return preparedRate.load (std::memory_order_relaxed); }
    int getPreparedBlockSize() const noexcept { return preparedBlockSize.load (std::memory_order_relaxed); }

    // Prepared by a render's processor (SandboxedProcessor) for the render's rate and longest block, kept apart from those
    // it plays at live (message thread), the first time with a hold of the render's on it (takesHold), which the processor
    // lets go of as it goes (letGoOfRender(), any thread). While any render holds it, its channel is for the renders' rate
    // (two at once play at one rate), and a live prepare meanwhile (a live plan made again) only keeps the live rate. As the
    // last lets go, the plug-in is told that it plays live again, now rather than as the first live block comes, which the
    // switch would make late (nothing waits for the helper), and its channel prepared for the live rate and block: once the
    // helper has given back the block that a cancelled render left it on, which is the render's to its end (isPreparing()).
    // The engine skips its live blocks until then. On the message thread, at once there, else at the timer's next look.
    // Whether a render holds it; and whether none does, and its helper, if it hasn't gone, is still to be told that it plays
    // live (any thread).
    void prepareToRender (double sampleRate, int maximumBlockSize, bool takesHold);
    void letGoOfRender();
    bool isRendered() const noexcept { return renders.load (std::memory_order_acquire) > 0; }
    bool isLiveWanted() const noexcept { return liveWanted.load (std::memory_order_acquire) && ! isRendered() && ! hasCrashed(); }

    // No render holds it (message thread): the plug-in told that it plays live, and its channel prepared for the live rate
    // and block if it isn't (what the last render's letting go does; nothing while a render holds it). Whether its helper is
    // still to answer that it does.
    void playLive();
    bool isComingBack() const noexcept;

    // Lent to a render that plays a frozen track again (PluginInstances::lendFrozen()), until it is taken back: what it does
    // to itself meanwhile, a control or a program that its notes turned, its settings changed, is none of the song's. So
    // Phazite keeps the values it has of it, and tells none of it. Message thread, but isLent() any.
    //
    // Taken back once it has told all that it did in the render (hasToldRender(): no render holds it, and its helper has
    // answered that it plays live again, with what it changed told before), it is given the values that it turned, or that
    // the render moved, as Phazite has them. What it does as it takes them, another control turned or its settings changed,
    // is none of the song's either: it is still lent until it has told that too, and is taken back once more then. Back at
    // last, it is as it was lent, or on another program, which may have changed more of its settings than it told: whoever
    // has it back gives it the song's again, with the program.
    enum class Returned
    {
        stillTelling,
        asLent,
        onAnotherProgram
    };

    void lend();
    bool isLent() const noexcept { return lent.load (std::memory_order_acquire); }
    bool hasToldRender() const noexcept;
    Returned takeBack();

    // Whether its channel for the rate and the longest block it was last prepared for is still to come (any thread): asked of
    // the helper without waiting, once the helper has given back the block it kept then, if it kept one, and once a render
    // that holds the channel (waiting for the plug-in, as long as it takes) has let go of it, if prepared meanwhile (the
    // message thread's timer finishes it then); or whether the helper is still to be told that it plays live again, which
    // waits for its block the same way (letGoOfRender()). The engine skips its blocks meanwhile, and a render (the channel
    // held, the block back) waits for the channel itself (finishPreparing()).
    // The message thread looks a hundred times a second, and ends its helper once the block has been kept as long as a hang
    // takes, or the channel hasn't come in a minute. Nothing waits for the plug-in so (known bug 166: the message thread
    // waited for the helper, behind whatever else it did): cancelling a render that it keeps a block of doesn't wait for
    // the helper, which can't prepare it until it gives the block back.
    bool isPreparing() const noexcept { return preparing.load (std::memory_order_acquire); }
    bool finishPreparing (const std::atomic<bool>* cancelled = nullptr); // whether it is prepared then, for what was asked

    // The message thread's looks at a channel still to come, so far (for the tests).
    int countPreparingLooks() const noexcept { return preparingLooks; }

    // The block handed over last waited for, a little at a time, from a thread that may wait (a render's), the channel held,
    // for as long as the plug-in takes over it: until the helper answers it (played), its helper has gone (gone), or
    // cancelled is set.
    enum class Answer
    {
        played,
        gone,
        cancelled
    };

    Answer waitForAnswer (const std::atomic<bool>& cancelled) noexcept;

    // The values set since the last block, as the block's changes at its start (on the thread that plays it, the channel
    // held). And a value a block that wasn't played left a parameter at (automation's, or the value set by hand it gives back
    // to, which comes once), kept for the next block as such a value is, without changing the value set by hand (on the
    // thread that plays the blocks): a parameter that nothing moves any more by then goes to its value set by hand as it is
    // then, which may have been set since.
    void takeChanges (sandbox::BlockInfo&, sandbox::ParameterChange*, int maxChanges) noexcept;
    void keepChange (int parameter, float value) noexcept;

    // The parameters (by their places) whose values Phazite's engine sends with each block, as its automation and
    // modulation move them (SandboxedProcessor.h): a value set by hand of one of them goes with the engine's blocks rather
    // than to the plug-in at once, so that it never comes between them. One moved no more goes back to its value set by hand,
    // as if it were set now: a change of the plug-in's state, which has it where it was moved to, and a value that stays
    // Phazite's through a reload if its helper has gone; one that a state given set, as the plug-in tells it. Message thread.
    void setMovedByEngine (std::span<const int> parameters);
    void setMovedByEngine (int parameter, bool);

    // Its parameters, by their places in the plug-in's list: as the helper told them as it opened (their own IDs, names,
    // labels, steps and defaults); one's place by its own ID (-1 for none); its value set by hand, from 0 to 1; and another
    // set, which goes to the plug-in at once, unless Phazite's engine moves the parameter (then it goes with the engine's
    // blocks), and none that is no number (known bug 181): what the plug-in, or a program the song's MIDI set, set of the
    // parameter before the helper had this is older, and isn't taken. Message thread; a value set on another goes with the
    // next block.
    const std::vector<sandbox::ParameterInfo>& getParameterInfos() const noexcept override { return remote->getInfo().parameters; }
    int findParameter (const juce::String& ownID) const override;
    float getParameterValue (int parameter) const override;
    void setParameterValue (int parameter, float value);

    // How a value reads, as the plug-in writes it, and the value a text reads as ("-6 dB"), from 0 to 1, as the plug-in reads
    // it: each asked of its helper without waiting (known bug 166: each kept the message thread a quarter of a second at
    // most). A value's text the plug-in wrote before comes at once; else the value as a number, with the helper asked (one
    // value of a parameter at a time, the newest asked for meanwhile next), and whenKnown called once, on the message thread,
    // as its answer comes or doesn't come in a state's time (getStateMilliseconds()), so that what shows it asks again. A text
    // read calls back once the plug-in has read it, however long that takes while its helper lives, with none for what it
    // reads as no number (known bug 181) or if its helper goes first: never a number the plug-in didn't give (the review of
    // known bug 166: a text read as a value from 0 to 1 set "-6 dB" to the bottom). What is still to come as this goes, or leaves its song (answerTextsAsGone(), which what
    // plays it may still hold), is answered with nothing, a message later. Message thread.
    juce::String describeValue (int parameter, float value, std::function<void()> whenKnown = {}) override;
    void readValue (int parameter, const juce::String& text, std::function<void (std::optional<float>)> then) override;
    void answerTextsAsGone();
    bool isAskingTexts() const noexcept { return ! textAsks.empty() || ! valueAsks.empty(); } // for the tests
    int countTextLooks() const noexcept { return textLooks; } // the looks at their answers so far (for the tests)

    // Whether it has an input for a sidechain, after its main ones, as the helper told it.
    bool hasSidechain() const override { return remote->getInfo().hasSidechain; }

    // What the plug-in changes itself, told on the message thread: a value of its own, as its window or a program of its own
    // set it, by the parameter's place, or (isGiven) as a state or a program that Phazite gave it did, or the state it opened
    // from again after a crash; what its own window grabs and lets go of, a message after the values that came with the
    // gesture, for the automation Phazite's engine writes by hand; its state (anything it keeps that its values don't say),
    // or (isGiven) that it changed as it took one that Phazite gave it; and its latency.
    std::function<void (int parameter, float value, bool isGiven)> onParameterChanged;
    std::function<void (int parameter, bool starting)> onGesture;

    // A value a program the song's MIDI set set (message thread): the song's own, no change of the plug-in's, which this
    // has taken in.
    std::function<void (int parameter, float value)> onParameterSetByProgram;
    std::function<void (bool isGiven)> onStateChanged;
    std::function<void()> onLatencyChanged;

    // Its program changed otherwise than by a program change the song played (message thread): in its own window or with a
    // state of its own, as the helper tells it, or as Phazite sets it a program or gives it a state (a preset, an undo, a
    // version), whatever program that leaves it on. What plays it forgets the program it sent it last, so that the next chase
    // sends the song's again. A program the song's MIDI set, which the helper tells as the song's, isn't one.
    std::function<void()> onProgramChanged;
    std::function<void()> onStateMayChange; // any change counted that may have changed its state, whoever made it (message thread)

    // What its editor in the helper tells (message thread), for the editor's window in Phazite: its new size, as the
    // plug-in resized it; and a key Phazite takes over it, down or let go, by its code and modifiers (JUCE's).
    std::function<void (int width, int height)> onEditorResized;
    std::function<void (bool isDown, int keyCode, int modifiers, int scanCode)> onEditorKey;

    // How long a block of so many samples may take in real time before it is late: as long as it lasts, but a millisecond
    // at least (or as long as the longest block of the device's, where that is shorter), so that a block the engine cut
    // short (at a loop's end, after a count-in) isn't late for the round trip to the helper alone.
    static std::int64_t getDeadlineNanoseconds (int numSamples, int maximumBlockSize, double sampleRate) noexcept;

    // The plug-in's programs by name, as the helper told them as it opened (none for a plug-in without any); the one it is
    // on: as it opened, then as it was last set or the helper last told since; and another chosen, which the helper sets in
    // turn, without waiting (nothing for one it hasn't). One whose helper has gone keeps the one chosen, which it reopens on.
    // Message thread.
    const std::vector<juce::String>& getPrograms() const noexcept { return remote->getInfo().programs; }
    int getProgram() const noexcept { return programWhileGone.value_or (remote->getProgram()); }
    void setProgram (int);

    // A state given to it (a preset's, an undo's, a version's), which the helper sets in turn, without waiting, and which is
    // the state it last had from now on (getLastState()), its helper gone or not. A state is as the helper gives it: a VST3's
    // its format's own preset file (.vstpreset), which other hosts and DAWproject read (sandbox/core/Vst3State.h); another
    // format's as JUCE gives it. Given after the values set by hand while its helper was gone, it has its say over them, as
    // over those a plug-in that runs has. It sets by hand what Phazite's engine moves too: each value Phazite has once the
    // plug-in has told it, or once a crashed one is reloaded (an empty state sets nothing). Message thread.
    void setState (const juce::MemoryBlock&);

    // The state a crashed one is to be opened again from, the one it last had from now on: a reload's choice between its own
    // and the song's (PluginInstances::reload()), after which the values set since its helper went are still to be given.
    void setLastState (const juce::MemoryBlock&);

    // Its state asked for without waiting (message thread), so that a save asks every plug-in at once and the message thread
    // waits for none (known bugs 69 and 89): of any (a save by hand, closing); of one whose state may have changed since it
    // last gave it or was given one (a value or a program set, by Phazite or by the plug-in, its settings said to have
    // changed, or its window open since: a plug-in needn't say what its window changes), whether or not it answered when
    // last asked (Auto Save); or of one that said it changed (a value or a program set, its settings said to have changed)
    // and answered when last asked (a store, or asked unasked: shouldBeAsked()). Not again while an answer is still to come,
    // nor of one whose helper has gone; and an answer still to come is
    // given up as it is given a state, which that answer would be older than. takeAskedState() takes the answer in once it
    // has come (the state it last had from then on), waiting for it until a time
    // (juce::Time::getMillisecondCounterHiRes(); none for 0), and gives it up once the state's time limit has passed since
    // it was asked (the state it had before stays), or with giveUp: true once no answer is still to come.
    enum class Ask
    {
        all,
        changed,
        changedAndAnswering
    };

    void askState (Ask, bool unasked = false); // unasked: by nothing that waits for it (shouldBeAsked())
    bool takeAskedState (double waitUntil = 0.0, bool giveUp = false);
    void takeAskedStateIfIn(); // the answer taken in if it has come; one asked unasked given up on after its time
    bool isAskingState() const noexcept { return stateAsked != nullptr; }
    bool mayHaveChangedState() const noexcept;
    bool isStateOlder() const noexcept;   // than the plug-in's: it may have changed since it last gave its state, unasked or unanswered
    bool hasMissedState() const noexcept; // older as it didn't give its own: not when it was asked last, or before its helper went

    // Whether it is time to ask it for its state, unasked, so that the state it last gave is its own by the time a store
    // writes it without waiting (PluginInstances::store()): it said it changed (a value or a program set, by Phazite or by
    // it, its settings said to have changed), and has been quiet since for a moment (a knob turned in its window isn't asked
    // at each step), or at the latest a second after its first change since it was asked, as changes go on; and no sooner
    // after its last ask than ten times as long as that answer took; it isn't asked already, and answered when last asked.
    // The answers that came, counted, and how long the last took (for the tests' measures).
    bool shouldBeAsked() const noexcept;
    int countAnswers() const noexcept { return answers; }
    double getLastAnswerMilliseconds() const noexcept { return lastAnswerMilliseconds; }
    bool isStateUnasked() const noexcept; // as shouldBeAsked(), but for the moment and an answer to come: it may be, later

    // The changes counted so far (above), and whether it has answered an ask made since so many, or didn't in time.
    int countStateChanges() const noexcept { return stateChanges; }
    int getStateTakenAt() const noexcept { return stateTakenAt; } // the count the state it last had is as of (-1: none)
    bool hasGivenStateSince (int changes) const noexcept { return stateTakenAt >= changes || stateMissedAt >= changes; }

    // Opened in the background as its project opened, while the engine played silence in its place (message thread): the
    // first processor made of it then fades its sound in, as after a block it didn't play (SandboxedProcessor.h).
    void joinLate() noexcept { joinsLate = true; }
    bool takeJoinLate() noexcept { return std::exchange (joinsLate, false); }

    // Its editor shown (in Phazite's window: app/SandboxedEditor.h) and closed: while one is, and since, until it next
    // gives its state, its state may have changed.
    void editorOpened() noexcept;
    void editorClosed() noexcept;

    // What it was set to as it opened (the values the song sets by hand, which it sets again at each opening) counted as no
    // change of its state, which is the one it opened from, if it opened from one.
    void keepStateAsOpened() noexcept;
    bool hasChangedSinceOpened() const noexcept { return stateChanges != openedAt || givenSinceOpened; } // or given a state

    // How long a state may take to come or go, for a plug-in that never answers (shorter in the tests).
    static void setStateMilliseconds (int) noexcept;
    static int getStateMilliseconds() noexcept;

    // How long a channel for another rate may take to come before the helper is taken for hung (a minute; shorter in the
    // tests).
    static void setPrepareMilliseconds (int) noexcept;
    static int getPrepareMilliseconds() noexcept;

    // How long a state or a program given to it may take to be set before the helper is taken for hung if its message thread
    // doesn't answer the heartbeat by then (a minute, as a plug-in may take to load: a sampler that reads its library;
    // shorter in the tests). Meanwhile its live blocks are answered unplayed (host/core/Instance.h), and the helper isn't
    // taken for hung; past it, the heartbeat's limit later, it is: nothing else would end a helper whose plug-in never
    // comes back from being given a state.
    static void setSettingMilliseconds (int) noexcept;
    static int getSettingMilliseconds() noexcept;

    // For the tests: whether a state or a program given to it is still being set in its helper.
    bool isGivingState() const noexcept;

private:
    std::shared_ptr<void> keepHelper; // let go of after the instance has closed in it
    std::function<void()> onGone;
    std::unique_ptr<sandbox::RemoteInstance> remote;
    const juce::PluginDescription description;
    std::atomic<bool> crashed { false }, held { false };
    std::atomic<bool> anyPending { false }; // a value set while a block played, for the next
    std::atomic<std::uint64_t> handOvers { 0 };
    std::atomic<std::uint32_t> programsSent { 0 };
    std::uint32_t programsSentAsSong = 0;     // getStrayed()'s, as it was last as the song holds it
    int ownChanges = 0, ownChangesAsSong = 0; // and the changes of its own told so far, with those by then (message thread)
    juce::MemoryBlock lastState;              // as it opened from, or was last taken or given: what one whose helper has gone keeps
    std::optional<int> programWhileGone;      // the program chosen since its helper went (setProgram())

    // On the message thread: the changes that may have changed its state, counted; the count lastState was taken or given at
    // (-1 for none: it opened from nothing), and the last it was asked at and didn't answer; and the answer still to come,
    // asked at a count, since a time.
    int stateChanges = 0, stateTakenAt = -1, stateMissedAt = -1, stateAskedAt = 0;
    double changedAt = 0.0;                                          // as the last of them was (juce::Time::getMillisecondCounterHiRes())
    int openedAt = 0;                                                // the count as it opened (keepStateAsOpened())
    double firstUnaskedChangeAt = 0.0, lastAnswerMilliseconds = 0.0; // shouldBeAsked()'s
    int answers = 0;
    bool givenSinceOpened = false;
    void noteStateChange() noexcept;
    sandbox::Answer<sandbox::messages::GetState> stateAsked;
    double stateAskedSince = 0.0;
    bool stateAskedUnasked = false;

    // The answers to the states and programs given (message thread), each kept until it has come, so that it holds off the
    // helper's hang while the plug-in takes it, until the setting's time is up from when the helper started on it
    // (getSettingMilliseconds(); the helper takes what it is given in turn, and starts on one as it answers the one before).
    std::vector<std::shared_ptr<sandbox::Helper::Reply>> given;
    void keepGiven (std::shared_ptr<sandbox::Helper::Reply>);
    // Its editors shown now, and shown or closed (counted, and as its state was asked); and whether one has shown since its
    // state was last taken.
    int editorsOpen = 0, editorMoves = 0, editorMovesAtAsk = 0;
    bool editorSinceTaken = false;
    bool joinsLate = false;

    // A parameter's value as Phazite has it (getParameterInfos() tells the rest of it): the value now; and one kept for the
    // next block by another thread than the message thread (setParameterValue(), keepChange()), which the thread that plays
    // that block takes once.
    struct Parameter
    {
        float getValue() const noexcept { return value.load (std::memory_order_relaxed); }
        void setValue (float newValue) noexcept { value.store (newValue, std::memory_order_relaxed); }

        void keepPending (float newValue) noexcept
        {
            pending.store (newValue, std::memory_order_relaxed);
            isPending.store (true, std::memory_order_release);
        }

        bool takePending (float& newValue) noexcept
        {
            if (! isPending.exchange (false, std::memory_order_acquire))
                return false;

            newValue = pending.load (std::memory_order_relaxed);
            return true;
        }

        std::atomic<float> value { 0.0f }, pending { 0.0f };
        std::atomic<bool> isPending { false };

        // Whether Phazite's engine moves it (setMovedByEngine()): set on the message thread, asked on any.
        bool isMoved() const noexcept { return moved.load (std::memory_order_relaxed); }
        std::atomic<bool> moved { false };

        // Message thread: set by hand since its helper went; whether a state given set it, and its value is still to come
        // (setState()); what its helper had been given as it was last set by hand (RemoteInstance::countGiven()); and whether
        // its value stays Phazite's through a reload (getValuesKept()), as it does for one the engine moves too.
        bool setWhileGone = false, comesWithState = false;
        bool turnedLent = false; // while it is lent, by itself or by the render: it gets Phazite's back (takeBack())
        std::int64_t setNumber = 0;
        bool isKept() const noexcept { return setWhileGone || (isMoved() && ! comesWithState); }
    };

    std::int64_t stateNumber = 0; // what its helper had been given with the last state (message thread)

    std::vector<Parameter> parameters;            // by their places, as many as it first opened with (a block reads them: never resized)
    std::unordered_map<juce::String, int> places; // each parameter's, by its own ID
    std::vector<int> movedByEngine;

    // The sample rate and longest block it was last prepared for (asked of it on the message thread), and the rate its
    // channel is for (changed with the channel held); whether that channel waits for the helper's block, and since when (in
    // getNanoseconds()).
    std::atomic<double> preparedRate { 0.0 };
    std::atomic<int> preparedBlockSize { 0 };
    std::atomic<double> renderRate { 0.0 }; // the renders', while one holds it (prepareToRender())
    std::atomic<int> renderBlockSize { 0 };
    std::atomic<int> renders { 0 };   // the renders' processors that hold it
    std::atomic<bool> lent { false }; // isLent()
    int programAsLent = 0;
    int timesGivenBack = 0;                                 // how often takeBack() has given it its values, in this loan
    sandbox::Answer<sandbox::messages::PlayLive> liveAsked; // its helper's answer that it plays live again (message thread)
    std::atomic<bool> liveWanted { false };                 // given back by a render, and its helper not told yet (isLiveWanted())
    double getAimedRate() const noexcept;                   // what its channel is to be for: the renders' while one holds it, else the live
    int getAimedBlockSize() const noexcept;
    double channelRate = 0.0;
    std::atomic<bool> preparing { false };
    std::atomic<std::int64_t> preparingSince { 0 }; // set as preparing begins, with the channel held or not (prepareToPlay())
    std::unique_ptr<sandbox::RemoteInstance::Preparing> prepareAsked; // the channel asked of the helper, until it comes (held)
    int preparingLooks = 0;                                           // countPreparingLooks()

    // A value the plug-in told, and whether a program that the song's MIDI set has set the parameter since.
    struct ChangedValue
    {
        sandbox::RemoteInstance::ToldValue told;
        bool isOlder = false;
    };

    // What came from the helper, for the message thread.
    juce::CriticalSection lock;
    std::vector<ChangedValue> changedByPlugin;                    // each parameter's last value, once, in the order they first came
    std::vector<int> changedSlots;                                // each parameter's place there, or -1
    std::vector<sandbox::RemoteInstance::ToldValue> setByProgram; // as they came, a program the song set setting them
    // Each parameter's gesture as the helper told it last between two turns, and whether it began one meanwhile, as values
    // are kept: nothing dropped, however many came, so that every begin is paired with its end (the second review of known
    // bug 181: an end dropped past a cap left a gesture begun, and Touch writing).
    struct GestureTold
    {
        bool pending = false, begun = false, sawBegin = false;
    };

    std::vector<GestureTold> gesturesTold; // by parameter
    std::vector<int> gesturesByPlugin;     // the parameters told, each once, in the order they first came
    bool latencyCame = false, stateCame = false, programCame = false, programPlayedCame = false, lossCame = false;
    std::int64_t ownStateAfter = -1; // what its helper had been given by the last change of its settings that was its own, or -1

    struct EditorKey
    {
        bool isDown = false;
        int keyCode = 0, modifiers = 0, scanCode = 0;
    };

    std::vector<EditorKey> editorKeys;
    std::optional<std::pair<int, int>> editorSize;

    // The gestures the plug-in ended, told a message after the values that came with them (so that a pass of touch has
    // them before it ends).
    struct EndedGestures final : juce::AsyncUpdater
    {
        explicit EndedGestures (HostedPlugin& o)
            : owner (o)
        {
        }

        void handleAsyncUpdate() override { owner.endGestures(); }
        HostedPlugin& owner;
    };

    EndedGestures endedGestures { *this };
    std::vector<int> gesturesToEnd;
    std::vector<bool> inGesture; // each parameter's, as onGesture was told it (message thread)
    void endGestures();

    // The texts asked of the helper (describeValue(), readValue()), until their answers come, looked at a hundred times a
    // second while any is to come; and the values' texts the plug-in wrote, by parameter and value (forgotten all at once
    // past a few thousand), and the last of each parameter's.
    struct TextAsk
    {
        int parameter = 0;
        float value = 0.0f;
        sandbox::Answer<sandbox::messages::ParameterText> reply;
        double since = 0.0;
        std::vector<std::function<void()>> whenKnown;
        std::optional<float> next; // the value asked for since, which is asked once this answer is in
    };

    struct ValueAsk
    {
        juce::String text;
        sandbox::Answer<sandbox::messages::ParameterValue> reply;
        double since = 0.0;
        std::function<void (std::optional<float>)> then;
    };

    struct TextAnswers final : juce::Timer
    {
        explicit TextAnswers (HostedPlugin& o)
            : owner (o)
        {
        }

        void timerCallback() override { owner.takeTextAnswers(); }
        HostedPlugin& owner;
    };

    std::vector<TextAsk> textAsks; // one for each parameter at most
    std::vector<ValueAsk> valueAsks;
    std::map<std::pair<int, float>, juce::String> texts;
    TextAnswers textAnswers { *this };
    int textLooks = 0; // countTextLooks()
    void takeTextAnswers();

    void parameterChanged (const sandbox::RemoteInstance::ToldValue&) override;
    void programPlayed() override;
    void parameterSetByProgram (const sandbox::RemoteInstance::ToldValue&) override;
    void gestureChanged (int index, bool starting) override;
    void latencyChanged (int samples) override;
    void stateChanged (std::int64_t after, bool isGiven) override;
    void programChanged() override;
    void parametersChanged (const std::vector<sandbox::ParameterInfo>&) override {}
    void editorResized (int width, int height) override;
    void editorKey (bool isDown, int keyCode, int modifiers, int scanCode) override;
    void handleAsyncUpdate() override;
    void timerCallback() override; // a channel that waits for the helper's block

    bool isPrepared() noexcept;                                    // its channel for the rate and block asked (held)
    void prepareNow();                                             // its channel asked for them, or taken in once it has come (held)
    void stopLooking();                                            // the timer stopped, unless a render gave it back meanwhile
    void prepareChannel (double sampleRate, int maximumBlockSize); // for what it aims at, held for a block's length at most
    void prepareHeld();                                            // prepareToPlay()'s, with the channel held

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HostedPlugin)
};
} // namespace phazite
