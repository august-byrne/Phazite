// SPDX-License-Identifier: AGPL-3.0-or-later
// What is being recorded, on each track it records onto, as it comes in (player/transport/RecordingModel.h:
// getRecordingsInProgress()), as Ableton Live draws a clip growing while it records: a clip in the track's colour with its
// edge in the danger colour, from where recording started (round a looped range, where this time round began) to the
// playhead's line, an input's waveform drawn as it comes in and the notes as they are played; and round a looped range
// that recording started before, once it has gone round, what was played before the range beside it, which grows no more.
// When recording stops, the clips the take made take their place.
#include "PlaylistParts.h"

#include <algorithm>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist;

namespace
{
    // An input's waveform while it records, as the playlist's clips draw theirs (ClipWaveform.h): the loudest sample of what
    // has come in under each column, from the middle out, over the beats the clip that draws it shows.
    class RecordingWaveform final : public ClipWaveform
    {
    public:
        RecordingWaveform (ProjectContext& c, TrackID t, const ClipComponent& shownBy)
            : context (c),
              track (t),
              clip (shownBy)
        {
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> area, int width) override
        {
            const auto range = clip.getInfo().range;
            const auto painted = area.getIntersection (g.getClipBounds());

            if (painted.isEmpty() || width <= 0 || range.isEmpty())
                return;

            const auto start = range.getStart().inBeats(), length = range.getLength().inBeats();
            const auto beatAt = [start, length, width] (int x) { return BeatPosition::fromBeats (start + length * x / width); };
            const auto levels =
                getRecordingLevels (context, track, BeatRange (beatAt (painted.getX()), beatAt (painted.getRight())), painted.getWidth());
            const auto middle = (float) area.getCentreY(), half = (float) area.getHeight() * 0.5f;

            for (int i = 0; i < painted.getWidth(); ++i)
                if (const auto height = std::min (1.0f, levels[(size_t) i]) * half; height > 0.0f)
                    g.fillRect ((float) (painted.getX() + i), middle - height, 1.0f, std::max (1.0f, 2.0f * height));
        }

        void paintSpan (juce::Graphics&, juce::Rectangle<int>, BeatRange) override {} // the audio clip editor shows no recording

    private:
        ProjectContext& context;
        const TrackID track;
        const ClipComponent& clip;
    };

    // The same recording, as it grows: on the same track, from the same place (a take waiting for a drag's end shows beside
    // the one recording after it on the same track, from where that one started).
    bool isSame (const RecordingInProgress& a, const RecordingInProgress& b)
    {
        return a.track == b.track && a.source == b.source && a.beforeLoop == b.beforeLoop && a.range.getStart() == b.range.getStart();
    }
} // namespace

void Playlist::showRecordings()
{
    // Asked at every tick: cheap while nothing records (the session has no take).
    auto recordings = context.hasProject() ? getRecordingsInProgress (context) : std::vector<RecordingInProgress>();

    if (recordings.empty() && shownRecordings.empty())
        return;

    // Those no longer recorded go: once recording stops, the clips the take made show in their place.
    std::erase_if (shownRecordings,
                   [&recordings] (const ShownRecording& shown)
                   {
                       return std::none_of (recordings.begin(), recordings.end(), [&shown] (const RecordingInProgress& recording)
                                            { return isSame (recording, shown.recording); });
                   });

    for (auto& recording : recordings)
    {
        auto found = std::find_if (shownRecordings.begin(), shownRecordings.end(),
                                   [&recording] (const ShownRecording& shown) { return isSame (shown.recording, recording); });

        if (found == shownRecordings.end())
        {
            auto& added = shownRecordings.emplace_back();
            added.clip = std::make_unique<ClipComponent> (context, ClipID());

            if (recording.source == RecordSource::input)
            {
                added.waveform = std::make_unique<RecordingWaveform> (context, recording.track, *added.clip);
                added.clip->showWaveform (added.waveform.get());
            }

            found = std::prev (shownRecordings.end());
        }

        auto& shown = *found;
        shown.recording = std::move (recording);

        ClipInfo info;
        info.track = shown.recording.track;
        info.kind = shown.recording.source == RecordSource::input ? ClipType::audio : ClipType::midi;
        info.name = words::clipComponent::labels::recording;
        info.range = shown.recording.range;

        auto& clip = *shown.clip;
        clip.showRecording (shown.recording.take);
        clip.showClip (info);

        if (info.kind == ClipType::midi)
            clip.showNotes (shown.recording.notes);

        showLookOf (clip);
    }

    layOutRecordings();
}

void Playlist::layOutRecordings()
{
    // Its end at the playhead's line while that is just past what has come in, or behind it: the line is what the eye
    // follows, and an input comes in a few milliseconds after it is heard. What was played before a looped range is whole.
    const auto playheadBeat = getShownPlayheadBeat();
    const auto& timeline = getView();
    const auto reach = BeatDuration::fromBeats (RecordingTint::reach / std::max (1.0e-6, timeline.pixelsPerBeat));

    for (auto& shown : shownRecordings)
    {
        auto& clip = *shown.clip;
        const auto row = getRowOf (shown.recording.track);

        if (row < 0)
        {
            clip.setVisible (false); // in a collapsed folder
            continue;
        }

        auto recorded = shown.recording.range;
        const auto grows = ! shown.recording.beforeLoop && playheadBeat > recorded.getStart() && playheadBeat < recorded.getEnd() + reach;

        if (grows)
            recorded = BeatRange (recorded.getStart(), playheadBeat);

        // Its end where the playhead's line is, between pixels, while it grows with it (ClipComponent::showRecordingEnd());
        // otherwise in its beat's column, as a clip's.
        const auto left = timeline.beatToColumn (recorded.getStart());
        const auto end = grows ? timeline.beatToX (recorded.getEnd()) : (double) timeline.beatToColumn (recorded.getEnd());
        const auto right = std::max (left + 2, (int) std::ceil (end));

        // What it shows, over the beats of its columns, which stay the same as it grows by parts of a pixel: an input's
        // levels under each column, as the song's pixels hold them, and the notes' places. Over the beats it had recorded,
        // each column held a little more of the song at each frame, and the waveform's peaks went from one column to the next.
        if (const BeatRange columns (timeline.xToBeat (left), timeline.xToBeat (right)); columns != clip.getInfo().range)
        {
            auto info = clip.getInfo();
            info.range = columns;
            clip.showClip (info);
        }

        clip.showRecordingEnd (grows ? std::optional<float> ((float) (end - left)) : std::nullopt);

        // Over the clips already there, all of the row's height, as a clip that overlaps none has it.
        const auto& r = rows[(size_t) row];
        auto& layer = r.track.pinned ? pinnedClips : scrollingClips;
        const juce::Rectangle<int> bounds (left, getRowTop (r), right - left, std::max (1, r.height - 1));

        if (clip.getParentComponent() != &layer)
            layer.addAndMakeVisible (clip);

        clip.setVisible (bounds.intersects (layer.getBounds()));
        clip.setBounds (bounds - layer.getPosition());
        clip.toFront (false);
    }
}

void Playlist::playheadShown()
{
    if (! shownRecordings.empty())
        layOutRecordings();
}
} // namespace phazite::ui
