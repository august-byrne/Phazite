// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HeardNotes.h"
#include "devices/synth/Synth.h"
#include "internal/AudioClips.h"
#include "internal/Clips.h"
#include "internal/Tracks.h"
#include "model/chords/ChordDetection.h"
#include "model/chords/internal/Chords.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-arrangement.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    constexpr double bendRange = 2.0;                            // semitones either way (HeardNotes.h)
    constexpr int bendMiddle = 8192, highestBend = 16383;        // the wheel's values, as MIDI has them
    constexpr double semitone = (double) bendMiddle / bendRange; // of the wheel's values

    // Where the clip's sound is in the song: a time in it to a beat.
    class ClipTimes
    {
    public:
        ClipTimes (const Song& song, BeatRange clipRange)
            : range (clipRange),
              map (getTempoMap (song)),
              start (map.toSamples (range.getStart().inBeats())) // at one sample a second: in seconds
        {
        }

        BeatPosition toBeat (double seconds) const { return BeatPosition::fromBeats (map.toBeats (start + seconds)); }

        // A note as the song holds it; none that starts outside the clip.
        std::optional<NoteData> toNote (const HeardNote& heard) const
        {
            // One heard a hair before the clip's start is its first.
            const auto from = BeatPosition::max (toBeat (heard.start), range.getStart());
            const auto to = BeatPosition::min (toBeat (heard.end), range.getEnd());

            if (from >= range.getEnd() || to <= range.getStart() || ! juce::isPositiveAndBelow (heard.pitch, 128))
                return std::nullopt;

            NoteData note;
            note.pitch = heard.pitch;
            note.start = from;
            note.length = BeatDuration::max (to - from, getMinimumNoteLength());
            note.velocity = juce::jlimit (1, 127, juce::roundToInt (heard.loudness * 127.0f));
            return note;
        }

        const BeatRange range;

    private:
        const engine::TempoMap map;
        const double start;
    };

    std::vector<NoteData> toNotes (const ClipTimes& times, const std::vector<HeardNote>& heard)
    {
        std::vector<NoteData> notes;

        for (const auto& each : heard)
            if (const auto note = times.toNote (each))
                notes.push_back (*note);

        return notes;
    }

    int toWheel (float semitones)
    {
        return juce::jlimit (0, highestBend, bendMiddle + juce::roundToInt ((double) semitones * semitone));
    }

    // The wheel's values that bend the notes: each bent one's along it, and the middle as the next one that isn't bent starts.
    std::vector<ControlPoint> makeBends (const ClipTimes& times, std::vector<HeardNote> heard, ClipID clip)
    {
        std::stable_sort (heard.begin(), heard.end(), [] (const HeardNote& a, const HeardNote& b) { return a.start < b.start; });
        std::vector<ControlPoint> points;

        for (const auto& note : heard)
        {
            if (note.bend.empty())
            {
                if (! points.empty() && points.back().value != bendMiddle)
                    points.push_back ({ clip, times.toBeat (note.start), bendMiddle, 0 });

                continue;
            }

            const auto steps = note.bend.size() - 1;

            for (std::size_t i = 0; i < note.bend.size(); ++i)
            {
                const auto along = steps > 0 ? (double) i / (double) steps : 0.0;
                points.push_back ({ clip, times.toBeat (note.start + along * (note.end - note.start)), toWheel (note.bend[i]), 0 });
            }
        }

        return points;
    }
} // namespace

ClipID addHeardNotes (ProjectContext& context, ClipID audio, const std::vector<HeardNote>& heard)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isAudioClip (*song, audio))
        return {};

    const ClipTimes times (*song, getClipRange (*song, audio));
    const auto notes = toNotes (times, heard);

    if (notes.empty())
        return {};

    const auto name = getClipName (*song, audio);
    const UndoStep step (*song, words::steps::convertToMidi);
    const auto track = insertTrack (*song, getClipTrack (*song, audio), nullptr);

    if (! track.isValid())
        return {};

    setTrackName (*song, track, words::names::convertedTrack (name));
    setInstrument (*song, track, makeOwnDevice (*song, devices::Synth::typeID));
    const auto clip = insertMidiClip (*song, track, times.range, &getSelection (context), name);
    setClipNotes (*song, clip, notes);

    if (const auto bends = makeBends (times, heard, clip); ! bends.empty())
        setControlValues (*song, clip, makeControlLane (ControlKind::pitchWheel, 0, 1), times.range, bends);

    return clip;
}

int putHeardChords (ProjectContext& context, ClipID audio, const std::vector<HeardNote>& heard)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isAudioClip (*song, audio))
        return 0;

    const ClipTimes times (*song, getClipRange (*song, audio));
    const auto chords = findChords (toNotes (times, heard), times.range, getBars (*song));

    if (chords.empty())
        return 0;

    const UndoStep step (*song, words::steps::detectChords);
    clearLaneRange (*song, times.range);

    for (const auto& chord : chords)
        putLaneChord (*song, chord.range,
                      toNumeral (chord.root, chord.type, chord.inversion, getLaneKeyAt (*song, chord.range.getStart())));

    return (int) chords.size();
}
} // namespace phazite
