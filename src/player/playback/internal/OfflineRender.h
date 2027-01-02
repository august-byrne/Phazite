// SPDX-License-Identifier: AGPL-3.0-or-later
// The song, or a part of it, played offline by Phazite's engine on a thread of its own: an export's
// (player/project/Export.h), a freeze's, a bounce's or a consolidation's (player/mixer/Freezing.h), or a mix check's, which
// hears the song and its tracks and writes no file (Job::hear; player/mixer/MixCheckModel.h). Each job plays from the
// song's start (or a time in it) to an end, and on until its tails are over (under -70 dB for as long as the longest tail
// its devices report, a block at least: a delay is silent between its echoes; so many seconds at most, the silence at the
// end left out), into a WAV file of 32-bit floats, measured as it goes (EBU R128). What each plays is compiled on the
// message thread as its turn comes (the first as this begins), from the song as it is then (the windows renders run under
// are modal, so the song doesn't change meanwhile), once the clips' renders it plays are made (stretched, pitched or reversed
// clips', which the engine plays as silence until they are: ClipRenders.h): those not there yet are found on the message
// thread as its turn comes, made on this thread, under its cancel and with a share of its progress, and told on the
// message thread, where the job is compiled then. With the project's plug-ins, which it has alone while it lives
// (PlaybackSession::lendToRender(): none, and nothing rendered, saying that playback is busy, while a block of the song
// stalls past a render's wait); deleting it, on the
// message thread, cancels what is left, waits for its thread and gives them back. Its first job's turn comes only once
// every plug-in that the render before gave back is as the song has it again (PluginInstances::findComingBack()), which
// takes a moment. A plug-in that had crashed before a job starts, or whose helper goes as it plays (a crash, or ended
// for a hang: SandboxedProcessor.h), fails the job, which says so, naming it: nothing is written without it (one
// switched off isn't heard, and fails nothing; and a frozen track whose plug-in goes as a part plays it again plays its
// file, for which the job begins anew, once for each such plug-in). One that keeps a block is waited for as long as it
// takes (it may only be slow: known bug 42), and named, once that is as long as a hang takes live, for the render's
// window (findWait()), whose Cancel the user then has. Its plug-ins are told that they play offline while it renders
// them (each block of a render says so, and the helper sets them so: host/core/Instance.h), and live again as it gives
// them back, finished or cancelled (HostedPlugin::letGoOfRender()). Cancelling doesn't wait for a plug-in either.
// Between two parts of a job, the sound files its plan plays let go of what they read before the part just played and
// not in it, so that a render holds what it plays now, not all it has played: those longer than a short file whose
// format reads a place again the same, to the last bit (WAV, AIFF, FLAC, Ogg Vorbis); others are kept whole
// (engine/audio/AudioFile.h: letGoOfUnread()).
//
// Or a part of the song alone (Job::part): as the song has it there, which plays from the song's start, its samples written
// from the part's first on, so that what rings on into it is heard; or as a loop, which goes round until what rings on past
// its end is in its start, and is written once.
#pragma once

#include "SongPlayer.h"
#include "engine/nodes/LoudnessMeter.h"
#include "song/arrangement/internal/ClipRenders.h"
#include "song/base/Progress.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class PlaybackSession;
class SandboxedProcessor;

class OfflineRender final : private juce::Thread
{
public:
    // A part of the song, in beats.
    struct Part
    {
        double start = 0.0, end = 0.0;

        // Written as the song has it, the samples the song has there and then its tails: nothing that comes after it in the
        // song is heard (engine/core/PlanEnd.h), but for a part that goes to the song's end, whose tails are the song's own.
        bool endsSong = false;

        // Or as a loop: exactly as long as it is, without tails, as it sounds once it has gone round, for a job's tailSeconds
        // at least and once at the least.
        bool loops = false;
    };

    struct Job
    {
        juce::File file {};                        // where its floats go; none where only hear takes them
        double endSeconds = 0.0;                   // the song's time it plays to, before its tails
        double tailSeconds = 0.0;                  // and on, for as long as its tails sound, at most
        std::optional<SongPlayer::RenderOf> of {}; // the song through the master, or what one of its channels plays
        double startSeconds = 0.0;                 // the song's time it plays from
        std::optional<Part> part {};               // in the place of the song from startSeconds to endSeconds
        std::function<void (const juce::AudioBuffer<float>&, int numSamples)> hear {}; // on the render thread: each part as it plays

        // And what hears channels of the song by themselves as the job plays, by their IDs (a track's, a bus's): its two sides as
        // they leave its fader, from the job's start on and in order, at their place in the song (what a device's latency makes
        // late comes in time). Each on the thread that plays its channel, several channels at once.
        using Hear = std::function<void (const float* const* channels, int numSamples)>;
        std::map<std::int64_t, Hear> hearChannels {};

        // The same of what comes into channels, added up as their effects are given it, by their IDs, 0 for the master: with
        // what leaves them, it tells what they do to what goes through them.
        std::map<std::int64_t, Hear> hearInputs {};
    };

    // On the render thread: what comes of a job's file once it is written, with what was measured of it (an export writes
    // its own format from it), or why nothing does; and, once every job has (or one has failed), the result. Never once
    // cancelled.
    using Rendered = std::function<juce::Result (OfflineRender&, int job, const engine::LoudnessMeter::Readings&)>;
    using Finished = std::function<void (const juce::Result&)>;

    // How it renders: the session of the project it renders (findSession(), or none), which lends it the plug-ins; what
    // makes a player of the song (a SongPlayer of the project's song), one for each job; the song whose clips' renders each
    // job has made first, where they aren't there yet (the song the players play; none for none); and on so many threads,
    // at a rate, in blocks of so many samples, the engine's share of each job's progress (the rest is Rendered's); in the
    // background, its thread at a low priority, beside the song that plays (an old version's bounce: song/versions/).
    struct Setup
    {
        PlaybackSession* session = nullptr;
        std::function<std::unique_ptr<SongPlayer>()> makePlayer;
        const Song* clipsOf = nullptr;
        int numThreads = 1;
        double sampleRate = 48000.0;
        int blockSize = 512;
        double playedShare = 1.0;
        bool background = false;
        juce::StringArray notices {}; // what it says it plays silent where no session is (a render's own loads': getNotices())
    };

    OfflineRender (Setup, const std::vector<Job>&, Rendered, Finished);
    ~OfflineRender() override;

    float getProgress() const noexcept { return progress.load (std::memory_order_relaxed); }

    // What it plays silent that the user should hear of, as it began (message thread): each sampler's instrument that
    // couldn't be read, in the words the gate uses ("Grand couldn't be read: the file isn't there."). It renders on, as it
    // does with a sound file that isn't there.
    const juce::StringArray& getNotices() const noexcept { return notices; }

    // For what Rendered does with a job, on the render thread: whether it is cancelled, and how far it is through its own
    // part of the job, from 0 to 1.
    bool isCancelled() const noexcept { return threadShouldExit(); }
    void setProgress (int job, double ofJob) noexcept;

    // The plug-in it has waited for the longest, for a block or a channel for its rate, or to begin once it has come back from
    // the render before, if that is longer than a hang takes live (its helper's audio hang limit), and for how long (message
    // thread): what its window says it waits for.
    using Wait = RenderWait;
    std::optional<Wait> findWait() const;

private:
    // A job, compiled as its turn comes, on the message thread (known bug 125: an export of stems compiled a player and a
    // plan for each stem before the first started, and held them all): the first as this is made, or once every plug-in is
    // back from the render before (takeTurn()), each other as the one before it has played, which this thread waits for; and
    // let go of as the next is compiled.
    struct Compiled
    {
        Job job;
        std::vector<ClipRenderToMake> toMake {}; // the clips' renders it needs made first, found as its turn came
        juce::Array<juce::File> made {};         // those of them this thread made, to be told on the message thread
        std::unique_ptr<SongPlayer> player {};   // what its plan points at, kept to be let go of on the message thread
        std::unique_ptr<engine::Plan> plan {};
        // What its plan's strips tell (Job::hearChannels, hearInputs).
        std::vector<std::unique_ptr<engine::StripListener>> listeners {};
        std::vector<SandboxedProcessor*> plugins {};     // the plug-ins its plan plays, which its player keeps
        std::vector<const SandboxedProcessor*> heard {}; // those of them switched on as it was compiled
        double pluginTailSeconds = 0.0;                  // the longest tail its plug-ins report, asked as it was compiled
    };

    const Setup setup;
    const Rendered rendered;
    const Finished finished;
    std::vector<Compiled> jobs; // made whole as this is, each compiled in its turn
    std::atomic<float> progress { 0.0f };
    double playedFrom = 0.0;   // this thread's: the share of the job under way its clips' renders took, which its playing follows
    bool hasBegun = false;     // the first turn taken (by the message thread, for which this one waits)
    const std::int64_t madeAt; // on the plug-ins' clock (sandbox::getNanoseconds())
    juce::String whyNot;       // a plug-in of the session's still loading as it began, or playback busy, which fails it at its start
    juce::StringArray notices; // getNotices()

    // What plays the plug-ins the jobs played, kept until this goes, which holds them for the renders until then; what a
    // turn asked of the message thread finds (nothing once this has gone); and what wakes this thread once it is taken.
    std::vector<std::shared_ptr<engine::DeviceNode>> playedPlugins; // one for each plug-in's instance
    const std::shared_ptr<OfflineRender*> alive;
    juce::WaitableEvent turnTaken;

    // A job's turn, on the message thread: the clips' renders it needs found, and it compiled if it needs none; or, once this
    // thread has made them, they told and it compiled. Nothing yet while plug-ins are still to come back from the render before
    // (hasBegun).
    void takeTurn (size_t index, bool rendersMade);
    void compile (size_t index);                        // message thread
    bool waitForTurn (size_t index, bool rendersMade);  // this thread: whether the render goes on
    void makeRendersOf (size_t index);                  // this thread
    void showProgress (int job, double share) noexcept; // this thread: so much of a job's whole share done
    void run() override;
    juce::Result play (Compiled&, int index);

    // What a job plays, from a beat of the song on, in samples: first so many that aren't written, as what they play rings on
    // into those after them; those written; and the longest tail after them.
    struct Stretch
    {
        double firstBeat = 0.0;
        std::int64_t lead = 0, length = 0, tail = 0;
    };

    Stretch findStretch (const Job&, const engine::TempoMap&) const;

    JUCE_DECLARE_NON_COPYABLE (OfflineRender)
};
} // namespace phazite
