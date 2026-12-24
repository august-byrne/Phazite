// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RulerBars.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <limits>

namespace phazite::ui
{
namespace
{
    constexpr auto gap = (float) RulerTint::numberGap, room = (float) TimeSignatureTint::room;

    // Every bar's number, or every 2nd, 4th, ... where they would be too close to read.
    int getBarsPerNumber (double barWidth)
    {
        auto every = 1;

        while (every * barWidth < RulerTint::numberSpacing && every < (1 << 20))
            every *= 2;

        return every;
    }
} // namespace

RulerBars::RulerBars (const Shown& in)
{
    const auto& bars = in.bars;
    const auto& signatures = bars.getTimeSignatures();
    const auto hasFlags = in.hasFlags;
    const auto left = in.shown.getStart();
    const auto columnOf = [&in] (BeatPosition beat) { return in.view.beatToColumn (beat + in.origin); };
    const auto barAt = [&in, &bars] (double x) { return std::max (0, bars.getBarAt (in.view.xToBeat (x) - in.origin)); };
    const auto edge = in.view.xToBeat (left) - in.origin;
    const auto firstBarDrawn = barAt (in.columns.getStart()), lastBarDrawn = barAt (in.columns.getEnd());

    const auto firstShown = bars.findTimeSignatureAt (edge);

    for (auto index = firstShown; index < signatures.size(); ++index)
    {
        // The bars of one time signature, up to where the next one starts.
        const auto start = signatures[index].beat;
        const auto column = columnOf (start);

        if (column > in.columns.getEnd())
            break;

        const auto isLast = index + 1 >= signatures.size();
        const auto nextColumn = isLast ? std::numeric_limits<float>::max() : (float) columnOf (signatures[index + 1].beat);
        const auto firstBar = bars.getBarAt (start);
        const auto endBar = isLast ? std::numeric_limits<int>::max() : bars.getBarAt (signatures[index + 1].beat);
        const auto every = getBarsPerNumber (in.view.pixelsPerBeat * signatures[index].signature.getBarLength().inBeats());
        const auto flagWidth = hasFlags ? in.getFlagWidth (signatures[index].signature) : 0.0f;
        const auto columnOfBar = [&] (int bar) { return columnOf (bars.getBarStart (bar)); };
        auto pinnedBar = -1;

        // What is in effect at the left edge, where its start is out of view: the number of the numbered bar there, and the flag
        // after it, which the next flag pushes out; in a song without flags, the next number does.
        if (index == firstShown)
        {
            const auto barAtEdge = std::max (0, bars.getBarAt (edge));
            const auto numbered = std::max (firstBar, barAtEdge - barAtEdge % every);

            if ((float) (hasFlags ? column : columnOfBar (numbered)) < left)
            {
                const auto numberWidth = in.getNumberWidth (numbered);
                const auto width = hasFlags ? numberWidth + room + flagWidth : numberWidth;
                const auto end = hasFlags ? nextColumn - room : (float) columnOfBar (numbered + every);
                const auto x = std::min (left + gap, end - width);
                numbers.push_back ({ numbered, columnOfBar (numbered), x, true, true });
                taken.push_back ({ std::numeric_limits<float>::lowest(), x + width + (hasFlags ? room : gap) });
                pinnedBar = numbered;

                if (hasFlags)
                    flags.push_back ({ index, firstBar, column, { x + numberWidth + room, x + width }, true });
            }
        }

        // The bar a time signature starts, with its flag: after its number where there is room for both.
        if (hasFlags && (float) column >= left)
        {
            const auto x = (float) column + gap, numberWidth = in.getNumberWidth (firstBar), end = nextColumn - room;
            const auto hasNumber = x + numberWidth + room + flagWidth <= end;
            const auto flagX = hasNumber ? x + numberWidth + room : x;
            const auto flagRight = flagX + flagWidth <= end ? flagX + flagWidth : flagX;
            numbers.push_back ({ firstBar, column, x, hasNumber, false });
            flags.push_back ({ index, firstBar, column, { flagX, flagRight }, false });
            taken.push_back ({ (float) column, flagRight + room });
        }

        // And its other bars, those whose numbers have no room beside the flags without them.
        const auto from = std::max (hasFlags ? firstBar + 1 : firstBar, firstBarDrawn - firstBarDrawn % every);

        for (auto bar = from + (every - from % every) % every; bar < endBar && bar <= lastBarDrawn; bar += every)
        {
            const auto barColumn = columnOfBar (bar);
            const auto x = (float) barColumn + gap, end = x + in.getNumberWidth (bar);

            if (bar != pinnedBar && (! hasFlags || (isClear ({ (float) barColumn, end }) && end <= nextColumn)))
                numbers.push_back ({ bar, barColumn, x, true, false });
        }
    }
}

bool RulerBars::isNumbered (int bar) const
{
    const auto found = std::lower_bound (numbers.begin(), numbers.end(), bar, [] (const Number& number, int b) { return number.bar < b; });
    return found != numbers.end() && found->bar == bar;
}

bool RulerBars::isClear (juce::Range<float> label) const
{
    return std::none_of (taken.begin(), taken.end(), [label] (juce::Range<float> each) { return each.intersects (label); });
}
} // namespace phazite::ui
