// SPDX-License-Identifier: AGPL-3.0-or-later
// What a ruler (TimelineEditor.h: TimelineRuler) shows of the song's bars at a zoom, worked out without drawing: which bars
// have their numbers, as far apart as they need to be to read; and, in a song of more than one time signature, a flag for each
// ("3/4") after the number of the bar it starts, which shows wherever there is room for it, the numbers beside it giving way.
// What is in effect at the left edge stays in view there while its start isn't: the number of the bar under the edge, and its
// flag after it, which the next one pushes out.
#pragma once

#include "TimelineView.h"
#include "model/transport/TempoValues.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <vector>

namespace phazite::ui
{
class RulerBars
{
public:
    // A ruler's bars counted from an origin in the song (TimelineGrid::getBars()), as a view shows them between two columns,
    // with how wide a bar's number and a time signature's flag are drawn. What is kept in view is in shown, the part of the
    // ruler its window shows, which stays put while the view glides.
    struct Shown
    {
        const Bars& bars;
        BeatDuration origin;
        const TimelineView& view;
        juce::Range<float> shown;
        juce::Range<int> columns; // the numbers in these alone: what is being painted
        bool hasFlags;            // the song has more than one time signature
        std::function<float (int bar)> getNumberWidth;
        std::function<float (TimeSignature)> getFlagWidth;
    };

    explicit RulerBars (const Shown&);

    // A bar with its number: a tick down the ruler at its column, and its number right of it. Bars from 0.
    struct Number
    {
        int bar = 0, column = 0;
        float x = 0.0f;
        bool hasRoom = true; // else its tick alone, where a time signature's flag starts
        bool pinned = false; // kept in view at the left
    };

    // A time signature's flag, after the number of the bar it starts.
    struct Flag
    {
        size_t index = 0;        // its time signature's place among the bars'
        int bar = 0, column = 0; // where it starts in the ruler
        juce::Range<float> x;    // empty where there is no room for it: a mark at its column says that one starts there
        bool pinned = false;     // kept in view at the left, its start out of view
    };

    const std::vector<Number>& getNumbers() const noexcept { return numbers; } // from left to right, the pinned one first
    const std::vector<Flag>& getFlags() const noexcept { return flags; }       // likewise

    bool isNumbered (int bar) const; // whether its tick is a numbered bar's

    // Whether a label there would be clear of the flags and their numbers, and of what is kept at the left (the beats' labels,
    // zoomed in).
    bool isClear (juce::Range<float>) const;

private:
    std::vector<Number> numbers;
    std::vector<Flag> flags;
    std::vector<juce::Range<float>> taken; // by the flags with their numbers, and what is pinned
};
} // namespace phazite::ui
