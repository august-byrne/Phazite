// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/OfflineRender.h"
#include "devices/core/Processor.h"
#include "engine/audio/AudioFile.h"
#include "engine/core/Engine.h"
#include "engine/core/PlanEnd.h"
#include "internal/PlaybackSession.h"
#include "player/plugins/internal/SandboxedProcessor.h"
#include "song/base/Numbers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <set>
#include <utility>
#include <vector>

#include <PhaziteText/player-playback.h>
#include <PhaziteText/song-project.h>

namespace phazite
{
namespace words = ::phazite::text::player::playback;

namespace
{
    constexpr float silence = 0.000316f;      // -70 dB, under which a tail's block is silent
    constexpr int turnAskedMilliseconds = 10; // how often the first turn is asked for while plug-ins are still to come back
    constexpr int partSamples = 8192;         // rendered and written at a time
    constexpr double makingShare = 0.5;       // of a job's progress, its clips' renders, where it has any to make

    // The longest tail a plan's devices report, in seconds: its plug-ins' (the devices that take their blocks whole), which
    // say theirs as they open, asked on the message thread, where a plug-in is made anew; or Phazite's own devices', which
    // say theirs as they play, with their values as they are then, asked on the thread that plays them.
    double getLongestTail (const engine::Plan& plan, bool ofPlugins)
    {
        auto longest = 0.0;

        for (const auto& strip : plan.strips)
            for (const auto& device : strip.devices)
                if (const auto& runner = device.node->getRunner(); runner.getDeviceInfo().traits.takesWholeBlocks == ofPlugins)
                    longest = std::max (longest, runner.getTailSeconds());

        return longest;
    }

    std::unique_ptr<juce::AudioFormatWriter> makeFloatWriter (const juce::File& file, double sampleRate)
    {
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

        if (! static_cast<juce::FileOutputStream&> (*stream).openedOk())
            return nullptr;

        return juce::WavAudioFormat().createWriterFor (stream,
                                                       juce::AudioFormatWriterOptions {}
                                                           .withSampleRate (sampleRate)
                                                           .withNumChannels (2)
                                                           .withBitsPerSample (32)
                                                           .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    }

    // A channel heard by itself (OfflineRender::Job::hearChannels), without its first samples, as many as its devices'
    // latency makes it late: the engine leaves out as many of the whole song's as that one is late (Engine::beginRender()).
    // What isn't sound (a device gone wrong) is silence, as it is in the whole song: a meter's filters would keep it.
    class ChannelListener final : public engine::StripListener
    {
    public:
        ChannelListener (std::function<void (const float* const*, int)> toTell, int latency, int blockSize)
            : told (std::move (toTell)),
              late (latency)
        {
            for (auto& side : sound)
                side.resize ((std::size_t) blockSize);
        }

        void hear (const float* const* channels, int numSamples) noexcept override
        {
            const auto skipped = std::min (late, numSamples);
            late -= skipped;

            if (skipped == numSamples)
                return;

            for (std::size_t side = 0; side < sound.size(); ++side)
                std::transform (channels[side] + skipped, channels[side] + numSamples, sound[side].begin(), devices::soundOf);

            const float* const sides[] { sound[0].data(), sound[1].data() };
            told (sides, numSamples - skipped);
        }

    private:
        const std::function<void (const float* const*, int)> told;
        int late;
        std::array<std::vector<float>, 2> sound {}; // room for a block of each side
    };
} // namespace

OfflineRender::OfflineRender (Setup s, const std::vector<Job>& toRender, Rendered whenRendered, Finished whenFinished)
    : juce::Thread ("Phazite render"),
      setup (std::move (s)),
      rendered (std::move (whenRendered)),
      finished (std::move (whenFinished)),
      madeAt (sandbox::getNanoseconds()),
      alive (std::make_shared<OfflineRender*> (this))
{
    JUCE_ASSERT_MESSAGE_THREAD

    // The project's engine plays none of its plug-ins while this has them. One still loading, as the project opened, would
    // play nothing: nothing is rendered without it. Nor is anything while a block of the song stalls past a render's wait
    // (PlaybackSession::lendToRender()), which still plays the plug-ins: the session isn't lent, and nothing is compiled.
    auto lent = true;

    if (setup.session != nullptr)
    {
        // The plug-ins the song holds now, among them one it got a moment ago (a version brought back), which loads in the
        // background as any plug-in added does (known bug 166): rendered before it was, it played silence.
        setup.session->getPlugins().sync();

        if (const auto loading = setup.session->getPlugins().getLoading(); ! loading.isEmpty())
            whyNot = words::renders::pluginsLoading (loading.size(), text::joinList (loading));

        // So do the samplers' instruments, which load in the background as plug-ins do: one rendered before it arrived
        // played nothing.
        if (const auto instruments = setup.session->getInstruments().getLoading(); whyNot.isEmpty() && ! instruments.isEmpty())
            whyNot = words::renders::instrumentsLoading (instruments.size(), text::joinList (instruments));

        // One that couldn't be read plays silent, as a sound file that isn't there does: rendered, and said.
        notices = setup.session->getInstruments().describeFailed();

        lent = setup.session->lendToRender (true);

        // A render plays each plug-in whole from its first block: one that came in a moment ago, in the background, which
        // live playback fades in, joins it late no more (else the render's own processor of it faded its first 5 ms in).
        if (lent)
            setup.session->getPlugins().forgetJoinsLate();
        else
            whyNot = words::renders::busy;
    }
    else
    {
        notices = setup.notices; // what a render's own loads said (SamplerInstruments.h: OwnInstrumentLoads)
    }

    // Each job compiled as its turn comes (known bug 125: an export of stems compiled them all here, and held them all): the
    // first now, so that it starts at once, unless clips' renders must be made for it first, on the render's thread.
    for (const auto& job : toRender)
        jobs.push_back ({ job });

    if (! jobs.empty() && lent)
        takeTurn (0, false);

    startThread (setup.background ? juce::Thread::Priority::low : juce::Thread::Priority::normal);
}

void OfflineRender::takeTurn (size_t index, bool rendersMade)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! hasBegun && setup.session != nullptr && setup.session->getPlugins().findComingBack() != nullptr)
        return;

    hasBegun = true;
    auto& job = jobs[index];

    // Those this thread made, told; or those it needs, found now, the song read here alone (known bug 198: a source written
    // again while the job before played names a render of its own, made now): with none to make, it is compiled at once.
    if (rendersMade)
    {
        if (setup.clipsOf != nullptr)
            announceClipRenders (*setup.clipsOf, job.made);

        job.toMake.clear();
        job.made.clear();
    }
    else if (setup.clipsOf != nullptr)
    {
        job.toMake = findMissingClipRenders (*setup.clipsOf);
    }

    if (job.toMake.empty())
        compile (index);
}

void OfflineRender::compile (size_t index)
{
    JUCE_ASSERT_MESSAGE_THREAD

    // The job before let go of, or this one as it was tried already (run()), with what its plan played (its player, on this
    // thread), but its plug-ins, which play live again as this goes (~OfflineRender()).
    for (auto i = index > 0 ? index - 1 : index; i <= index; ++i)
    {
        jobs[i].plugins.clear();
        jobs[i].heard.clear();
        jobs[i].plan = nullptr;
        jobs[i].listeners.clear();
        jobs[i].player = nullptr;
    }

    auto& compiled = jobs[index];
    compiled.player = setup.makePlayer();

    // A frozen track's file has what follows in the song in its echoes, so only a part at the song's end, whose tails are the
    // song's own, plays it.
    if (const auto& part = compiled.job.part; part.has_value() && (part->loops || ! part->endsSong))
        compiled.player->playFrozenLive();

    compiled.plan = compiled.player->compile (setup.sampleRate, setup.blockSize, std::nullopt, compiled.job.of);

    if (const auto& part = compiled.job.part; part.has_value())
    {
        if (part->loops)
            engine::loopPlan (*compiled.plan, part->start, part->end);
        else if (! part->endsSong)
            engine::endPlanAt (*compiled.plan, part->end);
    }

    compiled.pluginTailSeconds = getLongestTail (*compiled.plan, true);

    const auto listen = [this, &compiled] (const std::map<std::int64_t, Job::Hear>& toTell, std::int64_t id,
                                           int latency) -> engine::StripListener*
    {
        const auto found = toTell.find (id);

        if (found == toTell.end())
            return nullptr;

        compiled.listeners.push_back (std::make_unique<ChannelListener> (found->second, latency, setup.blockSize));
        return compiled.listeners.back().get();
    };

    for (auto& strip : compiled.plan->strips)
    {
        strip.listener = listen (compiled.job.hearChannels, strip.id, strip.latency);
        strip.inputListener = listen (compiled.job.hearInputs, strip.id, strip.inputs.empty() ? 0 : strip.inputs.front().latency);

        for (const auto& device : strip.devices)
        {
            if (auto* plugin = dynamic_cast<SandboxedProcessor*> (&device.node->getRunner().getProcessor()))
            {
                compiled.plugins.push_back (plugin);
                // One node for each instance, whose processor holds it for the renders until ~OfflineRender() lets go of it.
                if (std::none_of (playedPlugins.begin(), playedPlugins.end(),
                                  [plugin] (const auto& node)
                                  {
                                      return &static_cast<SandboxedProcessor&> (node->getRunner().getProcessor()).getInstance()
                                             == &plugin->getInstance();
                                  }))
                    playedPlugins.push_back (device.node);

                if (device.node->isOn())
                    compiled.heard.push_back (plugin);
            }
        }
    }
}

bool OfflineRender::waitForTurn (size_t index, bool rendersMade)
{
    // On the message thread, where a song is read, unless this has gone by then; this thread waits, woken by the turn or by
    // its end (~OfflineRender()), never ended by force. The first is asked for until it is taken.
    while (! threadShouldExit())
    {
        juce::MessageManager::callAsync (
            [token = alive, index, rendersMade]
            {
                if (auto* render = *token)
                {
                    render->takeTurn (index, rendersMade);
                    render->turnTaken.signal();
                }
            });

        turnTaken.wait (-1);

        if (hasBegun)
            break;

        turnTaken.wait (turnAskedMilliseconds);
    }

    return ! threadShouldExit();
}

void OfflineRender::makeRendersOf (size_t index)
{
    // Off the message thread, which stays free (the window, its Cancel), each stopping between the stretcher's blocks once
    // this is cancelled, and leaving no part of its file: its share of the job's progress first. One that fails plays as
    // silence, as it does live (ClipRenders.h), and fails nothing.
    auto& job = jobs[index];
    playedFrom = makingShare;
    job.made = phazite::makeClipRenders (
        job.toMake, [this] { return threadShouldExit(); }, [this, index] (double done) { showProgress ((int) index, makingShare * done); });
}

std::optional<OfflineRender::Wait> OfflineRender::findWait() const
{
    JUCE_ASSERT_MESSAGE_THREAD

    std::optional<Wait> longest;
    const auto now = sandbox::getNanoseconds();

    // One that is still to come back from the render before, for which this one hasn't begun (takeTurn()).
    if (! hasBegun && setup.session != nullptr)
        if (auto* instance = setup.session->getPlugins().findComingBack())
            if (const auto seconds = (double) (now - madeAt) * 1.0e-9;
                seconds * 1000.0 > instance->getRemote().getHelper().getAudioHangMilliseconds())
                return Wait { instance->getDescription().name, seconds };

    // Its plug-ins' blocks or channels it waits for (each plug-in's clock is an atomic; the jobs change on the message thread
    // alone, as each is compiled).
    for (const auto& job : jobs)
    {
        for (const auto* plugin : job.plugins)
        {
            const auto since = plugin->getRenderWaitSince();
            auto& helper = plugin->getInstance().getRemote().getHelper();
            const auto seconds = since != 0 ? (double) (now - since) * 1.0e-9 : 0.0;

            if (since != 0 && seconds * 1000.0 > helper.getAudioHangMilliseconds() && (! longest.has_value() || seconds > longest->seconds))
                longest = Wait { plugin->getInstance().getDescription().name, seconds };
        }
    }

    return longest;
}

OfflineRender::~OfflineRender()
{
    JUCE_ASSERT_MESSAGE_THREAD
    // It looks at threadShouldExit() between blocks (and between the stretcher's, making clips' renders), and waits no longer
    // for a plug-in to play the one it is in, nor for a job's turn, which no longer comes: never ended by force, which can
    // leave a lock it held held for ever.
    signalThreadShouldExit();
    *alive = nullptr;
    turnTaken.signal();

    for (const auto& job : jobs)
        for (auto* plugin : job.plugins)
            plugin->cancelRender();

    stopThread (-1);

    // What the renders played, before the project's engine plays the plug-ins again: as the last of their processors goes,
    // each plug-in plays live again, told so now rather than as the first live block comes, which its switch would make late
    // (HostedPlugin::letGoOfRender()).
    jobs.clear();
    playedPlugins.clear();

    if (setup.session != nullptr)
    {
        setup.session->getPlugins().takeBackFrozen();
        setup.session->lendToRender (false);
    }
}
void OfflineRender::setProgress (int job, double ofJob) noexcept
{
    // After the share its clips' renders took, if it made any.
    showProgress (job, playedFrom + (1.0 - playedFrom) * juce::jlimit (0.0, 1.0, ofJob));
}

void OfflineRender::showProgress (int job, double share) noexcept
{
    progress.store ((float) ((job + juce::jlimit (0.0, 1.0, share)) / (double) std::max<size_t> (1, jobs.size())),
                    std::memory_order_relaxed);
}

void OfflineRender::run()
{
    auto result = whyNot.isEmpty() ? juce::Result::ok() : juce::Result::fail (whyNot);
    auto isTriedAgain = false;
    std::set<const HostedPlugin*> crashed; // the frozen tracks' that a job was played again for

    for (size_t i = 0; i < jobs.size() && result.wasOk() && ! threadShouldExit();)
    {
        playedFrom = 0.0;

        // Its turn (the first's was taken as this was made, if all plug-ins were back): the clips' renders it needs made here,
        // then told and it compiled on the message thread.
        if ((i > 0 || isTriedAgain || ! hasBegun) && ! waitForTurn (i, false))
            break;

        if (! jobs[i].toMake.empty())
        {
            makeRendersOf (i);

            if (threadShouldExit() || ! waitForTurn (i, true))
                break;
        }

        if (jobs[i].plan == nullptr)
            break;

        result = play (jobs[i], (int) i);

        // A frozen track's plug-in that crashed as it played again (SongPlayer::playFrozenLive()) is one that the song plays
        // without: the job is played once more, from the track's file, once for each such plug-in. One whose track's file
        // isn't there either fails it.
        isTriedAgain = false;

        if (result.failed())
            for (const auto* plugin : jobs[i].plugins)
                if (const auto& instance = plugin->getInstance(); instance.isLent() && instance.hasCrashed())
                    isTriedAgain = crashed.insert (&instance).second || isTriedAgain;

        if (isTriedAgain)
            result = juce::Result::ok();
        else
            ++i;
    }

    if (! threadShouldExit() && finished != nullptr)
        finished (result);
}

OfflineRender::Stretch OfflineRender::findStretch (const Job& job, const engine::TempoMap& tempo) const
{
    const auto inSamples = [this] (double seconds) { return roundToWhole<std::int64_t> (std::max (0.0, seconds) * setup.sampleRate); };
    const auto tail = (std::int64_t) std::llround (job.tailSeconds * setup.sampleRate);

    if (! job.part.has_value())
    {
        // From the song's time it starts at: its samples from there are what it counts.
        const auto first = inSamples (job.startSeconds);
        return { .firstBeat = tempo.toBeats ((double) first),
                 .length = std::max<std::int64_t> (0, inSamples (job.endSeconds) - first),
                 .tail = tail };
    }

    // Where the engine has the part's ends, a loop's too, to the sample.
    const auto start = (std::int64_t) std::llround (tempo.toSamples (job.part->start));
    const auto length = std::max<std::int64_t> (0, (std::int64_t) std::llround (tempo.toSamples (job.part->end)) - start);

    if (! job.part->loops)
        return { .lead = start, .length = length, .tail = tail };

    const auto rounds = std::max<std::int64_t> (1, (tail + length - 1) / std::max<std::int64_t> (1, length));
    return { .firstBeat = job.part->start, .lead = rounds * length, .length = length };
}

juce::Result OfflineRender::play (Compiled& compiled, int index)
{
    const auto& job = compiled.job;
    const auto failed = juce::Result::fail (::phazite::text::song::project::writing::couldntWrite (job.file.getFileName()));

    // A plug-in that had crashed before (and wasn't reloaded) would play nothing: nothing is rendered without it. One
    // switched off isn't heard, crashed or not.
    for (const auto* plugin : compiled.heard)
        if (plugin->getInstance().hasCrashed())
            return juce::Result::fail (words::renders::pluginCrashed (plugin->getInstance().getDescription().name));

    // A job that is only heard writes nothing; any other without a file fails, as one whose file can't be made does.
    const auto writes = job.hear == nullptr || job.file != juce::File();
    auto writer = writes ? makeFloatWriter (job.file, setup.sampleRate) : nullptr;

    if (writes && writer == nullptr)
        return failed;

    const auto stretch = findStretch (job, compiled.plan->tempo);

    engine::Engine engine;
    engine.setNumThreads (setup.numThreads, engine::Workers::Use::render);
    engine.prepare (setup.sampleRate, setup.blockSize);
    engine.setPlan (std::move (compiled.plan));
    engine.locate (stretch.firstBeat);

    // The sound files its plan plays, each once (two clips can play one, in two places), and a version's bounce compared:
    // between two parts, when no thread plays (the engine's workers wait for the next part), each lets go of what it read
    // before the part just played and not in it, at once. A clip plays on forward into what it read last or what follows;
    // one that comes back to what was let go of reads it from the disk again, the same samples (a file that may read other
    // samples there, or a short one, lets go of nothing: AudioFile::letGoOfUnread()).
    std::vector<engine::AudioFile*> files;

    if (const auto* played = engine.getPlan())
    {
        const auto addFile = [&files] (const std::shared_ptr<engine::AudioFile>& file)
        {
            if (file != nullptr && std::find (files.begin(), files.end(), file.get()) == files.end())
                files.push_back (file.get());
        };

        for (const auto& strip : played->strips)
            for (const auto& region : strip.audio)
                addFile (region.file);

        if (played->comparison.has_value())
            addFile (played->comparison->bounce.file);
    }

    // And the recordings its samplers' instruments read as they play, the same way (RecordingFile.h: letGoOfUnread()).
    const auto letGo = [&files, &compiled]
    {
        for (auto* file : files)
            file->letGoOfUnread();

        compiled.player->letGoOfUnreadRecordings();
    };

    engine::LoudnessMeter meter;
    meter.prepare (setup.sampleRate, partSamples);
    juce::AudioBuffer<float> part (2, partSamples);
    const auto endSample = stretch.length;
    const auto lastSample = endSample + stretch.tail;
    std::int64_t done = 0;
    engine.beginRender();

    const auto write = [&writer, &meter, &done, &job] (juce::AudioBuffer<float>& audio, int from, int length)
    {
        const juce::AudioBuffer<float> written (audio.getArrayOfWritePointers(), 2, from, length); // the same memory

        if (writer != nullptr && ! writer->writeFromAudioSampleBuffer (written, 0, length))
            return false;

        if (job.hear != nullptr)
            job.hear (written, length);

        meter.process (written.getArrayOfReadPointers(), 2, length);
        done += length;
        return true;
    };

    // A plug-in that went as it played, or was ended for hanging: nothing is written without it.
    const auto findFailedPlugin = [this, &compiled]() -> const SandboxedProcessor*
    {
        if (! threadShouldExit())
            for (const auto* plugin : compiled.plugins)
                if (plugin->hasFailedInRender())
                    return plugin;

        return nullptr;
    };

    const auto failedFor = [] (const SandboxedProcessor& plugin)
    { return juce::Result::fail (words::renders::pluginCrashedRendering (plugin.getInstance().getDescription().name)); };

    // The song: what comes before what is written of it is played all the same, as it may ring on into it, and in the same
    // blocks as where all of it is written, so that it sounds the same to the sample.
    const auto songLength = stretch.lead + endSample;

    for (auto played = (std::int64_t) 0; ! threadShouldExit() && played < songLength;)
    {
        const auto length = (int) std::min<std::int64_t> (partSamples, songLength - played);
        engine.renderPart (part.getArrayOfWritePointers(), length);
        letGo();

        if (const auto* plugin = findFailedPlugin())
            return failedFor (*plugin);

        const auto from = (int) std::clamp<std::int64_t> (stretch.lead - played, 0, length);

        if (from < length && ! write (part, from, length - from))
            return failed;

        played += length;
        setProgress (index, setup.playedShare * (double) played / (double) songLength);
    }

    // Then its tails, a block at a time, until they have been silent for as long as the longest tail the devices played
    // report, with their values as they are then: a delay is silent between its echoes, and a block of silence isn't the
    // tail's end. The silence it ends with isn't written: what is silent waits here until sound follows it.
    const auto* plan = engine.getPlan();
    const auto blockLength = std::min (setup.blockSize, partSamples);
    juce::AudioBuffer<float> quiet;
    auto numQuiet = 0;

    for (auto played = done, sinceLetGo = (std::int64_t) 0; ! threadShouldExit() && played < lastSample; played += blockLength)
    {
        engine.renderPart (part.getArrayOfWritePointers(), blockLength);

        // As often as between the song's parts, not after each block.
        if ((sinceLetGo += blockLength) >= partSamples)
        {
            letGo();
            sinceLetGo = 0;
        }

        if (const auto* plugin = findFailedPlugin())
            return failedFor (*plugin);

        if (part.getMagnitude (0, blockLength) >= silence)
        {
            if ((numQuiet > 0 && ! write (quiet, 0, numQuiet)) || ! write (part, 0, blockLength))
                return failed;

            numQuiet = 0;
            continue;
        }

        const auto tailSeconds = plan != nullptr ? std::max (compiled.pluginTailSeconds, getLongestTail (*plan, false)) : 0.0;
        const auto hold = (std::int64_t) std::llround (std::min (tailSeconds, job.tailSeconds) * setup.sampleRate);

        if (numQuiet + blockLength >= hold)
            break;

        if (quiet.getNumSamples() == 0)
            quiet.setSize (2, (int) (lastSample - endSample) + blockLength);

        for (int channel = 0; channel < 2; ++channel)
            quiet.copyFrom (channel, numQuiet, part, channel, 0, blockLength);

        numQuiet += blockLength;
    }

    engine.endRender();
    writer = nullptr; // written whole

    if (threadShouldExit())
        return juce::Result::fail (words::renders::cancelled);

    return rendered != nullptr ? rendered (*this, index, meter.getReadings()) : juce::Result::ok();
}
} // namespace phazite
