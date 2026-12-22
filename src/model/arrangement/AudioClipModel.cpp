// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioClipModel.h"
#include "internal/AudioClips.h"
#include "internal/AudioWork.h"
#include "internal/ClipRenders.h"
#include "internal/Clips.h"
#include "internal/Tracks.h"
#include "internal/Transients.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-arrangement.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    // An audio clip of the open project's song, or none.
    std::optional<ClipValue> findAudioClip (const ProjectContext& context, ClipID id)
    {
        auto* song = findSong (context);

        if (auto clip = song != nullptr ? getClipValue (*song, id) : std::nullopt; clip.has_value() && clip->isAudio())
            return clip;

        return std::nullopt;
    }

    // Whether a clip is an audio clip of the open project's song.
    bool isAudio (const ProjectContext& context, ClipID id)
    {
        auto* song = findSong (context);
        return song != nullptr && isAudioClip (*song, id);
    }

    // Whether the open project holds a track that can hold clips of either kind (not a folder or the master): a track or a
    // return, by its kind (Tracks.h: getTrackKind()).
    bool isClipTrack (const ProjectContext& context, TrackID id)
    {
        const auto* song = findSong (context);
        const auto kind = song != nullptr ? getTrackKind (*song, id) : std::nullopt;
        return kind == TrackValue::Kind::track || kind == TrackValue::Kind::returnTrack;
    }

    // A change to an audio clip, as an undo step of its own with that name.
    template <typename Change>
    void changeClip (ProjectContext& context, ClipID id, const juce::String& name, Change&& change)
    {
        if (isAudio (context, id))
        {
            auto& song = *findSong (context);
            const UndoStep step (song, name);
            change (song);
        }
    }

    //==============================================================================
    // What an audio clip played as a job started (AudioWork.h): its file, and the part of it.
    struct ClipTaken
    {
        ClipID id;
        juce::File file;
        FilePart part;
        float gain = 0.0f; // in decibels
        double fileSeconds = 0.0;
    };

    std::vector<ClipTaken> takeAudioClips (const ProjectContext& context, const std::vector<ClipID>& clips)
    {
        std::vector<ClipTaken> taken;

        for (const auto clip : clips)
        {
            const auto value = findAudioClip (context, clip);

            if (value.has_value() && std::none_of (taken.begin(), taken.end(), [clip] (const ClipTaken& each) { return each.id == clip; }))
                taken.push_back ({ clip, getClipFile (*findSong (context), clip), getFilePart (*value), value->gain,
                                   getClipFileLength (*findSong (context), clip) });
        }

        return taken;
    }

    // Whether the clips are still there and play the files they played as the job started, and the same parts of them at the
    // same gains if asIt (Normalize's: what it read was the part's peak, and it sets the gain).
    bool stillPlay (const ProjectContext& context, const std::vector<ClipTaken>& clips, bool asIt)
    {
        return std::all_of (clips.begin(), clips.end(),
                            [&context, asIt] (const ClipTaken& taken)
                            {
                                const auto value = findAudioClip (context, taken.id);

                                if (! value.has_value() || getClipFile (*findSong (context), taken.id) != taken.file)
                                    return false;

                                const auto part = getFilePart (*value);
                                return ! asIt
                                       || (juce::exactlyEqual (part.start, taken.part.start)
                                           && juce::exactlyEqual (part.end, taken.part.end)
                                           && juce::exactlyEqual (value->gain, taken.gain));
                            });
    }

    // A job's title: of its one clip by its file's name, or of its clips by their count.
    juce::String describeJob (const std::vector<ClipTaken>& clips, text::Built (*ofOne) (text::Part), text::Built (*ofMany) (text::Count))
    {
        return clips.size() == 1 ? ofOne (clips.front().file.getFileNameWithoutExtension()) : ofMany (clips.size());
    }

    // Normalize's job: each clip's peak, read in the background, then its gain, as one undo step (normalizeClips()).
    class NormalizeJob final : public AudioWork::Job
    {
    public:
        NormalizeJob (std::vector<ClipTaken> taken, juce::String name)
            : clips (std::move (taken)),
              stepName (std::move (name))
        {
        }

        juce::String getTitle() const override
        {
            return describeJob (clips, words::audioWork::normalizingClip, words::audioWork::normalizingClips);
        }

        void read (const BackgroundJobs::ShouldStop& shouldStop, std::atomic<float>& progress) override
        {
            for (size_t i = 0; i < clips.size(); ++i)
            {
                const auto share = [&progress, i, count = clips.size()] (float done) { progress = ((float) i + done) / (float) count; };
                const auto read = readPeak (clips[i].file, clips[i].part, shouldStop, share);

                if (read.stopped)
                    return;

                peaks.push_back (read.peak);
            }
        }

        void finish (ProjectContext& context) override
        {
            if (! stillPlay (context, clips, true))
            {
                reportProblem (context, words::audioWork::nothingNormalized,
                               clips.size() == 1 ? words::audioWork::clipChangedNormalizing : words::audioWork::aClipChangedNormalizing);
                return;
            }

            // A clip whose part is silent, or whose file can't be read, keeps its gain.
            auto& song = *findSong (context);
            const UndoStep step (song, stepName);

            for (size_t i = 0; i < clips.size() && i < peaks.size(); ++i)
                if (const auto peak = peaks[i]; peak.has_value() && *peak > 0.0f)
                    setClipGain (song, clips[i].id, normalizedPeak - juce::Decibels::gainToDecibels (*peak, -200.0f));
        }

    private:
        const std::vector<ClipTaken> clips;
        const juce::String stepName;
        std::vector<std::optional<float>> peaks; // as read, in the clips' order
    };

    void startNormalize (ProjectContext& context, const std::vector<ClipID>& clips, const juce::String& stepName)
    {
        if (auto taken = takeAudioClips (context, clips); ! taken.empty())
            getAudioWork (context).add (std::make_unique<NormalizeJob> (std::move (taken), stepName));
    }

    // Quantize Audio's job: the hits in each clip's file, found in the background unless they are already, then moved to the
    // grid, as one undo step.
    class QuantizeJob final : public AudioWork::Job
    {
    public:
        // What the finder knows of each clip's file already is taken here, on the message thread: the read never touches the
        // finder, which belongs to the context, as a read given up may outlive it.
        QuantizeJob (std::vector<ClipTaken> taken, Transients& transients, BeatDuration step, double share)
            : clips (std::move (taken)),
              finder (transients),
              grid (step),
              strength (share)
        {
            for (const auto& clip : clips)
                known.push_back (finder.lookUp (clip.file));
        }

        juce::String getTitle() const override
        {
            return describeJob (clips, words::audioWork::quantizingClip, words::audioWork::quantizingClips);
        }

        void read (const BackgroundJobs::ShouldStop& shouldStop, std::atomic<float>& progress) override
        {
            for (size_t i = 0; i < clips.size(); ++i)
            {
                const auto share = [&progress, i, count = clips.size()] (float done) { progress = ((float) i + done) / (float) count; };

                if (known[i].has_value())
                {
                    hits.push_back (*known[i]);
                    continue;
                }

                auto found = Transients::analyse (clips[i].file, shouldStop, share);

                if (! found.has_value())
                    return;

                hits.push_back (std::move (*found));
            }
        }

        void finish (ProjectContext& context) override
        {
            if (! stillPlay (context, clips, false) || hits.size() != clips.size())
            {
                reportProblem (context, words::audioWork::nothingQuantized,
                               clips.size() == 1 ? words::audioWork::clipChangedQuantizing : words::audioWork::aClipChangedQuantizing);
                return;
            }

            auto& song = *findSong (context);

            {
                const UndoStep step (song, words::steps::quantizeAudio);

                for (size_t i = 0; i < clips.size(); ++i)
                {
                    finder.keep (clips[i].file, hits[i]);
                    quantizeClipAudio (song, clips[i].id, hits[i], grid, strength);
                }
            }

            // A file longer than what is looked at for hits: its first minutes alone were quantized, which the user is told.
            juce::StringArray longer;

            for (const auto& clip : clips)
                if (clip.fileSeconds > Transients::longestSeconds)
                    longer.add (clip.file.getFileNameWithoutExtension());

            if (! longer.isEmpty())
                reportProblem (
                    context, words::audioWork::quantizedFirstMinutes ((int) (Transients::longestSeconds / 60.0)),
                    words::audioWork::longerThan (longer.size(), text::joinList (longer), (int) (Transients::longestSeconds / 60.0)));
        }

    private:
        const std::vector<ClipTaken> clips;
        Transients& finder; // the context's, which outlives its work
        const BeatDuration grid;
        const double strength;
        std::vector<std::optional<std::vector<double>>> known; // what the finder had found already, as it started
        std::vector<std::vector<double>> hits;                 // in the clips' order
    };
} // namespace

std::optional<AudioClipInfo> getAudioClip (const ProjectContext& context, ClipID id)
{
    const auto shown = getClip (context, id);

    if (! isAudio (context, id) || ! shown.has_value())
        return {};

    const auto& song = *findSong (context);
    AudioClipInfo info;
    info.clip = *shown;

    // The file as it was recorded, not the render that plays it stretched, pitched or reversed.
    const auto original = getClipFile (song, id);
    const auto file = getAudioFileInfo (original);
    info.fileName = original.getFileName();
    info.sampleRate = file.sampleRate;
    info.channels = file.numChannels;
    info.seconds = file.getSeconds();

    const auto audio = getAudioFileRange (song, id);
    info.content = { toBeats (song, audio.start), toBeats (song, audio.end) };

    info.gain = getClipGain (song, id);
    info.pitch = getClipPitch (song, id);
    info.reversed = isClipReversed (song, id);
    info.tempo = getClipTempo (song, id);
    info.followsTempo = info.tempo > 0.0;

    // A render not made yet is being prepared, unless it failed (ClipRenders.h).
    if (file.sampleRate <= 0.0)
    {
        info.state = AudioState::missing;
    }
    else if (const auto played = getPlayedFile (song, id); isRendered (song, id) && ! getAudioFileInfo (played).isValid())
    {
        const auto* renders = getClipRenders (context);
        info.state = renders != nullptr && renders->hasFailed (played) ? AudioState::failed : AudioState::preparing;
    }

    return info;
}

std::optional<ClipID> getAudioClipNearest (const ProjectContext& context, TrackID id, BeatPosition beat)
{
    if (! isClipTrack (context, id))
        return {};

    const auto& song = *findSong (context);
    std::optional<ClipID> nearest;
    auto nearestDistance = std::numeric_limits<double>::max();

    for (const auto& clip : getClipValues (song, id))
    {
        if (! clip.isAudio())
            continue;

        const auto range = getLiveClipRange (song, clip);
        const auto distance = range.contains (beat)
                                  ? 0.0
                                  : std::min (std::abs ((range.getStart() - beat).inBeats()), std::abs ((range.getEnd() - beat).inBeats()));

        if (distance < nearestDistance)
        {
            nearest = clip.id;
            nearestDistance = distance;
        }
    }

    return nearest;
}

std::optional<ClipType> getClipTypeToEdit (const ProjectContext& context)
{
    const auto& selection = context.getSongSelection();
    std::optional<ClipType> type;

    for (const auto clip : selection.getClips())
    {
        if (const auto info = getClip (context, clip))
        {
            if (info->kind == ClipType::midi)
                return ClipType::midi;

            type = ClipType::audio;
        }
    }

    if (type.has_value())
        return type;

    // Notes are the piano roll's (selected again, as Escape puts back what a press in the playlist changed): those still there,
    // as everything that asks whether notes are selected counts them.
    if (hasSelectedNotes (getSelection (context)))
        return ClipType::midi;

    // The lower panel's track (model/mixer/MixerModel.h: getShownChannel()): one the selection names, a track or a device's
    // channel, or the one the panel kept, or, as a project opens, the one it shows for want of one.
    if (const auto channel = getShownChannel (context); channel.has_value() && channel->isValid() && canHoldClips (context, *channel))
        return hasClips (*findSong (context), *channel, ClipValue::Kind::audio) ? ClipType::audio : ClipType::midi;

    return {};
}

bool isClipEditorAskedFor (const ProjectContext& context, ClipType type)
{
    auto audio = false; // an audio clip selected, and no MIDI clip so far

    for (const auto clip : context.getSongSelection().getClips())
    {
        if (const auto info = getClip (context, clip))
        {
            if (info->kind == ClipType::midi)
                return type == ClipType::midi;

            audio = true;
        }
    }

    return type == ClipType::audio ? audio : ! audio && hasSelectedNotes (getSelection (context));
}

bool clipEditorApplies (const ProjectContext& context)
{
    // Only tracks hold clips: not folders, returns or the master (an empty ID), but the master that shows, unchosen, for want of
    // any track (a song without tracks), whose clip editor's tab waits, empty, for the first.
    const auto shown = getShownChannel (context);

    if (! shown.has_value())
        return true;

    if (! shown->isValid())
        return ! getChosenChannel (context).has_value();

    return canHoldClips (context, *shown);
}

std::optional<ClipID> getAudioClipToEdit (const ProjectContext& context, BeatPosition beat)
{
    const auto& selection = context.getSongSelection();
    std::optional<ClipID> firstAudio;

    for (const auto clip : selection.getClips())
    {
        if (const auto info = getClip (context, clip))
        {
            if (info->kind == ClipType::midi)
                return {};

            if (! firstAudio.has_value())
                firstAudio = clip;
        }
    }

    if (firstAudio.has_value())
        return firstAudio;

    // A track selected, or a device of one: its clip at the beat, or the nearest.
    if (const auto channel = getSelectedChannel (context); channel.has_value() && channel->isValid())
        return getAudioClipNearest (context, *channel, beat);

    return {};
}

//==============================================================================
void setClipGain (ProjectContext& context, ClipID id, float decibels)
{
    if (! std::isfinite (decibels)) // typed: what is no finite number changes nothing
        return;

    changeClip (context, id, words::steps::changeClipGain, [id, decibels] (Song& song) { setClipGain (song, id, decibels); });
}

void normalizeClip (ProjectContext& context, ClipID id)
{
    startNormalize (context, { id }, words::steps::normalizeClip);
}

void normalizeClips (ProjectContext& context, const std::vector<ClipID>& clips)
{
    startNormalize (context, clips, words::steps::normalize);
}

bool isReadingAudio (const ProjectContext& context)
{
    return getAudioWork (context).isBusy();
}

void setClipPitch (ProjectContext& context, ClipID id, float semitones)
{
    changeClip (context, id, words::steps::changeClipPitch, [id, semitones] (Song& song) { setClipPitch (song, id, semitones); });
}

void setClipReversed (ProjectContext& context, ClipID id, bool reversed)
{
    changeClip (context, id, reversed ? words::steps::reverseClip : words::steps::playClipForwards,
                [id, reversed] (Song& song) { setClipReversed (song, id, reversed); });
}

void setClipFollowsTempo (ProjectContext& context, ClipID id, bool follows)
{
    changeClip (context, id, follows ? words::steps::followTempo : words::steps::stopFollowingTempo,
                [id, follows] (Song& song) { setClipFollowsTempo (song, id, follows); });
}

void setClipTempo (ProjectContext& context, ClipID id, double bpm)
{
    changeClip (context, id, words::steps::changeClipTempo, [id, bpm] (Song& song) { setClipTempo (song, id, bpm); });
}

//==============================================================================
std::vector<WarpMarker> getWarpMarkers (const ProjectContext& context, ClipID id)
{
    return isAudio (context, id) ? getWarpMarkers (*findSong (context), id) : std::vector<WarpMarker>();
}

double getAudioTimeAt (const ProjectContext& context, ClipID id, BeatPosition beat)
{
    return isAudio (context, id) ? getFileTimeAt (*findSong (context), id, beat) : 0.0;
}

std::optional<ClipWaveformInfo> getClipWaveformInfo (const ProjectContext& context, ClipID id)
{
    if (! isAudio (context, id))
        return {};

    const auto& song = *findSong (context);
    ClipWaveformInfo info;
    info.file = getClipFile (song, id);
    info.beats = getClipRange (song, id);
    info.reversed = isClipReversed (song, id);
    info.gain = getClipGain (song, id);
    info.fileTimeAt = getFileTimesOf (song, id);

    for (const auto& marker : getWarpMarkers (song, id))
        info.warpBeats.push_back (marker.beat);

    // A tempo's curve between a step (1, it holds) and a jump (-1, at once) ramps or bends to the next.
    if (! followsTempoChanges (song, id))
    {
        const auto changes = getTempoChanges (song);

        for (size_t i = 0; i < changes.size(); ++i)
        {
            info.tempoChanges.push_back (changes[i].beat);

            if (const auto curve = changes[i].curve; i + 1 < changes.size() && curve > -1.0f && curve < 1.0f)
                info.tempoRamps.push_back ({ changes[i].beat, changes[i + 1].beat });
        }
    }

    return info;
}

double getMostSamplesPerBeat (const ProjectContext& context, ClipID id)
{
    const auto clip = getAudioClip (context, id);
    const auto waveform = getClipWaveformInfo (context, id);

    if (! clip.has_value() || ! waveform.has_value() || clip->sampleRate <= 0.0 || waveform->fileTimeAt == nullptr)
        return 0.0;

    // The file's time goes evenly along the beats between its warp markers and the song's changes of tempo, and along a ramp
    // or a bend from one tempo to the next it goes faster or slower all the way: fastest at one of the ends of each stretch
    // between them, where the file's time it goes through in a moment is taken.
    constexpr double moment = 1.0e-4; // beats
    const auto& content = clip->content;
    std::vector<BeatPosition> beats { content.getStart(), content.getEnd() };
    const auto add = [&beats, &content] (BeatPosition beat)
    {
        if (beat > content.getStart() && beat < content.getEnd())
            beats.push_back (beat);
    };

    for (const auto beat : waveform->warpBeats)
        add (beat);

    for (const auto beat : waveform->tempoChanges)
        add (beat);

    for (const auto& ramp : waveform->tempoRamps)
    {
        add (ramp.getStart());
        add (ramp.getEnd());
    }

    std::sort (beats.begin(), beats.end());
    auto most = 0.0;
    const auto& timeAt = waveform->fileTimeAt;

    for (size_t i = 0; i + 1 < beats.size(); ++i)
    {
        const auto from = beats[i], to = beats[i + 1];

        if (const auto length = (to - from).inBeats(); length > 1.0e-9)
        {
            const auto step = BeatDuration::fromBeats (std::min (moment, length / 2.0));
            const auto atStart = std::abs (timeAt (from + step) - timeAt (from)), atEnd = std::abs (timeAt (to) - timeAt (to - step));
            most = std::max (most, std::max (atStart, atEnd) / step.inBeats());
        }
    }

    return most * clip->sampleRate;
}

bool addWarpMarker (ProjectContext& context, ClipID id, double time)
{
    auto* song = findSong (context);

    // None where it can't be, so that no empty step is left.
    if (! isAudio (context, id) || time < 0.0 || time > getClipFileLength (*song, id))
        return false;

    for (const auto& marker : getWarpMarkers (*song, id))
        if (std::abs (marker.time - time) < minWarpGap)
            return false;

    auto added = false;
    changeClip (context, id, words::steps::addWarpMarker,
                [id, time, &added] (Song& changed) { added = addWarpMarker (changed, id, time); });
    return added;
}

void moveWarpMarker (ProjectContext& context, ClipID id, double time, BeatPosition beat)
{
    changeClip (context, id, words::steps::moveWarpMarker, [id, time, beat] (Song& song) { moveWarpMarker (song, id, time, beat); });
}

void removeWarpMarker (ProjectContext& context, ClipID id, double time)
{
    changeClip (context, id, words::steps::deleteWarpMarker, [id, time] (Song& song) { removeWarpMarker (song, id, time); });
}

void removeWarpMarkers (ProjectContext& context, ClipID id)
{
    if (! getWarpMarkers (context, id).empty())
        changeClip (context, id, words::steps::deleteWarpMarkers, [id] (Song& song) { removeWarpMarkers (song, id); });
}

std::optional<std::vector<WarpMarker>> getTransients (const ProjectContext& context, ClipID id)
{
    if (! isAudio (context, id))
        return std::vector<WarpMarker>();

    const auto& song = *findSong (context);
    const auto hits = getTransientFinder (context).find (getClipFile (song, id));

    if (! hits.has_value())
        return std::nullopt;

    std::vector<WarpMarker> shown;
    const auto beats = getBeatsOfFileTimes (song, id, *hits);

    for (size_t i = 0; i < hits->size(); ++i)
        shown.push_back ({ (*hits)[i], beats[i] });

    return shown;
}

void quantizeAudio (ProjectContext& context, const std::vector<ClipID>& clips, BeatDuration grid, double strength)
{
    if (! canQuantizeAudio (context, clips) || grid.inBeats() <= 0.0)
        return;

    // Each clip's hits, found in the background if they haven't been (known bug 123), then its step.
    if (auto taken = takeAudioClips (context, clips); ! taken.empty())
        getAudioWork (context).add (std::make_unique<QuantizeJob> (std::move (taken), getTransientFinder (context), grid, strength));
}

bool canQuantizeAudio (const ProjectContext& context, const std::vector<ClipID>& clips)
{
    auto* song = findSong (context);
    return song != nullptr && hasAudioClips (*song, clips);
}

ClipRenderProgress getClipRenderProgress (const ProjectContext& context)
{
    if (const auto* renders = getClipRenders (context))
    {
        const auto progress = renders->getProgress();
        return { progress.renders, progress.done };
    }

    return {};
}

std::map<ClipID, double> getClipsBeingRendered (const ProjectContext& context)
{
    std::map<ClipID, double> clips;
    const auto* renders = getClipRenders (context);
    auto* song = findSong (context);

    if (renders == nullptr || song == nullptr || renders->getProgress().renders == 0)
        return clips;

    for (const auto clip : getAudioClips (*song))
        if (isRendered (*song, clip))
            if (const auto progress = renders->getProgressOf (getPlayedFile (*song, clip)))
                clips[clip] = *progress;

    return clips;
}

std::vector<ClipID> getClipsWhoseRenderFailed (const ProjectContext& context)
{
    // As the renders keep the answer, found again only as what failed or the clips change, not each time it is asked.
    const auto* renders = getClipRenders (context);
    return renders != nullptr ? renders->getFailedClips() : std::vector<ClipID>();
}

namespace
{

    text::Text getUndoName (ClipProperty property)
    {
        switch (property)
        {
            case ClipProperty::start:
                return words::steps::moveClips;
            case ClipProperty::length:
                return words::steps::changeClipLength;
            case ClipProperty::gain:
                return words::steps::changeClipGain;
            case ClipProperty::fadeIn:
                return words::steps::changeFadeIn;
            case ClipProperty::fadeOut:
                return words::steps::changeFadeOut;
            case ClipProperty::pitch:
            default:
                return words::steps::changeClipPitch;
        }
    }

    // A clip's value of a property, or nothing for one it doesn't have (a MIDI clip's gain, pitch and fades).
    std::optional<double> getProperty (const ProjectContext& context, const ClipInfo& clip, ClipProperty property)
    {
        if (property == ClipProperty::start)
            return clip.range.getStart().inBeats();

        if (property == ClipProperty::length)
            return clip.range.getLength().inBeats();

        const auto audio = getAudioClip (context, clip.id);

        if (! audio.has_value())
            return {};

        if (property == ClipProperty::fadeIn || property == ClipProperty::fadeOut)
            return getClipFadeSeconds (context, clip.id, property == ClipProperty::fadeIn);

        return property == ClipProperty::gain ? audio->gain : audio->pitch;
    }

    // Each clip that has the property given the value worked out for it from its own and the earliest start, as one step.
    void setEachClip (ProjectContext& context, const std::vector<ClipID>& ids, ClipProperty property,
                      const std::function<double (double earliest, double own)>& valueOf)
    {
        auto* song = findSong (context);
        std::vector<std::pair<ClipInfo, double>> clips;
        auto earliest = std::numeric_limits<double>::max();

        for (const auto id : ids)
        {
            if (const auto clip = getClip (context, id))
            {
                if (const auto own = getProperty (context, *clip, property))
                {
                    clips.emplace_back (*clip, *own);
                    earliest = std::min (earliest, clip->range.getStart().inBeats());
                }
            }
        }

        if (song == nullptr || clips.empty())
            return;

        const UndoStep step (*song, getUndoName (property));

        for (const auto& [clip, own] : clips)
        {
            const auto value = valueOf (earliest, own);

            switch (property)
            {
                case ClipProperty::start:
                    moveClip (context, clip.id, BeatPosition::fromBeats (std::max (0.0, value)), clip.track);
                    break;
                case ClipProperty::length:
                    trimClipEnd (context, clip.id, clip.range.getStart() + BeatDuration::fromBeats (value)); // as short as a trim makes it
                    break;
                case ClipProperty::gain:
                    setClipGain (context, clip.id, (float) value);
                    break;
                case ClipProperty::pitch:
                    setClipPitch (context, clip.id, (float) value);
                    break;
                case ClipProperty::fadeIn:
                case ClipProperty::fadeOut:
                    setClipFade (*song, clip.id, property == ClipProperty::fadeIn, std::max (0.0, value)); // no longer than the clip
                    break;
            }
        }
    }
} // namespace

void changeClips (ProjectContext& context, const std::vector<ClipID>& ids, ClipProperty property, double amount)
{
    if (! std::isfinite (amount)) // typed: what is no finite number changes nothing (known bug 148)
        return;

    // Moved together, as far as the earliest can go.
    setEachClip (context, ids, property, [property, amount] (double earliest, double own)
                 { return own + (property == ClipProperty::start ? std::max (-earliest, amount) : amount); });
}

void setClipsTo (ProjectContext& context, const std::vector<ClipID>& ids, ClipProperty property, double value)
{
    if (! std::isfinite (value)) // typed: what is no finite number changes nothing (known bug 148)
        return;

    setEachClip (context, ids, property, [property, value] (double earliest, double own)
                 { return property == ClipProperty::start ? own + value - earliest : value; });
}
} // namespace phazite
