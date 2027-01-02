// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own playback engine: it plays the plan the player builds from the song (Plan.h), handed to it whole, and the
// transport that the message thread asks for. Real-time safe on the audio thread: what it plays comes through a
// handover (Handover.h), what it is asked to do through a lock-free queue, and where it is goes out through values the
// message thread polls. Live, the player's playback host calls process() from the audio device's callback; a render
// makes an engine of its own and calls it in a loop (render()).
//
// The engine connects parts that each hold a job of their own: the move from one plan to the next (PlanSwitch.h), what is
// played live (LiveInput.h), what the message thread asks of the transport (transport/TransportRequests.h), the
// metronome (transport/Metronome.h), the playhead's clock (PlayheadClock.h) and the take (Recording.h). Its own code,
// which works on the block's shared state, is in four files: Engine.cpp (preparing, the plans given and dropped, a block
// played in parts, the master's sound out with its fades, the block's times, a render), EngineTransport.cpp (a start, a
// stop and a jump as the audio thread takes them, the hold where a jump lands, where the audio clips' files play next),
// EngineStrips.cpp (a stretch played through the strips, each a task: everything that runs for every strip) and
// EnginePlayhead.cpp (where the playhead is, for any thread).
#pragma once

#include "Handover.h"
#include "LiveInput.h"
#include "Plan.h"
#include "PlanSwitch.h"
#include "PlayheadClock.h"
#include "Recording.h"
#include "RenderAhead.h"
#include "Workers.h"
#include "engine/nodes/LevelMeter.h"
#include "engine/nodes/LoudnessMeter.h"
#include "engine/transport/Metronome.h"
#include "engine/transport/TransportRequests.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace phazite::engine
{
class Engine
{
public:
    Engine();
    ~Engine();

    // Message thread, while process() doesn't run (before the audio device starts, or while it is stopped): the sample
    // rate, and the most samples process() is asked for at once (a longer block is played in parts). A plan is built for
    // the rate it plays at (Plan::tempo).
    void prepare (double sampleRate, int maximumBlockSize);
    double getSampleRate() const noexcept { return sampleRate; }
    int getMaximumBlockSize() const noexcept { return maximumBlockSize; }

    // Message thread: what it plays from its next block on; or nothing (silence). What it replaces is freed once the audio
    // thread has finished two blocks since (Handover.h); or at once while the engine is idle (below).
    void setPlan (std::unique_ptr<Plan>);

    // Any thread: whether no audio thread is in one of its blocks, nor starts one until it is told otherwise. Its audio
    // device's host says so (player/playback/internal/PlaybackHost.h): idle while no device has started, and once the device
    // has stopped, which then calls it no more; not idle from just before a device starts. While idle, a plan given lets go
    // of those it replaced at once, as dropPlans() does, rather than keep each until two blocks have played, which none will:
    // every edit's plan was kept while no device played. Off unless set: a render's engine plays on a thread of its own, and
    // a test plays the host's by hand, keeping a plan across blocks for its fades.
    void setIdle (bool shouldBeIdle) noexcept { idle.store (shouldBeIdle); }
    bool isIdle() const noexcept { return idle.load(); }

    // Message thread, while no audio thread calls the engine (it is off): lets go of its plan, and of those it replaced,
    // at once.
    void dropPlans();

    // The same, but for the plan given last, which stays: while a device that is on asks for no block, in which those replaced
    // would go (player/playback/PlaybackHost.cpp).
    void dropReplacedPlans();

    // Message thread, while the audio thread plays or not: lets go of the plans replaced that it has finished with, as the
    // next plan given would, for who wants the files of one closed before that (player/engine/Preview.cpp). Whether none is
    // left.
    bool dropPassedPlans();
    const Plan* getPlan() const noexcept { return plans.get(); }

    // The transport, as the message thread asks for it (one thread: the message thread, or a render's): the audio thread
    // takes the state last asked for as its next block with a plan starts, however much was asked meanwhile. A stop before a
    // jump, a jump before a start. A jump while the song plays fades what sounds out over fadeSeconds first, and what
    // follows in (a stop asked meanwhile waits for that fade, and is taken where the jump lands); a stop fades the audio
    // clips out (their sound would end in a step), and lets the rest ring on as notes end; the loop's end fades out the
    // audio clips it cuts; and a plan whose delay compensation changed (Plan::alignment) fades what goes out down and up
    // again across it. Nothing else fades: a song played without a jump, a stop, the loop or such a plan plays as its
    // render does. A locate tells the audio files of the plan given last to read where it lands first.
    void play (bool countIn = false);                                // from where the playhead is (after a count-in: below)
    void stop();                                                     // where the playhead is
    void locate (double beat);                                       // the playhead there, playing on from there if it plays
    bool isPlaying() const noexcept { return requests.isPlaying(); } // as last asked
    static constexpr double fadeSeconds = 0.003;

    // The playhead there, as locate() puts it, but asked after a stop that sends it back (Stop going back to where playback
    // started, the song's end): what plays stays where the song stopped (its automation, and the song's place its devices
    // and modulators are given), so that what rings on rings on as it was, until the song starts or a locate() puts the
    // playhead elsewhere. Asked while the song plays, with no stop before it, it is a locate().
    void returnTo (double beat);

    // The song started again from there, as a stop, a locate() there and a play() would start it (what rang on stops, and
    // the count-in comes first), but with what sounds fading out first, as before a jump: asked one after the other, the
    // three may be taken at once, and what sounds would end in a step. One locate asked for, as locate()'s is; one asked
    // before it is taken takes its place, and a stop meanwhile stops the song.
    void startAgain (double beat, bool countIn = false);

    // A count-in: a bar of clicks on the song's beats before the playhead, as long as a bar there, which the song waits
    // for; live notes and the inputs play meanwhile, and a take starts after it. Its clicks and the metronome's come out as
    // late as the song's sound does (its delay compensation, getOutputLatency()), so that they line up with it.

    // Where the playhead is: where the latest block the audio thread played started, moved on by the time since, as far as
    // a block and a half (any thread). Before the first block after a locate, where it was asked to be.
    double getPlayheadBeat() const noexcept;

    // Where the playhead was, or is, at a moment in milliseconds by devices::Clock (JUCE's getMillisecondCounterHiRes() unless a test holds it) (any thread):
    // in the block that was playing then, of the last few seconds' (PlayheadClock.h), each stamped as it started on a clock
    // smoothed over the blocks, so that the window's frames, each asking at its own time, see it move evenly however the
    // blocks come. Before the first block after a locate, where it was asked to be.
    double getPlayheadBeatAt (double milliseconds) const noexcept;

    // Where the playhead was as much sound before where it is now as plays in so many milliseconds (message thread): what is
    // heard now through an output that delays the engine's sound by that much. Counted back through the blocks the audio
    // thread played, each by its length, not by when it came, so that it is the same however the blocks come (played faster
    // than real time too); round the loop as it went round, and no further back than where the last locate landed. With
    // the round of the loop it was on (PlayheadStamps::Place), which moves on each time the playhead goes round.
    PlayheadStamps::Place getPlayheadPlaceBefore (double milliseconds) const noexcept;

    // How many locates the message thread has asked for, and how many the audio thread has taken (any thread): a take that
    // goes on after a jump waits for that jump's (Recording::startAfterLocate()).
    std::uint32_t getLocatesAsked() const noexcept { return requests.getLocatesAsked(); }
    const std::atomic<std::uint32_t>& getLocatesTaken() const noexcept { return requests.getLocatesTaken(); }

    // A note or controller played live into a track's instrument (the computer keyboard, a MIDI input, the piano roll's
    // guide notes), from any thread: it plays in the audio thread's next block, as far into it as it came after the last
    // block started, so that live notes keep their timing (at a block's delay). Dropped if 1024 wait already. What is
    // recordable comes out again as it was played (takePlayed()); the piano roll's guide notes aren't. While the engine has
    // no plan to play (a render has the song's plug-ins), what comes is dropped as it comes, but for what lets go (a note's
    // end, a controller), which plays as a plan comes again. Its source is a number the caller gives each thing that plays
    // live (an input), by which what each holds is followed (endLive()).
    void playLive (std::int64_t track, devices::NoteEvent event, bool recordable = true, int source = 0) noexcept
    {
        liveInput.play (track, event, recordable, source);
    }

    // Every note held live on a track lets go, each as a note's end on its own channel that a take and Capture record, and
    // the sustain pedal of each channel where it is held down live (any thread): for when live MIDI goes to another track,
    // after which the notes held on the track would get no end. The song's own notes and pedal there play on. Or only what
    // one source holds there, for when a MIDI input goes: a note another source still holds sounds on until that one lets
    // go (its end recorded now), and a pedal another holds down stays down.
    void endLive (std::int64_t track) noexcept { liveInput.endHeld (track); }
    void endLive (std::int64_t track, int source) noexcept { liveInput.endHeld (track, source); }

    // A note played live, as the engine played it: into a track, at the engine's clock as it came in (getClock()), and
    // where the song was then, or -1 while it was stopped or counting in.
    using PlayedEvent = LiveInput::PlayedEvent;

    // Message thread (one reader): the recordable notes played live since it last asked, as many as fit, oldest first;
    // how many. Once 4,096 wait, those played after them are lost.
    int takePlayed (std::span<PlayedEvent> into) noexcept { return liveInput.takePlayed (into); }

    // How many samples the engine has played since it was made, playing or not: its clock, as of its last block (any
    // thread).
    std::int64_t getClock() const noexcept { return publishedClock.load (std::memory_order_acquire); }

    // Message thread: what it records from its next block on (Recording.h), or nothing. What it replaces is freed once
    // the audio thread can't be using it.
    void setRecording (std::unique_ptr<Recording>);
    Recording* getRecording() const noexcept { return recordings.get(); }

    // How much of each block's time the engine takes, from 0 to 1, eased (any thread).
    double getLoad() const noexcept { return load.load (std::memory_order_relaxed); }

    // How the blocks came since this was last asked (any thread; the app asks a few times a second, for its log): those
    // that started more than two blocks' length after the one before (later than a shared mode's buffer hides: the
    // owner's crackles, 2026-11-02, tests/AudioGlitchTests.cpp), the longest time from one block's start to the next's
    // and the longest block the engine took, in seconds, and the last block's length.
    struct BlockTimes
    {
        int late = 0;
        double longestGap = 0.0, longestBlock = 0.0, blockLength = 0.0;
    };

    BlockTimes takeBlockTimes() noexcept;

    // How many blocks the audio thread has played: what it let go of before the count it read is no longer played
    // (audio/AudioFile.h frees what it lets go of after it).
    const std::atomic<std::uint64_t>& getBlocksPlayed() const noexcept { return blocksPlayed; }

    // Message thread, while the engine is stopped or not yet given to the audio device: so many threads play each block,
    // the audio thread one of them (Workers.h): an audio device's, at its priority, or a render's, which plays as fast as
    // it can and so at the normal priority.
    void setNumThreads (int count, Workers::Use use = Workers::Use::live) { workers.setNumThreads (count, use); }
    int getNumThreads() const noexcept { return workers.getNumThreads(); }

    // How loud what goes out is (any thread reads it, and resets its integrated loudness and held peak).
    LoudnessMeter& getLoudnessMeter() noexcept { return loudness; }

    // The audio thread: plays a block into the outputs (the song's sound on the first two, or on one alone as the average of
    // its two sides; the clicks on every one), with what comes into the audio device's inputs (by their channels, nullptr
    // for one that is closed; the first 64), which the strips that hear them play and a take records. Real-time safe.
    void process (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int numSamples) noexcept;
    void process (float* const* outputs, int numOutputs, int numSamples) noexcept { process (nullptr, 0, outputs, numOutputs, numSamples); }
    static constexpr int maximumInputs = 64;

    // How loud what comes into one of the inputs is (by its channel, from 0), as it comes in, before any track's devices and
    // fader (any thread reads it): silence while it is closed, and its highest peak since the song started playing, as the
    // channels' are, or since the device started. Nothing past the first 64.
    LevelMeter* getInputMeter (int channel) noexcept
    {
        return channel >= 0 && channel < maximumInputs ? &inputMeters[(size_t) channel] : nullptr;
    }

    // A render (on the thread that calls it, not in real time): plays numSamples, from where the playhead is, playing,
    // into a stereo buffer that it makes, in blocks of the prepared size. The plan must have been given.
    juce::AudioBuffer<float> render (int numSamples);

    // A render in parts, as long as it takes (an export's, with its tails): begun from where the playhead is, playing,
    // ahead by as much as its sound comes out late; then so many samples at a time into two channels, each part going on
    // where the one before ended, in blocks of the prepared size; and ended. render() is one part.
    void beginRender();
    void renderPart (float* const* channels, int numSamples);
    void endRender();

    // Whether the blocks process() plays wait for what they play, as a render's do (a plug-in's block in its helper, with no
    // deadline; devices awake; audio clips read as they play), rather than keep to real time: for a test that plays blocks
    // faster than real time and must hear the same every time, however busy the machine is (tests/EnginePlayback.h). Never
    // on an audio device. Only while no block plays.
    void setPlayingAsRender (bool shouldWait) noexcept { playingAsRender = shouldWait; }

    // How late the master's sound comes out, in samples, for a plan: its devices' and its tracks' latency (delay
    // compensation), which a render plays ahead of so that its sound starts on time.
    static int getOutputLatency (const Plan&) noexcept;

    // Render-ahead (docs/design/engine.md): the devices of the tracks that may play ahead (Plan::Strip::mayPlayAhead) are
    // played ahead of the audio device by the workers, between its blocks, in ahead blocks, keeping each such track's sound
    // after its devices the lead ahead of the playhead, and up to an ahead block more (AheadSound.h); the audio device's
    // block reads it where the playhead is and plays the rest as it would. Ahead, the song plays on as the audio thread
    // predicts it (Prediction, RenderAhead.h): where what it plays leaves that (a start, a jump, the loop moved before the
    // playhead, a tempo map or a loop that changes what is made), what was made from there is dropped and the track plays
    // its devices again from silence there, crossfaded from what was made; so too a track whose own paths a new plan fades
    // out or lines up anew (a container's chains), or that the new plan gives what it takes in. A stop or a new plan plays
    // out what was made, a track that doesn't play ahead in it too. Message thread; off unless set (a render's engine never
    // plays ahead): off, no track has a ring (StripState::prepareAhead()) or pays for one, and what was made plays out.
    void setRenderAhead (bool shouldPlayAhead);
    bool isRenderingAhead() const noexcept { return renderAhead.load(); }

    // With render-ahead on, a track that may play ahead plays live by itself (its devices in the audio device's blocks, as
    // if it couldn't) while live MIDI and the computer keyboard go to it (any thread: the track they go to, 0 for none),
    // while it holds notes played live into it and for a while after one was, and for a while after a value of it was set
    // by hand (StripState::countMoveByHand()), so that what is played and turned is heard at once: it goes live by playing
    // out what was made, so that only the first of it comes late, by what was made at most (the lead, two ahead blocks and
    // the audio device's block: AheadSound::getRoom()), and back to playing ahead after, with no seam
    // (playsLiveByItself()).
    void setLiveTrack (std::int64_t track) noexcept { liveTrack.store (track, std::memory_order_relaxed); }
    static constexpr double liveSecondsAfterHand = 2.0;

    // For tests, on the thread that calls process() and between its blocks, with render-ahead on: a track's devices played
    // ahead as a worker plays them, by so many samples at most (as far as its ring has room, and as the prediction lets
    // them); how many were.
    int playAheadForTest (std::int64_t track, int numSamples) noexcept;

private:
    double sampleRate = 44100.0;
    int maximumBlockSize = 512;
    Handover<Plan> plans;

    // What the message thread asks of the transport, as the state last asked (TransportRequests.h); and a jump asked,
    // whose audio files are read where it lands first: locate(), returnTo() and startAgain().
    TransportRequests requests;
    void askJump (double beat, TransportRequests::Jump kind);

    // The audio thread's transport: where the playhead is, in samples from the song's start, and in beats (to stay on its
    // beat when a plan with another tempo comes); and the plan it last played.
    // Whether every track's notes stop (playback stopped or jumped) and those sounding where it plays from start, at the
    // next stretch played. A count-in, while it lasts (Metronome.h). Stopped and sent back by a returnTo(), what plays
    // holds the place where the song stopped, in beats (to stay on its beat when a plan with another tempo comes), until
    // the song starts or a jump without it is taken (takeJump()).
    struct Transport
    {
        bool playing = false;
        std::int64_t sample = 0;
        double beat = 0.0;
        const Plan* plan = nullptr;
        bool notesOff = false, chase = true;
        bool flush = false;  // playback starts or jumps: what rings on from before stops (flushStrip())
        bool starts = false; // it starts: the channels' highest peaks are of what plays from here (LevelMeter.h)
        CountIn countIn;
        bool holdsPlace = false;
        double heldBeat = 0.0;
    } transport;

    // Where the song is for what plays, in samples: where the playhead is, or while the transport holds a place, there.
    std::int64_t getPlaceSample (const Plan& plan) const noexcept
    {
        return ! transport.playing && transport.holdsPlace ? std::llround (plan.tempo.toSamples (transport.heldBeat)) : transport.sample;
    }

    bool rendering = false, playingAsRender = false; // a render's blocks, and a test's that wait as they do
    juce::AudioBuffer<float> renderBlock;            // the render's last block, of which the next part takes what is left
    int renderSkip = 0, renderTaken = 0, renderFilled = 0;

    // What comes into the audio device's inputs for the part of the block played, by their channels; and the meters of it.
    std::array<const float*, maximumInputs> partInputs {};
    int numPartInputs = 0;
    std::array<LevelMeter, maximumInputs> inputMeters;
    void forgetHighestInputs() noexcept;

    // The take recorded, which ends as playback stops or jumps (brokeTake: since the last part).
    Handover<Recording> recordings;
    bool brokeTake = false;

    // The fades (fadeSeconds) at the engine's rate. A jump asked for while the song plays, and not taken yet: what sounds
    // fades out over the samples left, and then it is taken; and what follows a jump fades in over the samples left. The
    // audio clips' fade out after a stop: from where they play next up to the sample they are silent from.
    int fadeLength = 0;

    struct Jump
    {
        bool pending = false;
        TransportRequests::Locate to {};
        int left = 0;
        bool thenStop = false; // a stop asked meanwhile, taken where the jump lands
        bool countsIn = false; // a startAgain()'s, from a count-in
    } jump;

    int fadingIn = 0;

    // Where a jump lands while the song plays, among audio clips of files at another rate whose resampling isn't ready for
    // there (it takes 832 samples of a 44.1 kHz file before a resampler gives anything out at 48 kHz: AudioRegion.h), the
    // playhead is held, silent, for whole blocks, while they make it ready a share of each block, and then plays from there
    // as it would have at once, later by those blocks: 20 ms at most, and never waiting for the disk (one whose file isn't
    // read there plays as silence and fades in once it is). Known bug 85's review: forty clips made ready all at once in a
    // jump's fade took 46 % of a block more on four threads. Never held: the loop's wrap (made ready ahead), a jump during a
    // count-in or to one (which makes them ready itself), while stopped, in a render, or a jump in a run: one asked for while
    // it is held, taken at once, or within a tenth of a second of the jump before (the playhead dragged while the song plays),
    // which plays from there at once, from what is ready, each not ready started from nothing; so a run of jumps is silent
    // for 20 ms at most, at its first. Live notes that come while it is held wait, and play as it lands, after those the
    // part it started in took from where it started (LiveInput::keepForLanding()).
    struct Landing
    {
        bool held = false;
        int heldFor = 0;                                                      // samples held so far
        std::int64_t lastJump = std::numeric_limits<std::int64_t>::min() / 2; // by the engine's clock, while it played
    } landing;

    static constexpr double runSeconds = 0.1; // jumps closer together than this are a run, held at its first at most
    int blockLength = 512;                    // the device's, as its last block came: what a hold is held in whole numbers of
    bool needsPreparingAt (const Plan&, std::int64_t songSample) const noexcept; // any of the plan's audio clips there
    void prepareLanding (const Plan&, int numSamples) noexcept;
    void endHold() noexcept { landing.held = false, landing.heldFor = 0; }

public:
    // For tests: whether a jump that lands among audio clips at another rate is held while they are made ready (Landing),
    // as it is; or played from there at once, each started from nothing. Only while no block plays.
    void setHoldsLandings (bool holds) noexcept { holdsLandings = holds; }

    // For tests, on the thread that calls process() and between its blocks: the beat the transport is at, and while what plays
    // holds the place where the song stopped (returnTo()), that place's beat.
    struct HeldPlace
    {
        double playhead = 0.0;
        std::optional<double> held;
    };

    HeldPlace getHeldPlace() const noexcept
    {
        return { transport.beat, transport.holdsPlace ? std::optional<double> (transport.heldBeat) : std::nullopt };
    }

    // How long a jump's landing is held at most while audio clips at another rate there are made ready (Landing).
    static constexpr double maximumHoldSeconds = 0.02;

private:
    bool holdsLandings = true;

    // From the plan played to one given while the song plays, where the two don't line up sample for sample: the dip across
    // a plan whose delay compensation changed, the fades of paths that leave, and the hold across a leave (PlanSwitch.h).
    PlanSwitch planSwitch;

    // How many times the plans were dropped (dropPlans(), the message thread's), and how many the audio thread has seen: a
    // plan it played before is never looked at again after a drop.
    std::atomic<std::uint32_t> drops { 0 };
    std::uint32_t dropsSeen = 0;
    std::atomic<bool> idle { false }; // setIdle(): sequentially consistent, as the handover's pointer it is read after

    struct StopFade
    {
        std::int64_t sample = 0, end = 0;
    } stopFade;

    const Plan* choosePlan (const Plan* given) noexcept; // the plan a part plays: the given one, or one kept while it fades out
    void takeTransport (const Plan&) noexcept;           // the state asked for, as each part with a plan starts
    void stopTransport (bool fadedOut) noexcept;         // a stop (one asked while a jump fades out waits for it to end)
    void startTransport (const Plan&, bool countIn) noexcept;
    void takeJump (const Plan&, TransportRequests::Locate, bool countsIn, std::int64_t at) noexcept; // at the engine's clock
    void fadeMaster (float* const* sides, int offset, int numSamples) noexcept;                      // around a jump and a plan realigned
    bool isFading() const noexcept;
    void expectAudio (const Plan&) noexcept;       // tells the audio clips' files where they play next (AudioRegion::expect())
    std::array<std::int64_t, 3> expectedPlaces {}; // those places, as the part played started (a jump's landing first)
    size_t numExpectedPlaces = 0;
    void playSpan (const Plan&, float* const* outputs, int numOutputs, int offset, int numSamples) noexcept;
    void playStrips (const Plan&, int offset, int numSamples) noexcept;

    // A stretch of a block that the strips play, which each strip's task reads; the strips' work on the audio thread and
    // the workers, each pass numbered, so that a strip knows when what it takes in is done. Played side by side, the
    // instruments handed their blocks early are handed them first, each a task (startStrip()), before the strips' tasks.
    struct Span
    {
        Engine* engine = nullptr;
        const Plan* plan = nullptr;
        int offset = 0, numSamples = 0;
        double beat = 0.0, tempo = 120.0, beatsPerSample = 0.0;
        double bars = 0.0, barsPerSample = 0.0, barStart = 0.0;
        std::int64_t clock = 0; // the engine's clock at its first sample
        std::int64_t songSample = 0, gridSample = 0;
        TempoMap::TimeSignature timeSignature {};
        std::uint64_t pass = 0;
        bool startsEarly = false, flush = false, starts = false;

        // Where the audio clips play from (while the song plays, where it is; after a stop, as they fade out), and the cut
        // the transport makes in them (the loop's end, the stop); whether they play.
        std::int64_t audioSample = 0;
        AudioRegion::Cut cut {};
        bool playsAudio = false;

        // While paths leave (PlanSwitch.h): which, and how each path's gains for the stretch fade out if it leaves.
        PlanSwitch::Leaving leaving {};

        // What else a strip reads as it plays the stretch, of the transport and of the engine: everything, so that a strip's
        // own sound (playOwnSound()) plays from its span alone, whenever and on whichever thread it is played. Whether the
        // song plays, and where the playhead is in samples (what a device's latency and the audio clips' readiness count
        // from); whether every track's notes stop, those sounding start (and the controllers are chased), and the stretch
        // ends at the loop's end; whether it plays as a render does; the audio clips made ready as the song plays on (not
        // while a jump fades out), and where else they play from next; the control points; what is played live into the
        // tracks in it; the audio device's inputs; the engine's rate.
        bool playing = false;
        std::int64_t playhead = 0;
        bool notesOff = false, chase = false, endsAtLoop = false;
        bool isRendering = false, preparesPlaying = false;
        std::span<const std::int64_t> expectedPlaces {};
        std::span<const ModulatorNode::Point> points {};
        std::span<const LiveInput::Event> live {};
        const float* const* inputs = nullptr;
        int numInputs = 0;
        double sampleRate = 44100.0;

        std::pair<float, float> getPathGains (Delay* delay, std::pair<float, float> gains) const noexcept
        {
            return leaving.getGains (delay, numSamples, gains);
        }
    };

    Workers workers;
    std::uint64_t passes = 0;
    static void findEarlyStarts (Plan&);
    void startStrip (const Span&, size_t index) noexcept;
    void playStrip (const Span&, size_t index) noexcept;
    void takeEvents (const Span&, const Plan::Strip&) noexcept; // its instrument's notes and live notes, then its modulators
    static void flushStrip (const Plan::Strip&) noexcept;       // its devices reset, and the delays that line it up
    static void resetContainers (const Plan::Strip&) noexcept;  // nothing its containers kept, nor their chains
    static DeviceRunner::Block getDeviceBlock (const Span&, const Plan::Strip&, size_t device) noexcept; // without its notes

    // A strip's own sound in a stretch, into a buffer from the span's offset: its events and modulators (unless they were
    // taken as its instrument was handed its block early), its audio clips, its devices and containers, what it adds up and
    // hears where it comes in, and its audio clips made ready for where they play next. Everything it reads is its span's.
    void playOwnSound (const Span&, const Plan::Strip&, juce::AudioBuffer<float>&, bool takesEvents) noexcept;
    void addInputs (const Span&, const Plan::Strip&, juce::AudioBuffer<float>&) noexcept; // where they come in among its devices

    // A strip's device played in a buffer (its strip's or its chain's), given its notes (an instrument's); and a container's
    // chains, side by side, each on its part of what the strip's buffer holds, added up into it. Whether a strip's first
    // device is an instrument container.
    void playDevice (const Span&, const Plan::Strip&, size_t device, juce::AudioBuffer<float>&,
                     std::span<devices::NoteEvent> notes) noexcept;
    void playContainer (const Span&, const Plan::Strip&, const Plan::Container&, float* const* channels) noexcept;
    static bool hasInstrumentContainer (const Plan::Strip&) noexcept;
    static void addInput (const Span&, const Plan::Strip&, float* const* channels) noexcept;
    void addSum (const Span&, const Plan::Strip&, const Plan::Input&, float* const* channels) noexcept; // one it adds up
    static void addNotes (const Span&, const Plan::Strip&) noexcept;

    // The control points of a stretch of a block that modulators play on (ModulatorNode.h), the samples counted since the
    // engine started (its clock) numbering them while the song is stopped; each strip's modulators on them, and what they
    // move its fader by on each.
    std::vector<ModulatorNode::Point> controlPoints;
    std::int64_t clock = 0;
    int partStart = 0;   // where the part of the block played starts in it (a block longer than a plan takes plays in parts)
    Delay noDelay { 0 }; // joins what needs no delay, at a gain
    LoudnessMeter loudness;

    // From the one at or before a stretch's first sample on its grid (the song's while it plays, time's while it is stopped)
    // to the one at or after its end, into the room given: how many. Stopped, each is where the song is (placeSample).
    static int findControlPoints (const Plan&, std::int64_t gridSample, int numSamples, bool playing, std::int64_t placeSample,
                                  double sampleRate, std::span<ModulatorNode::Point> room) noexcept;
    static void playModulators (const Span&, const Plan::Strip&) noexcept;
    // A fader's, a send's or a chain's, in a span: an automated macro read where what it turns reads its own automation, so
    // many samples late (ModulatorNode::Reading), as a device's is (getDeviceBlock()); or (late false) its values as played.
    static std::span<const float> getFaderModulation (const Span&, const Plan::Strip&, const std::vector<Plan::Route>&,
                                                      std::vector<float>& offsets, bool late, int latency = 0) noexcept;
    bool endsAtLoop = false; // the stretch played ends at the loop's end

    // What is played live into tracks' instruments (LiveInput.h): from any thread, taken into each part at its sample.
    LiveInput liveInput;

    std::atomic<std::int64_t> publishedClock { 0 };

    std::atomic<double> load { 0.0 };
    std::int64_t lastBlockStart = 0; // the audio thread's, in high-resolution ticks; 0 before a first block
    std::atomic<std::int64_t> longestGapTicks { 0 }, longestBlockTicks { 0 };
    std::atomic<int> lateBlocks { 0 }, lastBlockLength { 0 };
    std::atomic<std::uint64_t> blocksPlayed { 0 };

    // The metronome's clicks, as late as the song's sound comes out (Metronome.h).
    Metronome metronome;

    // A mono output's two sides, added up there.
    juce::AudioBuffer<float> monoSides;

    // Where the playhead was as each of the last blocks started, for any thread (PlayheadClock.h): stamped by the audio thread
    // with when the block started, on its blocks' smoothed clock, and how long it lasts (milliseconds).
    BlockClock blockClock;
    PlayheadStamps playheadStamps;
    void publishPlayhead (double beat, double beatsPerSecond, double startMilliseconds, double lengthMilliseconds, std::uint32_t round,
                          bool wentRound) noexcept;
    std::uint32_t loopRounds = 0; // the audio thread's: the times the playhead went round the loop, where it did

    // Render-ahead (setRenderAhead()). The switch; the song's future as the audio thread predicts it, published at the end
    // of each part it plays with a plan while the switch is on, and whether the workers may read it (not while the message
    // thread lets go of what it names: stopAheadWork()); who reads it (a plan, or an audio file's chunk, is let go of only
    // once none can read it: AheadReaders); the engine's clock after the audio device's last block, which nothing made
    // ahead may be read before. The audio thread's: the number of its prediction, raised where what it plays leaves it
    // (partFromPrediction()), and the first since the engine was last prepared (what was made before is never heard); the
    // plan it offers the workers (none while the switch is off), and while it waits to offer another (until those that may
    // have read the one before have left, two rounds of the readers on from the round it stopped offering it in, the
    // workers are offered none: the plan before is kept for them meanwhile, Handover::keepForReaders()).
    std::atomic<bool> renderAhead { false };
    Published<Prediction> prediction;
    std::atomic<bool> aheadAllowed { false };
    AheadReaders aheadReaders;
    std::atomic<std::int64_t> aheadPlayhead { 0 };
    std::uint32_t aheadNumber = 1, numberSincePrepared = 1;
    const Plan* predictedPlan = nullptr;
    bool offerWaits = false;
    std::uint32_t offerWaitsFrom = 0;
    bool switchKept = false;                   // whether the plan switch kept the plan played in the last part (PlanSwitch::isKeeping())
    std::atomic<std::int64_t> liveTrack { 0 }; // setLiveTrack()
    static_assert (std::atomic<std::int64_t>::is_always_lock_free);

    // Plan::Strip::mayPlayAhead and playsAlone, and the rings of those that may play ahead if the switch is on.
    static void findWhatPlaysAhead (Plan&, int maximumBlockSize, bool prepareRings);
    void stopAheadWork() noexcept;                        // message thread: until no worker reads what was handed them
    void partFromPrediction() noexcept { ++aheadNumber; } // sound made ahead from here on is not heard
    void publishPrediction (const Plan*, std::int64_t at) noexcept;
    // The tempo map, or the loop over what is made: called with the plan played before only while a block still keeps it
    // (before Handover::Block::keep() names the next), as the handover may free it after.
    bool changesWhatIsMade (const Plan& played, const Plan& next) const noexcept;
    static bool playAheadWork (void* engine) noexcept; // a worker between jobs (Workers::IdleTask)
    bool playAhead() noexcept;                         // one ahead block of the track with the shortest lead
    // Its claim's holder: how many it made; a worker's, between jobs, stopped for one given (Workers::getGeneration()).
    int playAheadOf (const Prediction&, const Plan::Strip&, int most, bool givesWayToJobs = false) noexcept;
    Span makeAheadSpan (const Prediction&, const Plan::Strip&, std::int64_t at, int most) noexcept;

    // As a plan switch starts to keep the plan played (PlanSwitch.h): the tracks that play ahead whose own paths it fades
    // out or lines up anew (a container's chain gone, a chain's delay of another length, a device's latency changed),
    // started again where the audio device's next block of each plays (AheadSound::startAgain()); the others play on.
    static void startAgainWhereRealigned (const Plan& played, const Plan* given) noexcept;

    // The audio device's block of a track whose sound may be made ahead (its state has a ring): what is made read, and
    // what isn't played as playOwnSound() plays it, from where its devices are; started again where what was made is
    // dropped; after a stop, its notes ended and its audio clips faded out where its sound made ahead ends.
    void playOwnSoundOrAhead (const Span&, const Plan::Strip&, bool handedEarly) noexcept;
    void playOwnSoundLive (const Span&, const Plan::Strip&, bool takesEvents) noexcept; // from where its devices are
    static bool needsSpanOfItsOwn (const Span&, const Plan::Strip&) noexcept;
    static Span skipInSpan (const Span&, const Plan::Strip&, int samples) noexcept; // the rest of it, after so many samples
    static void flushOwnSound (const Plan::Strip&) noexcept;                        // its devices and containers, and the delays among them

    // Whether the whole stretch of a track that plays ahead was made under the prediction played, for nothing played live
    // into it: then read without its claim, as no worker writes where the audio device reads, nor anyone else what tells it.
    bool readsMadeAlone (const Span&, const Plan::Strip&) const noexcept;

    // The block's: whether a track that may play ahead plays live by itself now (setLiveTrack()), its stamp moved on by what
    // was set by hand (its count, StripState::getMovesByHand(), against the one it saw last) or played live into it since it
    // last looked; and what it says to the workers, playsHere, then the count it saw. A worker's, before it plays a track
    // ahead: whether a value of it was set by hand since the block last looked, the block plays it here
    // (StripState::playsHere), or it is the track live MIDI goes to.
    bool playsLiveByItself (const Span&, const Plan::Strip&, std::uint32_t moves) noexcept;
    static void tellWorkers (StripState&, bool playsHere, std::uint32_t moves) noexcept;
    bool playsHereForWorkers (const Plan::Strip&) const noexcept;

    // A track that doesn't play ahead in this plan, whose sound was made: whether a modulator its fader, its pan or its
    // sends read was played ahead into the stretch and didn't keep its values there (ModulatorNode::holds(): the track then
    // starts again; one that kept them is read as it played them); and those that weren't played for the stretch, as they
    // would be with its devices (but given no notes), held for its devices.
    static bool hearsModulatorPlayedAhead (const Span&, const Plan::Strip&) noexcept;
    static void playHeardModulators (const Span&, const Plan::Strip&) noexcept;

    Engine (const Engine&) = delete;
    Engine& operator= (const Engine&) = delete;
};
} // namespace phazite::engine
