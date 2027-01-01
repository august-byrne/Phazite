// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChordDetection.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace phazite
{
namespace
{
    // A tone counts as sounding from this share of the loudest one's weight: a passing sixteenth note in a bar of held notes is
    // a sixteenth of one, and a transcription's stray notes are short and quiet, while a chord's own tones are held about alike.
    constexpr double leastShare = 0.15;

    // How alike the notes and a chord must be to be called it, from 0 to 1 (1: its tones alone, each as strong as the others).
    // Three tones held against a triad that shares two of them come to 0.67, and a triad with one note beside it that isn't
    // its own to 0.87: between the two, nearer to the first, so that a melody over a chord doesn't hide it.
    constexpr double leastLikeness = 0.75;

    // What a chord gains for having its root lowest. Some chords are the same notes on two roots (Am7 and C6, Csus2 and Gsus4,
    // every augmented and diminished seventh), and only the bass tells them apart; it is less than one missing tone costs, so
    // that C/E stays C.
    constexpr double rootInBass = 0.05;

    // How much better its parts' own chords must fit them than the whole's one chord does before a bar is cut. Each part is held
    // against both, as two chords in a bar can make a third that fits the bar as a whole (C then G are Cmaj9's five notes). Two
    // triads that share two tones, C and Am, gain 0.13 over the C6 they make together; the halves of a seventh chord's arpeggio,
    // two of its notes each, gain 0.11 as triads: it lies between.
    constexpr double worthCutting = 0.12;

    // As close as two numbers of likeness are the same: the chord found first stays, triads before their relatives with more
    // notes (ChordType's order).
    constexpr double sameLikeness = 1.0e-6;

    constexpr int highestInversion = 3; // as numerals are written, "/1" to "/3" (ChordValues.h)

    struct Heard
    {
        std::array<double, 12> weights {}; // how much of each note sounds, in beats at full velocity
        int bass = 0;                      // the lowest note's
        double strongest = 0.0;

        bool sounds (int pitchClass) const { return weights[(std::size_t) pitchClass] >= leastShare * strongest; }

        // The cosine between what sounds and a chord's tones, each as strong as the others: 0 where nothing sounds.
        double getLikeness (int root, ChordType type) const
        {
            const auto intervals = getChordIntervals (type);
            auto shared = 0.0, squares = 0.0;

            for (const auto weight : weights)
                squares += weight * weight;

            for (const auto interval : intervals)
                shared += weights[(std::size_t) ((root + interval) % 12)];

            return squares > 0.0 ? shared / std::sqrt (squares * (double) intervals.size()) : 0.0;
        }
    };

    // A stretch of the song with the chord heard in it, or none, and how alike the two are.
    struct Part
    {
        BeatRange range {};
        std::optional<FoundChord> chord {};
        double likeness = 0.0;
    };

    Heard hear (const std::vector<NoteData>& notes, BeatRange range)
    {
        struct Sounding
        {
            int pitch = 0;
            double weight = 0.0;
        };

        Heard heard;
        std::vector<Sounding> sounding;

        for (const auto& note : notes)
        {
            const auto within = BeatRange (note.start, note.length).getIntersectionWith (range).getLength().inBeats();

            if (within <= 0.0 || note.muted || note.slide)
                continue;

            const auto weight = within * note.velocity / 127.0;
            heard.weights[(std::size_t) (note.pitch % 12)] += weight;
            sounding.push_back ({ note.pitch, weight });
        }

        heard.strongest = *std::max_element (heard.weights.begin(), heard.weights.end());

        // The lowest note that counts, by its own weight: not a stray low one.
        auto lowest = 128;

        for (const auto& [pitch, weight] : sounding)
            if (weight >= leastShare * heard.strongest)
                lowest = std::min (lowest, pitch);

        heard.bass = lowest < 128 ? lowest % 12 : 0;
        return heard;
    }

    Part findChord (const std::vector<NoteData>& notes, BeatRange range)
    {
        Part part { .range = range };
        const auto heard = hear (notes, range);

        if (heard.strongest <= 0.0)
            return part;

        auto best = 0.0; // the likeness of the best so far, with what its root in the bass gains it

        for (int root = 0; root < 12; ++root)
        {
            for (const auto& shape : getChordShapes())
            {
                const auto intervals = getChordIntervals (shape.type);

                // Every tone must sound but the fifth, which players leave out of all but the power chord.
                const auto whole =
                    std::all_of (intervals.begin(), intervals.end(), [&heard, &shape, root] (int interval)
                                 { return heard.sounds ((root + interval) % 12) || (interval == 7 && shape.type != ChordType::power); });
                const auto likeness = heard.getLikeness (root, shape.type);
                const auto total = likeness + (heard.bass == root ? rootInBass : 0.0);

                if (! whole || likeness < leastLikeness || total <= best + sameLikeness)
                    continue;

                auto inversion = 0;

                for (int i = 0; i < (int) intervals.size(); ++i)
                    if ((root + intervals[(std::size_t) i]) % 12 == heard.bass)
                        inversion = i <= highestInversion ? i : 0;

                best = total;
                part.likeness = likeness;
                part.chord = FoundChord { range, root, shape.type, inversion };
            }
        }

        return part;
    }

    // The chords between two of the beats' lines: one, or those of its halves (of its beats, where they don't halve) if they
    // fit clearly better.
    std::vector<Part> findParts (const std::vector<NoteData>& notes, const std::vector<BeatPosition>& lines, std::size_t first,
                                 std::size_t last)
    {
        const auto whole = findChord (notes, { lines[first], lines[last] });
        const auto beats = last - first;

        if (beats <= 1)
            return { whole };

        const auto step = beats % 2 == 0 ? beats / 2 : 1;
        std::vector<Part> parts;
        auto gained = 0.0;

        for (auto from = first; from < last; from += step)
        {
            for (const auto& part : findParts (notes, lines, from, from + step))
            {
                const auto asWhole =
                    whole.chord.has_value() ? hear (notes, part.range).getLikeness (whole.chord->root, whole.chord->type) : 0.0;
                gained += (part.likeness - asWhole) * part.range.getLength().inBeats();
                parts.push_back (part);
            }
        }

        return gained >= worthCutting * whole.range.getLength().inBeats() ? parts : std::vector<Part> { whole };
    }
} // namespace

std::vector<FoundChord> findChords (const std::vector<NoteData>& notes, BeatRange range, const Bars& bars)
{
    // A bar is heard many times over, and a long clip has thousands of each: so each bar is given the notes that sound in it
    // alone, which are those begun before its end that didn't end before it did.
    auto waiting = notes;
    std::stable_sort (waiting.begin(), waiting.end(), [] (const NoteData& a, const NoteData& b) { return a.start < b.start; });
    auto next = waiting.cbegin();
    std::vector<NoteData> sounding;

    std::vector<FoundChord> found;
    auto bar = bars.getBarAt (range.getStart());

    while (bars.getBarStart (bar) < range.getEnd() && bar < Bars::maxBars)
    {
        const auto start = BeatPosition::max (bars.getBarStart (bar), range.getStart());
        const auto end = BeatPosition::min (bars.getBarStart (bar + 1), range.getEnd());
        const auto beat = bars.getBeatLength (bars.getBarStart (bar));

        // The bar's beats, as much of it as is in the range.
        std::vector<BeatPosition> lines { start };

        for (auto line = bars.getBarStart (bar) + beat; line < end; line += beat)
            if (line > start)
                lines.push_back (line);

        if (end > start)
        {
            lines.push_back (end);
            std::erase_if (sounding, [start] (const NoteData& note) { return note.getEnd() <= start; });

            for (; next != waiting.cend() && next->start < end; ++next)
                if (next->getEnd() > start)
                    sounding.push_back (*next);

            for (const auto& part : findParts (sounding, lines, 0, lines.size() - 1))
            {
                if (! part.chord.has_value())
                    continue;

                auto& chord = *part.chord;

                if (! found.empty() && found.back().root == chord.root && found.back().type == chord.type
                    && found.back().inversion == chord.inversion && found.back().range.getEnd() == chord.range.getStart())
                    found.back().range = found.back().range.withEnd (chord.range.getEnd());
                else
                    found.push_back (chord);
            }
        }

        ++bar;
    }

    return found;
}
} // namespace phazite
