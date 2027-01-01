// SPDX-License-Identifier: AGPL-3.0-or-later
// Ported from Basic Pitch, basic_pitch/note_creation.py and basic_pitch/constants.py (Copyright 2022 Spotify AB, Apache-2.0),
// changed: written in C++ for Phazite, and the search for what sounds loudest sorted once (findLeftOver()). Each function says
// which of theirs it is.
#include "BasicPitchNotes.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    // constants.py's and note_creation.py's.
    constexpr double sampleRate = 22050.0;              // AUDIO_SAMPLE_RATE
    constexpr int frameHop = 256;                       // FFT_HOP
    constexpr int windowSamples = 22050 * 2 - frameHop; // AUDIO_N_SAMPLES
    constexpr int windowFrames = 172;                   // ANNOT_N_FRAMES
    constexpr double alignmentOffset = 0.0018;          // MAGIC_ALIGNMENT_OFFSET
    constexpr int lowestPitch = 21;                     // MIDI_OFFSET
    constexpr int pitchesPerSemitone = 3;               // CONTOURS_BINS_PER_SEMITONE
    constexpr int quietFramesEndNote = 11;              // energy_tol
    constexpr int onsetFramesApart = 2;                 // get_infered_onsets()'s n_diff
    constexpr int bendReach = 25;                       // get_pitch_bends()'s n_bins_tolerance
    constexpr double bendWidth = 5.0;                   // the standard deviation of its Gaussian
    constexpr int notesWide = NoteActivations::notesWide, pitchesWide = NoteActivations::pitchesWide;

    std::size_t at (int frame, int note)
    {
        return (std::size_t) frame * (std::size_t) notesWide + (std::size_t) note;
    }

    // A note by the frames it sounds in: from the first up to the last, which isn't its own any more.
    struct FrameNote
    {
        int first = 0, last = 0;
        int note = 0; // from the lowest, 0
        float amplitude = 0.0f;
        std::vector<int> bend {}; // for each frame, in thirds of a semitone
    };

    // get_infered_onsets(): a note also starts where how surely it sounds rises at once, over one frame and over two; those rises
    // on the onsets' own scale, and the greater of the two.
    std::vector<float> addRises (const NoteActivations& heard)
    {
        auto onsets = heard.onsets;
        std::vector<float> rises (heard.notes.size(), 0.0f);
        auto steepest = 0.0f;

        for (int frame = onsetFramesApart; frame < heard.frames; ++frame)
        {
            for (int note = 0; note < notesWide; ++note)
            {
                const auto now = heard.notes[at (frame, note)];
                auto rise = now - heard.notes[at (frame - 1, note)];

                for (int before = 2; before <= onsetFramesApart; ++before)
                    rise = std::min (rise, now - heard.notes[at (frame - before, note)]);

                rises[at (frame, note)] = std::max (0.0f, rise);
                steepest = std::max (steepest, rise);
            }
        }

        // Nothing rises in silence, which theirs divides by.
        if (onsets.empty() || steepest <= 0.0f)
            return onsets;

        const auto surest = *std::max_element (onsets.begin(), onsets.end());

        for (std::size_t i = 0; i < onsets.size(); ++i)
            onsets[i] = std::max (onsets[i], surest * rises[i] / steepest);

        return onsets;
    }

    // The mean of how surely a note sounds, from one frame up to another: output_to_notes_polyphonic()'s amplitude.
    float getAmplitude (const NoteActivations& heard, int note, int first, int last)
    {
        auto sum = 0.0;

        for (int frame = first; frame < last; ++frame)
            sum += (double) heard.notes[at (frame, note)];

        return (float) (sum / std::max (1, last - first));
    }

    // Takes a note's sound out of what is left in a frame, with its neighbours a semitone either way, which sound with it.
    void takeOut (std::vector<float>& left, int frame, int note)
    {
        for (int each = std::max (0, note - 1); each <= std::min (notesWide - 1, note + 1); ++each)
            left[at (frame, each)] = 0.0f;
    }

    // output_to_notes_polyphonic()'s first part: from each start, latest first, a note until it has been quiet for eleven frames.
    void findFromStarts (const NoteActivations& heard, const NoteFinding& finding, int shortest, std::vector<float>& left,
                         std::vector<FrameNote>& found, const std::function<bool()>& stops)
    {
        const auto onsets = addRises (heard);

        for (int start = heard.frames - 2; start >= 1; --start)
        {
            if (stops())
                return;

            for (int note = notesWide - 1; note >= 0; --note)
            {
                // A peak: surer than the frame before it and the one after (scipy's argrelmax(), whose edges are never one).
                const auto sure = onsets[at (start, note)];

                if ((double) sure < finding.onsetThreshold || sure <= onsets[at (start - 1, note)] || sure <= onsets[at (start + 1, note)])
                    continue;

                auto end = start + 1;
                auto quiet = 0;

                for (; end < heard.frames - 1 && quiet < quietFramesEndNote; ++end)
                    quiet = (double) left[at (end, note)] < finding.soundThreshold ? quiet + 1 : 0;

                end -= quiet;

                if (end - start <= shortest)
                    continue;

                for (int frame = start; frame < end; ++frame)
                    takeOut (left, frame, note);

                found.push_back ({ start, end, note, getAmplitude (heard, note, start, end) });
            }
        }
    }

    // Its second part, "the melodia trick": what still sounds surely, though no start was heard, surest first, is a note from
    // where it has been quiet before to where it is quiet after. Theirs looks for the surest of all that is left again for each;
    // as what is left only ever goes, it is sorted once here, which gives the same notes: the earliest of two as sure.
    void findLeftOver (const NoteActivations& heard, const NoteFinding& finding, int shortest, std::vector<float>& left,
                       std::vector<FrameNote>& found, const std::function<bool()>& stops)
    {
        std::vector<std::pair<float, std::size_t>> surest;

        for (std::size_t i = 0; i < left.size(); ++i)
            if ((double) left[i] > finding.soundThreshold)
                surest.emplace_back (left[i], i);

        std::sort (surest.begin(), surest.end(),
                   [] (const auto& a, const auto& b) { return a.first > b.first || (! (a.first < b.first) && a.second < b.second); });

        auto looked = 0;

        for (const auto& [sure, place] : surest)
        {
            if ((++looked & 1023) == 0 && stops())
                return;

            if (left[place] <= 0.0f)
                continue; // taken by a note before

            const auto middle = (int) (place / (std::size_t) notesWide), note = (int) (place % (std::size_t) notesWide);
            left[place] = 0.0f;

            // Forwards, then backwards, from the middle: how many frames of it, until eleven quiet ones, all taken out as it goes.
            auto end = middle + 1;
            auto quiet = 0;

            for (; end < heard.frames - 1 && quiet < quietFramesEndNote; ++end)
            {
                quiet = (double) left[at (end, note)] < finding.soundThreshold ? quiet + 1 : 0;
                takeOut (left, end, note);
            }

            end -= 1 + quiet;
            auto start = middle - 1;
            quiet = 0;

            for (; start > 0 && quiet < quietFramesEndNote; --start)
            {
                quiet = (double) left[at (start, note)] < finding.soundThreshold ? quiet + 1 : 0;
                takeOut (left, start, note);
            }

            start += 1 + quiet;

            if (end - start > shortest)
                found.push_back ({ start, end, note, getAmplitude (heard, note, start, end) });
        }
    }

    // get_pitch_bends(): for each frame, the surest pitch near the note's, those farther from it counting for less.
    void findBend (const NoteActivations& heard, FrameNote& found)
    {
        const auto centre = found.note * pitchesPerSemitone; // midi_pitch_to_contour_bin(): both count from the lowest A
        const auto lowest = std::max (0, centre - bendReach), highest = std::min (pitchesWide - 1, centre + bendReach);

        for (int frame = found.first; frame < found.last; ++frame)
        {
            const auto row = (std::size_t) frame * (std::size_t) pitchesWide;
            auto best = centre; // where nothing sounds at all, which theirs takes for the lowest pitch in reach
            auto bestSure = 0.0;

            for (int pitch = lowest; pitch <= highest; ++pitch)
            {
                const auto away = (double) (pitch - centre) / bendWidth;
                const auto sure = (double) heard.contours[row + (std::size_t) pitch] * std::exp (-0.5 * away * away);

                if (sure > bestSure)
                {
                    best = pitch;
                    bestSure = sure;
                }
            }

            found.bend.push_back (best - centre);
        }
    }

    // drop_overlapping_pitch_bends(): MIDI bends every note of a channel at once, so notes that sound together get none.
    void dropSharedBends (std::vector<HeardNote>& notes)
    {
        for (std::size_t i = 0; i + 1 < notes.size(); ++i)
        {
            for (auto j = i + 1; j < notes.size() && notes[j].start < notes[i].end; ++j)
            {
                notes[i].bend.clear();
                notes[j].bend.clear();
            }
        }
    }
} // namespace

// model_frames_to_time(): each window's 172 frames last a little longer than its samples, which is taken off again for each
// window before the frame.
double getFrameTime (int frame)
{
    constexpr auto hop = (double) frameHop / sampleRate;
    constexpr auto offset = hop * (windowFrames - (double) windowSamples / frameHop) + alignmentOffset;
    return frame * hop - offset * (frame / windowFrames);
}

// model_output_to_notes().
std::vector<HeardNote> makeNotes (const NoteActivations& heard, const NoteFinding& finding, const std::function<bool()>& shouldStop)
{
    if (heard.frames < 3 || ! heard.isWhole())
        return {};

    // As inference.py's predict() makes frames of them.
    const auto shortest = juce::roundToInt (finding.shortestMilliseconds / 1000.0 * (sampleRate / frameHop));
    const std::function<bool()> stops = [&shouldStop] { return shouldStop != nullptr && shouldStop(); };
    auto left = heard.notes; // what no note was made of yet
    std::vector<FrameNote> found;
    findFromStarts (heard, finding, shortest, left, found, stops);
    findLeftOver (heard, finding, shortest, left, found, stops);

    if (stops())
        return {};

    std::vector<HeardNote> notes;
    notes.reserve (found.size());

    for (auto& each : found)
    {
        if (finding.bends)
            findBend (heard, each);

        HeardNote note;
        note.start = getFrameTime (each.first);
        note.end = getFrameTime (each.last);
        note.pitch = each.note + lowestPitch;
        note.loudness = each.amplitude;

        for (const auto thirds : each.bend)
            note.bend.push_back ((float) thirds / (float) pitchesPerSemitone);

        notes.push_back (std::move (note));
    }

    std::sort (notes.begin(), notes.end(),
               [] (const HeardNote& a, const HeardNote& b) { return a.start < b.start || (! (b.start < a.start) && a.pitch < b.pitch); });

    if (finding.bends)
        dropSharedBends (notes);

    return notes;
}
} // namespace phazite
