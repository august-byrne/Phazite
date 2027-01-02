// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/MixCheck.h"
#include "player/playback/internal/OfflineRender.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/project/internal/ContextPlayer.h"
#include "player/transport/internal/Playback.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Sections.h"
#include "song/arrangement/internal/Selection.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/Numbers.h"
#include "song/base/internal/MapChanges.h"
#include "song/devices/internal/DrumKit.h"
#include "song/mixer/internal/Buses.h"
#include "song/mixer/internal/Mixer.h"
#include "song/mixer/internal/SoundLoops.h"
#include "song/notes/internal/Notes.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Playhead.h"
#include "song/transport/internal/Tempo.h"

#include <PhaziteText/player-mixer.h>
#include <PhaziteText/units.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>

namespace phazite
{
namespace words = ::phazite::text::player::mixer;
namespace units = ::phazite::text::units;

namespace
{
    // The rate the mix is rendered at: BS.1770's own, whose filters are written for it, and enough for all it measures.
    constexpr double checkRate = 48000.0;
    constexpr int checkBlock = 512;

    // The song's bars, to its end, which is the end of the bar its last clip ends in (getSongEnd()).
    std::vector<BeatPosition> getBarStarts (const Song& song)
    {
        const auto bars = getBars (song);
        const auto end = getSongEnd (song);
        const auto tiny = BeatDuration::fromBeats (1.0e-6);
        std::vector<BeatPosition> starts;

        for (int bar = 0; bars.getBarStart (bar) < end - tiny; ++bar)
            starts.push_back (bars.getBarStart (bar));

        starts.push_back (end);
        return starts;
    }

    // The parts mono is judged by: the song's sections, and what is outside them; or runs of bars where it has none.
    std::vector<BarRun> getParts (const Song& song, const std::vector<BeatPosition>& barStarts)
    {
        const auto numBars = (int) barStarts.size() - 1;
        std::set<int> cuts { 0, numBars };

        const auto getBarFrom = [&barStarts, numBars] (BeatPosition beat)
        {
            const auto from = std::lower_bound (barStarts.begin(), barStarts.end(), beat);
            return std::min (numBars, (int) std::distance (barStarts.begin(), from));
        };

        for (const auto& section : getSections (song))
        {
            cuts.insert (getBarFrom (section.range.getStart()));
            cuts.insert (getBarFrom (section.range.getEnd()));
        }

        if (cuts.size() <= 2)
            for (int bar = mixLimits::monoBars; bar < numBars; bar += mixLimits::monoBars)
                cuts.insert (bar);

        std::vector<BarRun> parts;

        for (auto cut = cuts.begin(); std::next (cut) != cuts.end(); ++cut)
            parts.push_back ({ *cut, *std::next (cut) - 1 });

        return parts;
    }

    // Whether anything of a clip is heard: a MIDI clip without a note that plays isn't.
    bool playsAnything (const Song& song, const ClipValue& clip)
    {
        if (clip.muted)
            return false;

        if (clip.isAudio())
            return true;

        const auto notes = getClipNotesPlayed (song, clip.id);
        return std::any_of (notes.begin(), notes.end(), [] (const NoteData& note) { return ! note.muted && ! note.slide; });
    }

    // The windows in which a track's clips play; none marked for a track without any. Each clip's found by its ends, as a song
    // has thousands of both.
    std::vector<char> findWhereItPlays (const Song& song, TrackID track, const engine::MixWindows& windows)
    {
        std::vector<char> plays ((std::size_t) windows.getNumWindows(), 0);

        for (const auto& clip : getClipValues (song, track))
        {
            if (! playsAnything (song, clip))
                continue;

            const auto range = getLiveClipRange (song, clip);
            const auto from = roundToWhole<std::int64_t> (toSeconds (song, range.getStart()) * windows.sampleRate);
            const auto to = roundToWhole<std::int64_t> (toSeconds (song, range.getEnd()) * windows.sampleRate);

            // From the first window that ends after the clip's start, to the last that starts before its end.
            const auto ends = windows.starts.begin() + 1;
            const auto first = (std::size_t) std::distance (ends, std::upper_bound (ends, windows.starts.end(), from));

            for (auto window = first; window < plays.size() && windows.starts[window] < to; ++window)
                plays[window] = 1;
        }

        return plays;
    }

    // The channels a track's own sound goes through on its way to the master, in their order: its bus, the bus that one is in,
    // a track it plays into. None at all where it doesn't reach the master now, as where it plays only through its sends.
    std::optional<std::vector<TrackID>> findWayToMaster (const Song& song, TrackID track)
    {
        if (isTrackMuted (song, track, true) || isSilencedBySolo (song, track) || isOwnSoundCutBySolo (song, track)
            || hasNoOutput (song, track))
            return std::nullopt;

        std::vector<TrackID> way;

        for (auto through = getOutput (song, track); through.isValid(); through = getOutput (song, through))
        {
            if (isTrackMuted (song, through, true) || isSilencedBySolo (song, through) || hasNoOutput (song, through))
                return std::nullopt;

            way.push_back (through);
        }

        return way;
    }

    // What the rules read of the song, but what is measured, and each track's way to the master: message thread.
    MixInput readInput (const Song& song, const std::vector<BeatPosition>& barStarts, std::vector<std::vector<TrackID>>& ways)
    {
        MixInput input;
        std::vector<std::int64_t> samples;

        for (const auto beat : barStarts)
            samples.push_back (roundToWhole<std::int64_t> (toSeconds (song, beat) * checkRate));

        input.windows = std::make_shared<const engine::MixWindows> (engine::makeMixWindows (samples, checkRate));
        input.parts = getParts (song, barStarts);

        for (const auto id : getTrackIDsOfKind (song, TrackValue::Kind::track))
        {
            auto way = findWayToMaster (song, id);

            if (! way.has_value())
                continue;

            MixInput::Track track;
            track.id = id;
            track.plays = findWhereItPlays (song, id, *input.windows);

            // A track without clips that plays a drum sampler's pad is heard too; any other has nothing to measure.
            const auto playsPad = getTrackPad (song, id).has_value();
            const auto playsClips = std::any_of (track.plays.begin(), track.plays.end(), [] (char plays) { return plays != 0; });

            if (! playsPad && ! playsClips)
                continue;

            // Whose silence is no mistake: a sidechain's source may be there only to be listened to (a ghost kick); a pad's
            // track plays what the drum sampler's clips say, which its own don't tell; the sampler's own may play no pad that
            // is left to it; and a fader may be down under a send before it, through which the track is heard.
            const auto isListenedTo = getTracksFedBy (song, id).size() > getTracksSoundFedBy (song, id).size();
            const auto sends = getSendValues (song, id);
            const auto sendsBeforeFader = std::any_of (sends.begin(), sends.end(), [] (const SendValue& send) { return send.preFader; });
            track.isBalanced = ! playsPad && ! isListenedTo && ! sendsBeforeFader && ! hasPadsOnOwnTracks (song, id);
            input.tracks.push_back (std::move (track));
            ways.push_back (std::move (*way));
        }

        for (const auto& from : input.tracks)
        {
            const auto fed = getTracksSoundFedBy (song, from.id);

            for (const auto& into : input.tracks)
                if (into.id != from.id && std::find (fed.begin(), fed.end(), into.id) != fed.end())
                    input.linked.emplace_back (from.id, into.id);
        }

        return input;
    }

    template <typename Area>
    bool isSameArea (const Area& a, const Area& b)
    {
        return a.isSameAs (b) || a == b;
    }

    // A track and a clip without what nobody hears of them: a track's name, its color, its key and what it records, and a
    // clip's name.
    TrackValue getHeard (TrackValue track)
    {
        track.name.reset();
        track.colour.reset();
        track.key.reset();
        track.input = {};
        track.monitoring = TrackValue::Monitoring::whileArmed;
        return track;
    }

    ClipValue getHeard (ClipValue clip)
    {
        clip.name = {};
        return clip;
    }

    // Whether nothing that differs between two maps of tracks, or of clips, is heard.
    template <typename Map>
    bool areHeardAlike (const Map& a, const Map& b)
    {
        const auto changes = findMapChanges (a, b);
        return std::all_of (
            changes.begin(), changes.end(), [] (const auto& change)
            { return change.before.has_value() && change.after.has_value() && getHeard (*change.before) == getHeard (*change.after); });
    }

    // Whether two states of a song sound the same: every area that is heard, by what they share, and compared only where
    // they don't. Not its sections, its view or its loop, which no render plays; nor what is a track's or a clip's name, as
    // who works through a check's results renames and colors what they come upon; nor what is armed, or frozen, which plays
    // what it played.
    bool soundsTheSame (const SongState& a, const SongState& b)
    {
        if (! a.notes.isSameAs (b.notes) || ! isSameArea (a.tempoMap, b.tempoMap) || ! isSameArea (a.curves, b.curves)
            || ! isSameArea (a.modulation, b.modulation) || ! isSameArea (a.sends, b.sends) || ! isSameArea (a.deviceStore, b.deviceStore)
            || ! isSameArea (a.devices, b.devices))
            return false;

        const auto switches = findChanges (a.trackSwitches, b.trackSwitches);
        return switches.mutes.empty() && switches.solos.empty() && findMapChanges (a.clips.tracks, b.clips.tracks).empty()
               && areHeardAlike (a.clips.clips, b.clips.clips) && areHeardAlike (a.tracks.tracks, b.tracks.tracks)
               && getHeard (a.tracks.master) == getHeard (b.tracks.master);
    }

    //==============================================================================
    juce::String describeDecibels (float decibels)
    {
        return units::decibels (juce::String (decibels, 1));
    }

    juce::String describeProblem (const MixProblem& problem, MixTarget target)
    {
        namespace problems = words::mixCheck::problems;

        switch (problem.kind)
        {
            case MixProblemKind::clipping:
                return problems::clipping (describeDecibels (problem.amount));
            case MixProblemKind::truePeak:
                return problems::truePeak (units::truePeak (juce::roundToInt (mixLimits::truePeak)),
                                           units::truePeak (juce::String (problem.amount, 1)));
            case MixProblemKind::tooLoud:
                return problems::tooLoud (
                    units::loudness (juce::String (problem.amount, 1)),
                    units::loudness (juce::roundToInt (getTargetLevel (target).value_or (MixTargetLevel {}).loudness)));
            case MixProblemKind::tooQuiet:
                return problems::tooQuiet (
                    units::loudness (juce::String (problem.amount, 1)),
                    units::loudness (juce::roundToInt (getTargetLevel (target).value_or (MixTargetLevel {}).loudness)));
            case MixProblemKind::wideRange:
                return problems::wideRange (units::loudnessUnits (juce::String (problem.amount, 1)));
            case MixProblemKind::narrowRange:
                return problems::narrowRange (units::loudnessUnits (juce::String (problem.amount, 1)));
            case MixProblemKind::mono:
                return problems::mono (describeDecibels (std::min (problem.amount, 60.0f)));
            case MixProblemKind::lowsCancel:
                return problems::lowsCancel (describeDecibels (problem.amount));
            case MixProblemKind::crowdedLows:
                return problems::crowdedLows;
            case MixProblemKind::crowdedMids:
                return problems::crowdedMids;
            case MixProblemKind::harsh:
                return problems::harsh;
            case MixProblemKind::wideBass:
                return problems::wideBass;
            case MixProblemKind::silent:
                return problems::silent;
            case MixProblemKind::farQuieter:
                return problems::farQuieter (units::loudnessUnits (juce::roundToInt (problem.amount)));
        }

        jassertfalse;
        return {};
    }

    juce::String describeWhy (const MixProblem& problem)
    {
        namespace reasons = words::mixCheck::reasons;

        switch (problem.kind)
        {
            case MixProblemKind::clipping:
                return reasons::clipping;
            case MixProblemKind::truePeak:
                return reasons::truePeak;
            case MixProblemKind::tooLoud:
                return reasons::tooLoud;
            case MixProblemKind::tooQuiet:
                return reasons::tooQuiet;
            case MixProblemKind::wideRange:
                return reasons::wideRange;
            case MixProblemKind::narrowRange:
                return reasons::narrowRange;
            case MixProblemKind::mono:
                return reasons::mono;
            case MixProblemKind::lowsCancel:
                return reasons::lowsCancel;
            case MixProblemKind::crowdedLows:
                return reasons::crowdedLows;
            case MixProblemKind::crowdedMids:
                return reasons::crowdedMids;
            case MixProblemKind::harsh:
                return reasons::harsh;
            case MixProblemKind::wideBass:
                return reasons::wideBass;
            case MixProblemKind::silent:
                return problem.tracks.empty() ? reasons::silentMix : reasons::silent;
            case MixProblemKind::farQuieter:
                return reasons::farQuieter;
        }

        jassertfalse;
        return {};
    }

    // The bars as a musician counts them, from 1: "Bar 5", "Bars 5 to 8 and 13", at most so many runs of them.
    juce::String describeBars (const std::vector<BarRun>& runs)
    {
        namespace places = words::mixCheck::places;
        constexpr std::size_t mostShown = 4;

        if (runs.empty())
            return places::wholeSong;

        if (runs.size() == 1 && runs.front().first == runs.front().last)
            return places::bar (runs.front().first + 1);

        juce::StringArray shown;

        for (std::size_t i = 0; i < std::min (runs.size(), mostShown); ++i)
        {
            if (const auto& run = runs[i]; run.first == run.last)
                shown.add (juce::String (run.first + 1));
            else
                shown.add (units::range (run.first + 1, run.last + 1));
        }

        if (runs.size() > mostShown)
            shown.add (places::more (runs.size() - mostShown));

        return places::bars (text::joinList (shown));
    }

    juce::String describeTracks (const Song& song, const std::vector<TrackID>& tracks)
    {
        if (tracks.empty())
            return words::mixCheck::places::wholeMix;

        juce::StringArray names;

        for (const auto track : tracks)
            names.add (getTrackName (song, track));

        return text::joinList (names);
    }
} // namespace

//==============================================================================
// The latest check's results, with the song as it was then.
struct MixCheck::Found
{
    SongState state {};
    std::vector<BeatPosition> barStarts {}; // and the song's end
    std::vector<MixProblem> problems {};    // but that of its loudness, which follows the target
    std::optional<float> loudness {}, loudnessRange {}, truePeak {};
};

// The render under way, which the host shows: the song once, the mix measured as it plays and each track beside it as it
// leaves its fader (OfflineRender::Job::hearChannels), none of their sound kept. Rendering each track by itself instead took
// as many renders as the song has tracks. What the buses and the master do to a track is known from what comes into them and
// what leaves them (hearInputs; engine::hearThrough()). The rules run on the render's thread too, once it has played.
class MixCheck::Render final : public ProgressItem
{
public:
    Render (std::weak_ptr<MixCheck> check, Song& toCheck, std::function<void (const juce::Result&)> callback)
        : owner (std::move (check)),
          song (&toCheck),
          onFinished (std::move (callback)),
          alive (std::make_shared<Render*> (this)),
          work (std::make_shared<Work>())
    {
        if (isSongPlaying (toCheck))
            stopAndReturn (toCheck);

        // The plug-ins' settings with it, as a save stores them: one after the check changes nothing of what it heard.
        toCheck.storeDeviceStates();
        work->found.state = getSongState (toCheck);
        work->found.barStarts = getBarStarts (toCheck);
        work->input = readInput (toCheck, work->found.barStarts, work->ways);

        OfflineRender::Job job;
        job.endSeconds = toSeconds (toCheck, getSongEnd (toCheck));
        job.hear = [shared = work] (const juce::AudioBuffer<float>& audio, int numSamples)
        { shared->getMeter().process (audio.getArrayOfReadPointers(), audio.getNumChannels(), numSamples); };

        const auto hear =
            [&shared = work] (std::map<std::int64_t, OfflineRender::Job::Hear>& into, Meters& meters, std::int64_t id, bool lows)
        {
            if (const auto [place, isNew] = meters.try_emplace (id); isNew)
                into[id] = [shared, &meter = place->second, lows] (const float* const* channels, int numSamples)
                { shared->make (meter, { .truePeak = false, .lows = lows }).process (channels, 2, numSamples); };
        };

        // The tracks first, whose lows are held against each other: one that another plays into is a channel on its way too.
        for (const auto& track : work->input.tracks)
            hear (job.hearChannels, work->leaving, (std::int64_t) track.id.getRaw(), true);

        hear (job.hearInputs, work->coming, master, false);

        for (const auto& way : work->ways)
        {
            for (const auto through : way)
            {
                hear (job.hearChannels, work->leaving, (std::int64_t) through.getRaw(), false);
                hear (job.hearInputs, work->coming, (std::int64_t) through.getRaw(), false);
            }
        }

        auto* session = findSession (toCheck);
        const OfflineRender::Setup setup {
            .session = session,
            .makePlayer = [played = song, session]
            { return std::make_unique<SongPlayer> (*played, session != nullptr ? &session->getPlugins() : nullptr); },
            .clipsOf = song.get(),
            .numThreads = session != nullptr ? session->getHost().getNumThreads() : 1,
            .sampleRate = checkRate,
            .blockSize = checkBlock
        };

        render = std::make_unique<OfflineRender> (
            setup, std::vector<OfflineRender::Job> { job },
            [shared = work] (OfflineRender&, int, const engine::LoudnessMeter::Readings&) { return shared->finish(); },
            [weakAlive = std::weak_ptr<Render*> (alive)] (const juce::Result& result)
            {
                juce::MessageManager::callAsync (
                    [weakAlive, result]
                    {
                        if (const auto locked = weakAlive.lock())
                            (*locked)->finish (result);
                    });
            });
    }

    ~Render() override
    {
        alive = nullptr; // no callback from here on
        render = nullptr;

        if (const auto check = owner.lock())
            check->cancelled (*this);
    }

    juce::String getTitle() const override { return words::mixCheck::checking; }
    float getProgress() const override { return render != nullptr ? render->getProgress() : 1.0f; }
    std::optional<RenderWait> getWait() const override { return render != nullptr ? render->findWait() : std::nullopt; }

private:
    using Meters = std::map<std::int64_t, std::unique_ptr<engine::MixMeter>>; // by the channels' IDs, 0 for the master

    static constexpr std::int64_t master = 0;

    // What the render's threads work on, and the message thread takes once they have ended: the mix's meter, and those of what
    // leaves the channels and of what comes into them, each made as its first sound comes and used by one thread at a time.
    struct Work
    {
        MixInput input {};
        std::vector<std::vector<TrackID>> ways {}; // for each of its tracks, the channels it goes through to the master
        Found found {};
        std::unique_ptr<engine::MixMeter> mix {};
        Meters leaving {}, coming {};

        engine::MixMeter& make (std::unique_ptr<engine::MixMeter>& meter, engine::MixMeter::Wants wants) const
        {
            if (meter == nullptr)
                meter = std::make_unique<engine::MixMeter> (input.windows, wants);

            return *meter;
        }

        engine::MixMeter& getMeter() { return make (mix, { .truePeak = true, .lows = false }); }

        std::map<std::int64_t, engine::MixMeasure> finish (Meters& meters) const
        {
            std::map<std::int64_t, engine::MixMeasure> measures;

            for (auto& [id, meter] : meters)
                measures[id] = make (meter, {}).finish(); // silent, where its channel never played

            return measures;
        }

        // On the render's thread, once the song has played.
        juce::Result finish()
        {
            input.master = getMeter().finish();
            found.loudness = input.master.integrated;
            found.loudnessRange = input.master.loudnessRange;
            auto highest = 0.0f;

            for (const auto& window : input.master.windows)
                highest = std::max (highest, window.truePeak);

            if (highest > 0.0f)
                found.truePeak = 20.0f * std::log10 (highest);

            const auto left = finish (leaving), came = finish (coming);

            for (std::size_t i = 0; i < input.tracks.size(); ++i)
            {
                auto& track = input.tracks[i];
                track.own = left.at ((std::int64_t) track.id.getRaw());
                track.measure = track.own;

                for (const auto through : ways[i])
                    engine::hearThrough (track.measure, came.at ((std::int64_t) through.getRaw()),
                                         left.at ((std::int64_t) through.getRaw()), *input.windows);

                engine::hearThrough (track.measure, came.at (master), input.master, *input.windows);
            }

            found.problems = findMixProblems (input);
            return juce::Result::ok();
        }
    };

    const std::weak_ptr<MixCheck> owner;
    const Song::Ptr song;
    const std::function<void (const juce::Result&)> onFinished;
    std::shared_ptr<Render*> alive; // what a callback on its way holds on to
    const std::shared_ptr<Work> work;
    std::unique_ptr<OfflineRender> render;

    void finish (const juce::Result& result)
    {
        render = nullptr; // the project plays its plug-ins again

        if (const auto check = owner.lock())
        {
            std::shared_ptr<const Found> results;

            if (result.wasOk())
                results = std::make_shared<const Found> (std::move (work->found));

            check->ended (*this, std::move (results), result);
        }

        if (const auto callback = onFinished; callback != nullptr)
            callback (result); // last: it may delete this
    }

    JUCE_DECLARE_NON_COPYABLE (Render)
};

//==============================================================================
MixCheck::MixCheck (const ProjectContext& c)
    : context (c)
{
}

void MixCheck::start (ProgressHost& host)
{
    if (isRunning())
        return;

    const juce::String title = words::mixCheck::checking;

    if (const auto whyNot = getWhyNotCheckMix (context); whyNot.isNotEmpty())
    {
        host.progressFinished (nullptr, title, juce::Result::fail (whyNot));
        return;
    }

    // The render names itself as it ends: known once it is made, before it calls back (a message after its thread ends).
    const auto made = std::make_shared<const ProgressItem*> (nullptr);
    auto render = std::make_unique<Render> (weak_from_this(), *findSong (context), [&host, title, made] (const juce::Result& result)
                                            { host.progressFinished (*made, title, result); });
    *made = render.get();
    running = render.get();
    tellMixCheckChanged (context); // before the host shows its progress, which holds the window from then on
    host.runProgress (std::move (render));
}

void MixCheck::ended (const Render& render, std::shared_ptr<const Found> results, const juce::Result& result)
{
    if (running != &render)
        return; // of a project closed since

    running = nullptr;
    found = std::move (results);
    whyFailed = result.getErrorMessage();
    tellMixCheckChanged (context);
}

void MixCheck::cancelled (const Render& render)
{
    if (running != &render)
        return; // it has ended, or its project has gone

    running = nullptr;
    tellMixCheckChanged (context);
}

void MixCheck::forget()
{
    running = nullptr;
    found = nullptr;
    whyFailed.clear();
    dismissed.clear();
}

bool MixCheck::isCurrent() const
{
    const auto* song = findSong (context);
    return song != nullptr && found != nullptr && soundsTheSame (found->state, getSongState (*song));
}

void MixCheck::setTarget (MixTarget wanted)
{
    if (target == wanted)
        return;

    target = wanted;
    tellMixCheckChanged (context);
}

MixCheck::Dismissed MixCheck::toDismissed (MixProblemKind kind, std::vector<TrackID> tracks)
{
    std::sort (tracks.begin(), tracks.end());
    return { kind, std::move (tracks) };
}

void MixCheck::dismiss (const MixFinding& finding)
{
    if (dismissed.insert (toDismissed (finding.kind, finding.tracks)).second)
        tellMixCheckChanged (context);
}

void MixCheck::restoreDismissed()
{
    if (dismissed.empty())
        return;

    dismissed.clear();
    tellMixCheckChanged (context);
}

MixCheckStatus MixCheck::getStatus() const
{
    MixCheckStatus status;

    if (running != nullptr)
    {
        status.stage = MixCheckStatus::Stage::running;
        status.progress = running->getProgress();
    }
    else if (whyFailed.isNotEmpty())
    {
        status.stage = MixCheckStatus::Stage::failed;
        status.whyFailed = whyFailed;
    }
    else if (found != nullptr)
    {
        status.stage = MixCheckStatus::Stage::checked;
    }

    // While another runs, the results of the one before stay to be read.
    const auto* song = findSong (context);

    if (found == nullptr || song == nullptr)
        return status;

    status.isCurrent = isCurrent();
    status.loudness = found->loudness;
    status.loudnessRange = found->loudnessRange;
    status.truePeak = found->truePeak;

    auto problems = found->problems;

    if (const auto loudness = checkLoudness (found->loudness, target))
        problems.push_back (*loudness);

    std::stable_sort (problems.begin(), problems.end(), [] (const MixProblem& a, const MixProblem& b) { return a.kind < b.kind; });

    for (const auto& problem : problems)
    {
        // One of a track gone since is gone with it.
        if (std::any_of (problem.tracks.begin(), problem.tracks.end(),
                         [song] (TrackID track) { return ! getTrackKind (*song, track).has_value(); }))
            continue;

        MixFinding finding;
        finding.kind = problem.kind;
        finding.tracks = problem.tracks;
        finding.bars = problem.bars;
        finding.range = problem.bars.empty() ? BeatRange (found->barStarts.front(), found->barStarts.back())
                                             : BeatRange (found->barStarts[(std::size_t) problem.bars.front().first],
                                                          found->barStarts[(std::size_t) problem.bars.back().last + 1]);
        finding.dismissed = dismissed.count (toDismissed (problem.kind, problem.tracks)) > 0;
        finding.problem = describeProblem (problem, target);
        finding.trackNames = describeTracks (*song, problem.tracks);
        finding.barNames = describeBars (problem.bars);
        finding.why = describeWhy (problem);
        status.findings.push_back (std::move (finding));
    }

    return status;
}

//==============================================================================
MixCheck* findMixCheck (const ProjectContext& context)
{
    auto* player = dynamic_cast<ContextPlayer*> (getPlayer (context));
    return player != nullptr ? &player->getMixCheck (context) : nullptr;
}

MixCheckStatus getMixCheckStatus (const ProjectContext& context)
{
    const auto* check = findMixCheck (context);
    return check != nullptr ? check->getStatus() : MixCheckStatus();
}

bool isMixCheckCurrent (const ProjectContext& context)
{
    const auto* check = findMixCheck (context);
    return check != nullptr && check->isCurrent();
}

juce::String getWhyNotCheckMix (const ProjectContext& context)
{
    const auto* song = findSong (context);

    if (song == nullptr || findMixCheck (context) == nullptr)
        return words::freezing::openAProjectFirst;

    if (isRecording (*song))
        return words::freezing::stopRecordingFirst;

    if (getSongEnd (*song) <= BeatPosition())
        return words::mixCheck::nothingToCheck;

    return {};
}

void checkMix (ProjectContext& context, ProgressHost& host)
{
    if (auto* check = findMixCheck (context))
        check->start (host);
}

MixTarget getMixTarget (const ProjectContext& context)
{
    const auto* check = findMixCheck (context);
    return check != nullptr ? check->getTarget() : MixTarget::streaming;
}

void setMixTarget (ProjectContext& context, MixTarget target)
{
    if (auto* check = findMixCheck (context))
        check->setTarget (target);
}

void showMixFinding (ProjectContext& context, const MixFinding& finding)
{
    auto* song = findSong (context);

    // Not under a take, which would go on from there, and which a MIDI keyboard would play another track in.
    if (song == nullptr || isRecording (*song))
        return;

    std::vector<TrackID> tracks;

    for (const auto track : finding.tracks)
        if (getTrackKind (*song, track).has_value())
            tracks.push_back (track);

    if (! tracks.empty())
    {
        auto& selection = getSelection (context);
        selection.selectOnly (tracks.front());

        for (std::size_t i = 1; i < tracks.size(); ++i)
            selection.addToSelection (tracks[i]);
    }

    getRangeSelection (context).set (finding.range, tracks.empty() ? getTrackIDs (*song) : tracks);
    movePlayhead (*song, finding.range.getStart());
}

void dismissMixFinding (ProjectContext& context, const MixFinding& finding)
{
    if (auto* check = findMixCheck (context))
        check->dismiss (finding);
}

void restoreMixFindings (ProjectContext& context)
{
    if (auto* check = findMixCheck (context))
        check->restoreDismissed();
}
} // namespace phazite
