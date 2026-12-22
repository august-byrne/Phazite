// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceGraph.h"
#include "devices/dsp/MultimodeFilter.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/TypedField.h"
#include "ui/components/ValueText.h"
#include "ui/components/WheelLatch.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <tuple>
#include <utility>

namespace phazite::ui::graph
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

float FrequencyAxis::xFor (double frequency) const
{
    const auto proportion = std::log (std::max (frequency, 1.0) / low) / std::log (high / low);
    return area.getX() + (float) proportion * area.getWidth();
}

double FrequencyAxis::frequencyAt (float x) const
{
    const auto proportion = (double) ((x - area.getX()) / std::max (1.0f, area.getWidth()));
    return low * std::pow (high / low, proportion);
}

float LevelAxis::yFor (float decibels) const
{
    return area.getBottom() - (decibels - low) / (high - low) * area.getHeight();
}

float LevelAxis::levelAt (float y) const
{
    return low + (area.getBottom() - y) / std::max (1.0f, area.getHeight()) * (high - low);
}

//==============================================================================
void paintBackground (juce::Graphics& g, const Palette& p, Look look, juce::Rectangle<float> area)
{
    g.setColour (p.background);
    g.fillRoundedRectangle (area, getShapeCorner (look, cornerRadius));
}

namespace
{
    constexpr float numberInset = 2.0f; // a number from its line, and a frequency's from the graph's bottom

    juce::Font getNumberFont()
    {
        return juce::Font (juce::FontOptions (TextSize::small));
    }

    // The frequencies a graph numbers, in the order they are placed: the decades (the first three), then 50, 500 and 5k, then
    // 200 and 2k.
    constexpr double numberedFrequencies[] = { 100.0, 1000.0, 10000.0, 50.0, 500.0, 5000.0, 200.0, 2000.0 };
    constexpr size_t numDecades = 3;

    // "50", "1k": bare, as the EQ writes them.
    juce::String formatAxisFrequency (double hertz)
    {
        if (hertz >= 1000.0)
            return units::kilohertzShort (juce::roundToInt (hertz / 1000.0));

        return juce::String (juce::roundToInt (hertz));
    }

    // "+12", "0", "-24".
    juce::String formatAxisLevel (float decibels)
    {
        const auto whole = juce::roundToInt (decibels);
        return whole > 0 ? juce::String (units::raised (whole)) : juce::String (whole);
    }

    void paintLevelLine (juce::Graphics& g, const Palette& p, const LevelAxis& axis, float level)
    {
        g.setColour (p.text.withAlpha (juce::approximatelyEqual (level, 0.0f) ? GraphTint::zeroLine : GraphTint::grid));
        g.drawHorizontalLine (juce::roundToInt (axis.yFor (level)), axis.area.getX(), axis.area.getRight());
    }

    // A number on a patch of the graph's ground, over what the graph fills there (paintLabels()), in the font set: a gap wider than
    // the number at either side, with a mark's corners, so that it reads as a label and not as a hole cut in the fill.
    void paintNumber (juce::Graphics& g, const Palette& p, const PlacedText& number)
    {
        g.setColour (p.background);
        g.fillRoundedRectangle (number.box.expanded (numberInset, 0.0f), GraphTint::markCorner);
        g.setColour (p.textMuted);
        g.drawText (number.text, number.box, juce::Justification::centredLeft, false);
    }

    // Each of a frequency graph's levels (getLevelSteps()), from the bottom up, without making a list: a paint calls it.
    template <typename Function>
    void forEachLevelStep (const LevelAxis& axis, float step, Function&& function)
    {
        for (auto at = (int) std::ceil (axis.low / step); (float) at * step <= axis.high; ++at)
            if (const auto level = (float) at * step; (level > axis.low && level < axis.high) || at == 0)
                function (level);
    }
} // namespace

void paintFrequencyGrid (juce::Graphics& g, const Palette& p, const FrequencyAxis& axis)
{
    const auto& area = axis.area;

    for (double decade = 10.0; decade < axis.high; decade *= 10.0)
    {
        for (int step = 1; step < 10; ++step)
        {
            const auto frequency = decade * step;

            if (frequency <= axis.low || frequency >= axis.high)
                continue;

            const auto x = axis.xFor (frequency);
            g.setColour (p.text.withAlpha (step == 1 ? GraphTint::grid * 2.0f : GraphTint::grid));
            g.drawVerticalLine (juce::roundToInt (x), area.getY(), area.getBottom());
        }
    }
}

juce::Rectangle<float> getFrequencyNumbersRow (const FrequencyAxis& axis)
{
    return axis.area.withTop (axis.area.getBottom() - TextSize::small - numberInset).withHeight (TextSize::small);
}

juce::Rectangle<float> getReadoutRow (juce::Rectangle<float> area)
{
    return area.reduced ((float) Space::xs).withHeight (TextSize::small);
}

std::vector<float> getLevelSteps (const LevelAxis& axis, float step)
{
    std::vector<float> levels;
    forEachLevelStep (axis, step, [&levels] (float level) { levels.push_back (level); });
    return levels;
}

float getLevelLineStep (const LevelAxis& axis, float step)
{
    // A number's height, its gap from its line, the most it rises over the frequencies' row (its gap again), and the line above,
    // a pixel tall, which may round half a pixel down.
    const auto needed = getNumberFont().getHeight() + 2.0f * numberInset + 1.5f;
    const auto range = axis.high - axis.low;
    auto lineStep = step;

    // Twice as far apart until a number fits, or until no more than 0 and one other level could have a line.
    while (lineStep > 0.0f && lineStep < range && axis.area.getHeight() * lineStep / range < needed)
        lineStep *= 2.0f;

    return lineStep;
}

void paintLevelLines (juce::Graphics& g, const Palette& p, const LevelAxis& axis, float step, bool withZero)
{
    forEachLevelStep (axis, getLevelLineStep (axis, step),
                      [&] (float level)
                      {
                          if (withZero || ! juce::approximatelyEqual (level, 0.0f))
                              paintLevelLine (g, p, axis, level);
                      });
}

void paintZeroLine (juce::Graphics& g, const Palette& p, const LevelAxis& axis)
{
    if (axis.low <= 0.0f && axis.high >= 0.0f)
        paintLevelLine (g, p, axis, 0.0f);
}

std::vector<PlacedText> placeAxisLabels (const FrequencyAxis& frequencies, const LevelAxis& levels, float step,
                                         juce::Rectangle<float> within)
{
    const auto font = getNumberFont();
    std::vector<PlacedText> placed;

    // Each number where it would stand, in its axis's order, and whether it is placed yet.
    struct Number
    {
        juce::String text;
        juce::Point<float> at;
        bool decade = false;
        bool placed = false;
    };

    // The frequencies along the bottom, right of their lines.
    const auto row = getFrequencyNumbersRow (frequencies);
    std::vector<Number> hertz;

    for (size_t index = 0; index < std::size (numberedFrequencies); ++index)
        if (const auto frequency = numberedFrequencies[index]; frequency > frequencies.low && frequency < frequencies.high)
            hertz.push_back ({ .text = formatAxisFrequency (frequency),
                               .at = { frequencies.xFor (frequency) + numberInset, row.getY() },
                               .decade = index < numDecades });

    // The levels up the left, each just above its line: 0, then the multiples of twice the step, then the rest, each group nearer
    // 0 first, a gain before a cut as far; at the step the lines go at.
    const auto lineStep = getLevelLineStep (levels, step);
    auto steps = getLevelSteps (levels, lineStep);
    const auto rank = [lineStep] (float level)
    {
        const auto group = juce::approximatelyEqual (level, 0.0f)                                     ? 0
                           : juce::approximatelyEqual (std::remainder (level, 2.0f * lineStep), 0.0f) ? 1
                                                                                                      : 2;
        return std::tuple (group, std::abs (level), level < 0.0f);
    };
    std::stable_sort (steps.begin(), steps.end(), [&rank] (float a, float b) { return rank (a) < rank (b); });
    std::vector<Number> decibels;

    // The frequencies inside the area, left of "Hz" where it shows; the levels inside it, over the frequencies' row.
    auto alongBottom = within;
    const auto upLeft = within.withBottom (std::max (within.getY(), row.getY()));

    // Each level's number just above its line, rising at most its gap from the line (numberInset) where that clears the
    // frequencies' row: still by its line, the next a step away.
    for (const auto level : steps)
    {
        auto top = levels.yFor (level) - numberInset - font.getHeight();

        if (const auto over = top + font.getHeight() - upLeft.getBottom(); over > 0.0f && over <= numberInset)
            top -= over;

        decibels.push_back ({ .text = formatAxisLevel (level), .at = { within.getX() + (float) Space::xs, top } });
    }

    // Each on its line or row, or nowhere: placed, none moves up, which would name another line.
    const auto place = [&placed, &font] (const juce::String& text, juce::Point<float> at, juce::Rectangle<float> area)
    { return placeLabel (placed, font, text, at, area, MoveBack::acrossOnly); };

    const auto placeNumber = [&place] (Number& number, juce::Rectangle<float> area)
    {
        if (! number.placed)
            number.placed = place (number.text, number.at, area);

        return number.placed;
    };

    // "Hz" at the frequencies' row's right end, past 10k, which moves back inside left of it rather than give way; with the
    // first of the frequencies that fits beside it, or taken back where none does.
    const juce::String hertzUnit (units::axis::hertz);
    const auto hertzWidth = std::ceil (juce::GlyphArrangement::getStringWidth (font, hertzUnit)) + 1.0f;
    const auto hertzX = std::min (within.getRight(), frequencies.area.getRight()) - (float) Space::xs - hertzWidth;
    const auto leftOfHertz = within.withRight (std::max (within.getX(), hertzX - (float) Space::xs));

    if (place (hertzUnit, { hertzX, row.getY() }, within))
    {
        if (std::any_of (hertz.begin(), hertz.end(), [&] (Number& number) { return placeNumber (number, leftOfHertz); }))
            alongBottom = leftOfHertz;
        else
            placed.pop_back();
    }

    // Then 0 (first of the levels), the decades, and the levels.
    if (! decibels.empty() && juce::approximatelyEqual (steps.front(), 0.0f))
        placeNumber (decibels.front(), upLeft);

    for (auto& number : hertz)
        if (number.decade)
            placeNumber (number, alongBottom);

    for (auto& number : decibels)
        placeNumber (number, upLeft);

    // "dB" after the top level's number placed, on its row ("+12 dB"), a space from it: at the column's top, taking no row of
    // its own from the numbers; after the next one down where it doesn't fit there, and nowhere without a number.
    auto shown = placed;
    std::sort (shown.begin(), shown.end(), [] (const PlacedText& a, const PlacedText& b) { return a.box.getY() < b.box.getY(); });
    const juce::String decibelsUnit (units::axis::decibels);

    for (const auto& label : shown)
        if (std::any_of (decibels.begin(), decibels.end(),
                         [&label] (const Number& number) { return number.placed && number.text == label.text; })
            && place (decibelsUnit, { label.box.getRight() + (float) Space::xs + 1.0f, label.box.getY() }, upLeft))
            break;

    // Then 50, 500 and 5k, then 200 and 2k (in the frequencies' order).
    for (auto& number : hertz)
        placeNumber (number, alongBottom);

    return placed;
}

void AxisLabels::placeAxisLabels (const FrequencyAxis& frequencies, const LevelAxis& levels, float step, juce::Rectangle<float> area,
                                  juce::Rectangle<float> taken)
{
    takenTop = taken;
    numberedLevels = levels;
    numberedStep = getLevelLineStep (levels, step);
    axisLabels = graph::placeAxisLabels (frequencies, levels, step,
                                         taken.isEmpty() ? area : area.withTop (std::max (area.getY(), taken.getBottom())));
}

bool AxisLabels::paintsBeside (const PlacedText& label, juce::Rectangle<float> shownOver)
{
    return shownOver.isEmpty() || ! label.box.intersects (shownOver.expanded ((float) Space::xs));
}

void AxisLabels::paintAxisLabels (juce::Graphics& g, const Palette& p, juce::Rectangle<float> shownOver) const
{
    g.setFont (getNumberFont());

    for (const auto& label : axisLabels)
        if (paintsBeside (label, shownOver))
            paintNumber (g, p, label);
}

void paintLevelGrid (juce::Graphics& g, const Palette& p, const LevelAxis& axis, float step)
{
    for (auto level = std::ceil (axis.low / step) * step; level <= axis.high; level += step)
        paintLevelLine (g, p, axis, level);
}

void paintLevelNumbers (juce::Graphics& g, const Palette& p, const LevelAxis& axis, float step)
{
    const auto& area = axis.area;
    const auto font = getNumberFont();
    g.setFont (font);

    // Each just above its line, at the left edge, where that is inside the graph.
    for (auto level = std::ceil (axis.low / step) * step; level <= axis.high; level += step)
    {
        const auto y = axis.yFor (level);

        if (y - TextSize::small <= area.getY() || y >= area.getBottom() - numberInset)
            continue;

        const juce::String text (juce::roundToInt (level));
        const auto width = std::ceil (juce::GlyphArrangement::getStringWidth (font, text)) + 1.0f;
        paintNumber (g, p, { text, { area.getX() + numberInset, y - TextSize::small, width, TextSize::small } });
    }
}

juce::Path makeCurve (juce::Rectangle<float> area, const std::function<float (float)>& yAt, float step)
{
    juce::Path curve;

    for (auto x = area.getX(); x <= area.getRight() + step * 0.5f; x += step)
    {
        const auto shownX = std::min (x, area.getRight());
        const juce::Point<float> point { shownX, juce::jlimit (area.getY(), area.getBottom(), yAt (shownX)) };

        // Not Path::isEmpty(), which holds while a path has nothing but its start, so that every point began a path of its own.
        if (juce::exactlyEqual (x, area.getX()))
            curve.startNewSubPath (point);
        else
            curve.lineTo (point);
    }

    return curve;
}

juce::Rectangle<float> getFoldBand (const FrequencyAxis& axis, double fold)
{
    if (fold <= 0.0 || fold >= axis.high)
        return {};

    return axis.area.withLeft (std::max (axis.area.getX(), axis.xFor (fold)));
}

juce::Point<float> placeOnCurve (juce::Rectangle<float> area, float x, float curveY, float radius)
{
    const auto top = area.getY() + radius, bottom = std::max (top, area.getBottom() - radius);
    return { x, juce::jlimit (top, bottom, std::isfinite (curveY) ? curveY : bottom) };
}

std::optional<juce::Rectangle<float>> getFoldWordsBox (const FrequencyAxis& axis, double fold, const std::vector<PlacedText>& labels)
{
    const auto band = getFoldBand (axis, fold);
    const auto font = getNumberFont();
    const auto width = std::ceil (juce::GlyphArrangement::getStringWidth (font, juce::String (words::deviceGraph::foldsBack))) + 1.0f;
    const auto row = getFrequencyNumbersRow (axis).translated (0.0f, -(TextSize::small + numberInset));
    const auto box = row.withLeft (band.getRight() - (float) Space::xs - width).withWidth (width);

    if (band.isEmpty() || box.getX() < band.getX() + (float) Space::xs || row.getY() <= band.getY())
        return std::nullopt;

    for (const auto& label : labels)
        if (label.box.intersects (box))
            return std::nullopt;

    return box;
}

void paintFoldBand (juce::Graphics& g, const Palette& p, const FrequencyAxis& axis, double fold, juce::Colour tint,
                    const std::vector<PlacedText>& labels)
{
    const auto band = getFoldBand (axis, fold);

    if (band.isEmpty())
        return;

    g.setColour (tint.withAlpha (GraphTint::foldWash));
    g.fillRect (band);

    // Lines slanting back toward the cutoff, from the band's foot up to its left: what is above folds back below.
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (band.toNearestInt());
        g.setColour (tint.withAlpha (GraphTint::foldHatch));

        for (auto x = band.getX(); x < band.getRight() + band.getHeight(); x += GraphTint::foldHatchStep)
            g.drawLine (x, band.getBottom(), x - band.getHeight(), band.getY(), GraphTint::guideWidth);
    }

    // Its edge, at the cutoff; and what it is, along its foot over the frequencies' numbers, where the band holds the words.
    g.setColour (tint.withAlpha (GraphTint::marker));
    g.drawVerticalLine (juce::roundToInt (band.getX()), band.getY(), band.getBottom());

    if (const auto box = getFoldWordsBox (axis, fold, labels))
    {
        g.setColour (p.textMuted);
        g.setFont (getNumberFont());
        g.drawText (juce::String (words::deviceGraph::foldsBack), *box, juce::Justification::centredLeft, false);
    }
}

namespace
{
    // A filter's response as a small curve in a box: a high-pass's rise from the bottom to a flat top, a low-pass's fall, a
    // band-pass's peak, a notch's dip; a comb's teeth (Comb + its peaks, Comb - its notches), a vowel's three formants, a
    // phaser's three notches, wider apart up the range, and Sample & Hold's steps.
    enum class ResponseIcon
    {
        highPass,
        lowPass,
        notch,
        bandPass,
        combPlus,
        combMinus,
        vowel,
        phaser,
        sampleAndHold
    };

    juce::Path makeResponseIcon (ResponseIcon icon, juce::Rectangle<float> box)
    {
        const auto l = box.getX(), w = box.getWidth(), mid = box.getCentreY(), bottom = box.getBottom(), top = box.getY();
        const auto flat = top + 0.25f * box.getHeight(); // a notch's level either side of its dip
        juce::Path path;

        // A shape that repeats or wanders, as a level from 0 (the box's bottom) to 1 (its top) along it, from 0 to 1 across.
        const auto sampled = [&box] (const std::function<float (float along)>& levelAt)
        {
            return makeCurve (
                box, [&box, &levelAt] (float x)
                { return box.getBottom() - levelAt ((x - box.getX()) / std::max (1.0f, box.getWidth())) * box.getHeight(); }, 0.5f);
        };

        switch (icon)
        {
            case ResponseIcon::highPass:
                path.startNewSubPath (l, bottom);
                path.quadraticTo (l + 0.3f * w, mid, l + 0.55f * w, mid);
                path.lineTo (l + w, mid);
                break;
            case ResponseIcon::lowPass:
                path.startNewSubPath (l, mid);
                path.lineTo (l + 0.45f * w, mid);
                path.quadraticTo (l + 0.7f * w, mid, l + w, bottom);
                break;
            case ResponseIcon::notch:
                path.startNewSubPath (l, flat);
                path.lineTo (l + 0.35f * w, flat);
                path.cubicTo (l + 0.47f * w, flat, l + 0.47f * w, bottom, l + 0.5f * w, bottom);
                path.cubicTo (l + 0.53f * w, bottom, l + 0.53f * w, flat, l + 0.65f * w, flat);
                path.lineTo (l + w, flat);
                break;
            case ResponseIcon::bandPass:
                path.startNewSubPath (l, bottom);
                path.cubicTo (l + 0.3f * w, bottom, l + 0.4f * w, top, l + 0.5f * w, top);
                path.cubicTo (l + 0.6f * w, top, l + 0.7f * w, bottom, l + w, bottom);
                break;
            case ResponseIcon::combPlus:
                path = sampled (
                    [] (float along)
                    { return 0.15f + 0.85f * std::pow (0.5f + 0.5f * std::cos (juce::MathConstants<float>::twoPi * 3.5f * along), 6.0f); });
                break;
            case ResponseIcon::combMinus:
                path = sampled (
                    [] (float along)
                    { return 0.85f - 0.85f * std::pow (0.5f + 0.5f * std::cos (juce::MathConstants<float>::twoPi * 3.5f * along), 6.0f); });
                break;
            case ResponseIcon::vowel:
                path = sampled (
                    [] (float along)
                    {
                        const auto formant = [along] (float at, float height)
                        { return height * std::exp (-std::pow ((along - at) / 0.07f, 2.0f)); };
                        return 0.05f + formant (0.18f, 0.95f) + formant (0.5f, 0.7f) + formant (0.8f, 0.45f);
                    });
                break;
            case ResponseIcon::phaser:
                path = sampled (
                    [] (float along)
                    {
                        // Three notches, each wider apart than the last, as a phaser's are along a scale of octaves.
                        const auto notch = [along] (float at, float width) { return std::exp (-std::pow ((along - at) / width, 2.0f)); };
                        return 0.75f - 0.7f * std::max ({ notch (0.15f, 0.06f), notch (0.45f, 0.08f), notch (0.85f, 0.1f) });
                    });
                break;
            case ResponseIcon::sampleAndHold:
            {
                // A held level at each step, as a sound held at a lower rate is.
                constexpr float levels[] = { 0.35f, 0.75f, 0.5f, 0.9f, 0.2f, 0.6f };
                constexpr int steps = (int) std::size (levels);
                const auto stepWidth = w / (float) steps;
                path.startNewSubPath (l, bottom - levels[0] * box.getHeight());

                for (int step = 0; step < steps; ++step)
                {
                    const auto y = bottom - levels[step] * box.getHeight();
                    path.lineTo (l + (float) step * stepWidth, y);
                    path.lineTo (l + (float) (step + 1) * stepWidth, y);
                }

                break;
            }
        }

        return path;
    }
} // namespace

juce::Path makeFilterTypePicture (int type, juce::Rectangle<float> box)
{
    using Icon = ResponseIcon;
    static constexpr Icon icons[] { Icon::lowPass,   Icon::highPass, Icon::bandPass, Icon::notch,        Icon::combPlus,
                                    Icon::combMinus, Icon::vowel,    Icon::phaser,   Icon::sampleAndHold };
    static_assert (std::size (icons) == std::size (devices::dsp::filterModeIDs));
    return makeResponseIcon (icons[(size_t) juce::jlimit (0, (int) std::size (icons) - 1, type)], box);
}

void paintReadout (juce::Graphics& g, const Palette& p, juce::Rectangle<float> area, const juce::String& text, juce::Justification where)
{
    if (text.isEmpty())
        return;

    g.setColour (p.textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (text, area.reduced ((float) Space::xs), where, true);
}

void paintReadouts (juce::Graphics& g, const Palette& p, juce::Rectangle<float> area, const juce::String& left, const juce::String& right)
{
    const juce::Font font { juce::FontOptions (TextSize::small) };
    const auto both =
        juce::GlyphArrangement::getStringWidth (font, left) + juce::GlyphArrangement::getStringWidth (font, right) + (float) Space::m;
    paintReadout (g, p, area, left, juce::Justification::topLeft);

    if (left.isEmpty() || both <= area.reduced ((float) Space::xs).getWidth())
        paintReadout (g, p, area, right, juce::Justification::topRight);
}

bool placeLabel (std::vector<PlacedText>& placed, const juce::Font& font, const juce::String& text, juce::Point<float> topLeft,
                 juce::Rectangle<float> within, MoveBack moveBack)
{
    auto box = juce::Rectangle<float> (topLeft.x, topLeft.y, std::ceil (juce::GlyphArrangement::getStringWidth (font, text)) + 1.0f,
                                       font.getHeight());

    // One that runs past the right edge, or past the bottom where it may move up, moves back inside, as near its place as it
    // fits (the top decade's number, 10k, whose line is near the right edge); one that doesn't fit even so is refused.
    box.setPosition (std::min (box.getX(), within.getRight() - box.getWidth()),
                     moveBack == MoveBack::acrossAndUp ? std::min (box.getY(), within.getBottom() - box.getHeight()) : box.getY());

    if (! within.contains (box))
        return false;

    for (const auto& other : placed)
        if (other.box.expanded ((float) Space::xs).intersects (box))
            return false;

    placed.push_back ({ text, box });
    return true;
}

void paintLabels (juce::Graphics& g, const Palette& p, const std::vector<PlacedText>& labels)
{
    g.setFont (getNumberFont());

    for (const auto& label : labels)
        paintNumber (g, p, label);
}

juce::String describeValue (const ParameterHandle& parameter, float value)
{
    if (const auto info = parameter.getInfo())
        return formatParameterValue (*info, value);

    return parameter.getText (value);
}

juce::String formatFrequency (double hertz)
{
    if (hertz >= 1000.0)
        return units::kilohertz (
            juce::String (hertz / 1000.0, hertz >= 10000.0 ? 1 : 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));

    return units::hertz (juce::roundToInt (hertz));
}

juce::String formatDecibels (float decibels)
{
    const auto rounded = std::abs (decibels) < 10.0f ? juce::String (decibels, 1) : juce::String (juce::roundToInt (decibels));
    return units::decibels ((decibels > 0.0f ? "+" : "") + rounded);
}

//==============================================================================
SpectrumTrace::SpectrumTrace()
    : lefts (8192),
      rights (8192),
      ways (8192)
{
}

void SpectrumTrace::setSampleRate (double newRate)
{
    sampleRate = newRate;
    left.setSampleRate (newRate);
    right.setSampleRate (newRate);

    if (middle != nullptr)
    {
        middle->setSampleRate (newRate);
        side->setSampleRate (newRate);
    }
}

void SpectrumTrace::analyze (bool middleAndSide)
{
    if (middleAndSide == middleAndSideShown)
        return;

    middleAndSideShown = middleAndSide;

    if (! middleAndSide)
        return;

    // From silence: what they heard before they stopped is long gone by.
    if (middle == nullptr)
    {
        middle = std::make_unique<devices::Spectrum>();
        side = std::make_unique<devices::Spectrum>();
    }

    for (auto* each : { middle.get(), side.get() })
    {
        each->setSampleRate (sampleRate);
        each->clear();
    }
}

void SpectrumTrace::add (int numPulled)
{
    left.add (lefts.data(), numPulled);
    right.add (rights.data(), numPulled);

    if (! middleAndSideShown)
        return;

    for (const auto& [shown, sign] : { std::pair { middle.get(), 1.0f }, std::pair { side.get(), -1.0f } })
    {
        for (int i = 0; i < numPulled; ++i)
            ways[(size_t) i] = 0.5f * (lefts[(size_t) i] + sign * rights[(size_t) i]);

        shown->add (ways.data(), numPulled);
    }
}

void SpectrumTrace::clear()
{
    left.clear();
    right.clear();

    if (middle != nullptr)
    {
        middle->clear();
        side->clear();
    }
}

void SpectrumTrace::pull (devices::StereoTap& tap)
{
    tap.setListening (true);

    for (int n; (n = tap.pull (lefts.data(), rights.data(), (int) lefts.size())) > 0;)
        add (n);
}

void SpectrumTrace::pull (devices::SampleTap& tap)
{
    tap.setListening (true);

    for (int n; (n = tap.pull (lefts.data(), rights.data(), (int) lefts.size())) > 0;)
        add (n);
}

bool SpectrumTrace::update()
{
    const auto fall = fallPerSecond / (float) DisplayTicker::ticksPerSecond;
    auto moved = left.update (fall);
    moved = right.update (fall) || moved;

    if (middleAndSideShown)
    {
        moved = middle->update (fall) || moved;
        moved = side->update (fall) || moved;
    }

    return moved;
}

float SpectrumTrace::getRawLevelOver (double from, double to, Channels channels) const
{
    switch (channels)
    {
        case Channels::left:
            return left.getLevelOver (from, to);
        case Channels::right:
            return right.getLevelOver (from, to);
        case Channels::middle:
            return middleAndSideShown ? middle->getLevelOver (from, to) : devices::Spectrum::floorDecibels;
        case Channels::side:
            return middleAndSideShown ? side->getLevelOver (from, to) : devices::Spectrum::floorDecibels;
        case Channels::louder:
            break;
    }

    return std::max (left.getLevelOver (from, to), right.getLevelOver (from, to));
}

float SpectrumTrace::getLevelAt (double frequency, Channels channels) const
{
    const auto at = [frequency] (const devices::Spectrum& spectrum) { return spectrum.getLevelAt (frequency); };
    float level = devices::Spectrum::floorDecibels;

    switch (channels)
    {
        case Channels::left:
            level = at (left);
            break;
        case Channels::right:
            level = at (right);
            break;
        case Channels::middle:
            level = middleAndSideShown ? at (*middle) : level;
            break;
        case Channels::side:
            level = middleAndSideShown ? at (*side) : level;
            break;
        case Channels::louder:
            level = std::max (at (left), at (right));
            break;
    }

    return level + tiltPerOctave * (float) std::log2 (frequency / 1000.0);
}

float SpectrumTrace::getLevelOver (double from, double to, Channels channels) const
{
    return getRawLevelOver (from, to, channels) + tiltPerOctave * (float) std::log2 (std::sqrt (from * to) / 1000.0);
}

void SpectrumTrace::paint (juce::Graphics& g, const FrequencyAxis& frequencies, const LevelAxis& levels, juce::Colour fill,
                           juce::Colour line, Channels channels) const
{
    const auto& area = frequencies.area;
    constexpr float step = 2.0f; // pixels between the curve's points, each the loudest of the frequencies around it
    const auto curve = makeCurve (
        area,
        [&] (float x)
        {
            return levels.yFor (
                getLevelOver (frequencies.frequencyAt (x - 0.5f * step), frequencies.frequencyAt (x + 0.5f * step), channels));
        },
        step);

    auto filled = curve;
    filled.lineTo (area.getBottomRight());
    filled.lineTo (area.getBottomLeft());
    filled.closeSubPath();

    g.setColour (fill);
    g.fillPath (filled);
    g.setColour (line);
    g.strokePath (curve, juce::PathStrokeType (1.0f));
}

//==============================================================================
LevelHistory::LevelHistory (int length, float initialValue)
    : values ((size_t) std::max (2, length), initialValue),
      times (values.size(), 0.0)
{
}

void LevelHistory::push (float value)
{
    push (value, 0.0);
}

void LevelHistory::push (float value, double milliseconds)
{
    values[(size_t) next] = value;
    times[(size_t) next] = milliseconds;
    next = (next + 1) % (int) values.size();
}

float LevelHistory::get (int index) const noexcept
{
    return values[(size_t) ((next + index) % (int) values.size())];
}

double LevelHistory::getTime (int index) const noexcept
{
    return times[(size_t) ((next + index) % (int) values.size())];
}

int LevelHistory::findAt (double milliseconds) const noexcept
{
    // From the newest back, to the oldest reading taken at the moment or after it whose one before was taken before it.
    auto found = -1;

    for (int index = size() - 1; index >= 0; --index)
    {
        const auto time = getTime (index);

        if (time <= 0.0)
            break;

        if (time < milliseconds)
            return found;

        found = index;
    }

    // The oldest with a time covers its own moment alone: what came before it isn't known.
    return found >= 0 && getTime (found) <= milliseconds ? found : -1;
}

void LevelHistory::clear (float value)
{
    std::fill (values.begin(), values.end(), value);
    std::fill (times.begin(), times.end(), 0.0);
    next = 0;
}

void LevelHistory::appendTo (std::vector<float>& numbers) const
{
    numbers.insert (numbers.end(), values.begin() + next, values.end());
    numbers.insert (numbers.end(), values.begin(), values.begin() + next);
}

juce::Path LevelHistory::makeLine (juce::Rectangle<float> area, const std::function<float (float)>& yFor) const
{
    juce::Path line;
    const auto step = area.getWidth() / (float) (size() - 1);

    for (int i = 0; i < size(); ++i)
    {
        const juce::Point<float> point { area.getX() + (float) i * step, juce::jlimit (area.getY(), area.getBottom(), yFor (get (i))) };

        if (i == 0)
            line.startNewSubPath (point);
        else
            line.lineTo (point);
    }

    return line;
}

juce::Path LevelHistory::makeArea (juce::Rectangle<float> area, const std::function<float (float)>& yFor, float baseY) const
{
    auto shape = makeLine (area, yFor);
    shape.lineTo (area.getRight(), baseY);
    shape.lineTo (area.getX(), baseY);
    shape.closeSubPath();
    return shape;
}

//==============================================================================
namespace
{
    // Every graph's drag, for HandleDrag::findOf(). Message thread.
    std::vector<HandleDrag*>& getDrags()
    {
        static std::vector<HandleDrag*> all;
        return all;
    }

    // Each once, in order.
    void addOnce (std::vector<ParameterHandle*>& to, ParameterHandle* parameter)
    {
        if (parameter != nullptr && std::find (to.begin(), to.end(), parameter) == to.end())
            to.push_back (parameter);
    }

    // What a handle's menu and readout show: what a drag of it moves, what the wheel turns there, and the others it names.
    std::vector<ParameterHandle*> getShown (const Handle& handle)
    {
        auto shown = handle.parameters;
        addOnce (shown, handle.wheel);

        for (auto* parameter : handle.alsoShown)
            addOnce (shown, parameter);

        return shown;
    }

    // What a double-click on it puts back: what a drag of it moves, and the others it names.
    std::vector<ParameterHandle*> getReverted (const Handle& handle)
    {
        auto reverted = handle.parameters;

        for (auto* parameter : handle.alsoReverted)
            addOnce (reverted, parameter);

        return reverted;
    }

    // The words a name begins with up to its last one ("Band 4 " of "Band 4 Frequency"), for describe() to say once.
    juce::String getLeadingWords (const juce::String& name)
    {
        return name.containsChar (' ') ? name.upToLastOccurrenceOf (" ", true, false) : juce::String();
    }
} // namespace

std::optional<float> Handle::getDistance (juce::Point<float> place) const
{
    if (within.has_value() && ! within->contains (place))
        return std::nullopt;

    auto distance = 0.0f;

    switch (shape)
    {
        case Shape::point:
            distance = place.getDistanceFrom (at);
            break;

        case Shape::verticalLine:
            distance = std::abs (place.x - at.x);
            break;

        case Shape::horizontalLine:
            distance = std::abs (place.y - at.y);
            break;

        case Shape::area:
            if (place.x < across.getStart() || place.x > across.getEnd() || place.y < up.getStart() || place.y > up.getEnd())
                return std::nullopt;

            break;
    }

    if (distance > reach)
        return std::nullopt;

    return distance;
}

int findHandleIn (const std::vector<Handle>& handles, juce::Point<float> place)
{
    auto found = -1, foundRank = 0;
    auto nearest = 0.0f;

    for (int i = 0; i < (int) handles.size(); ++i)
    {
        const auto& handle = handles[(size_t) i];

        if (const auto distance = handle.getDistance (place))
        {
            if (found < 0 || handle.rank > foundRank || (handle.rank == foundRank && *distance <= nearest))
            {
                found = i;
                foundRank = handle.rank;
                nearest = *distance;
            }
        }
    }

    return found;
}

float justAfter (float value)
{
    return std::nextafter (value, std::numeric_limits<float>::max());
}

float justBefore (float value)
{
    return std::nextafter (value, std::numeric_limits<float>::lowest());
}

juce::String describe (const std::vector<ParameterHandle*>& parameters)
{
    std::vector<const ParameterHandle*> shown;

    for (const auto* parameter : parameters)
        if (parameter != nullptr && parameter->isValid())
            shown.push_back (parameter);

    if (shown.empty())
        return {};

    auto common = shown.size() > 1 ? getLeadingWords (shown.front()->getName()) : juce::String();

    for (const auto* parameter : shown)
        if (common.isNotEmpty() && ! parameter->getName().startsWith (common))
            common = {};

    juce::StringArray parts;

    if (common.isNotEmpty())
        parts.add (common.trimEnd());

    for (const auto* parameter : shown)
        parts.add (words::deviceGraph::labelledValue (parameter->getName().substring (common.length()),
                                                      describeValue (*parameter, parameter->getBaseValue())));

    return parts.joinIntoString ("  ");
}

float getFineFactor (const juce::ModifierKeys& mods)
{
    return mods.isShiftDown() ? fineDragFactor : 1.0f;
}

//==============================================================================
HandleDrag::HandleDrag (juce::Component& g)
    : graph (g)
{
    // A click on the graph leaves the keys where they were: else JUCE gives them to the first control beside it that takes
    // them (Component::grabKeyboardFocus() from a click on a component that doesn't), a knob or a button, which took them
    // from the drum sampler's pads, say.
    graph.setMouseClickGrabsKeyboardFocus (false);

    // After the graph, which takes its presses and drags first: the double-click, the right-click and the pointer's place.
    graph.addMouseListener (this, false);
    graph.addComponentListener (this);
    getDrags().push_back (this);
}

HandleDrag::~HandleDrag()
{
    std::erase (getDrags(), this);
    graph.removeComponentListener (this);
    graph.removeMouseListener (this);

    valueField = nullptr; // a field left open goes without setting what it says

    // A drag in progress is the handles' to end: each ends its gesture as it goes, keeping it. The graph's wheels go first
    // (they are declared after it).
    listen (false);
}

HandleDrag* HandleDrag::findOf (const juce::Component& g)
{
    for (auto* drag : getDrags())
        if (&drag->graph == &g)
            return drag;

    return nullptr;
}

juce::Point<float> HandleDrag::getMoved (const juce::MouseEvent& e)
{
    // Each step of the pointer since the last, a fifth as far with Shift: Shift pressed or let go moves only what comes after.
    // In whole pixels, as JUCE's offset from the press is (MouseEvent::getOffsetFromDragStart()): a tremor under a pixel moves
    // nothing.
    if (! movedFromPress)
    {
        movedFromPress = true;
        lastPosition = e.getMouseDownPosition().toFloat();
        movedSoFar = {};
    }

    const auto at = e.getPosition().toFloat();
    movedSoFar += (at - lastPosition) * getFineFactor (e.mods);
    lastPosition = at;
    return movedSoFar;
}

const std::vector<Handle>& HandleDrag::getHandles() const
{
    if (makeHandles == nullptr)
        return declared;

    if (! stale && handlesMoved != nullptr && handlesMoved())
        stale = true;

    if (! stale)
        return declared;

    // The handle lit stays the one it was, found again by its id: what is under the pointer now is found as the pointer moves
    // (findUnderPointer()), not here, which a paint may reach.
    stale = false;
    const auto hoveredID = getID (hovered);
    declared = makeHandles();
    const auto* kept = hoveredID.has_value() ? findByID (*hoveredID) : nullptr;
    hovered = kept != nullptr ? (int) (kept - declared.data()) : -1;
    named = held && ! taken && pointer.has_value() ? findHandleIn (declared, *pointer) : hovered;
    return declared;
}

std::optional<int> HandleDrag::getID (int index) const
{
    return juce::isPositiveAndBelow (index, (int) declared.size()) ? std::optional<int> (declared[(size_t) index].id) : std::nullopt;
}

const Handle* HandleDrag::findByID (int handleID) const
{
    for (const auto& handle : declared)
        if (handle.id == handleID)
            return &handle;

    return nullptr;
}

const Handle* HandleDrag::findAt (juce::Point<float> position) const
{
    const auto& all = getHandles();
    const auto found = findHandleIn (all, position);
    return found >= 0 ? &all[(size_t) found] : nullptr;
}

std::optional<Handle> HandleDrag::getHandleAt (juce::Point<float> position) const
{
    const auto* found = findAt (position);

    if (found == nullptr)
        return std::nullopt;

    auto handle = *found;

    if (handle.fieldAtPointer)
        handle.at = position;
    else if (handle.shape == Handle::Shape::verticalLine)
        handle.at.y = position.y;
    else if (handle.shape == Handle::Shape::horizontalLine)
        handle.at.x = position.x;

    return handle;
}

std::optional<int> HandleDrag::getHovered() const
{
    return getID (hovered);
}

std::optional<int> HandleDrag::getLit() const
{
    return dragged.has_value() ? dragged : getHovered();
}

const Handle* HandleDrag::getLitHandle() const
{
    if (dragged.has_value())
        return findByID (*dragged);

    return juce::isPositiveAndBelow (hovered, (int) declared.size()) ? &declared[(size_t) hovered] : nullptr;
}

void HandleDrag::handlesChanged()
{
    stale = true;

    // Under a still pointer, what is under it now; with the pointer elsewhere, or a button held, the handles wait to be asked for.
    if (pointer.has_value() && ! held && ! taken)
        findUnderPointer();
}

void HandleDrag::describeElsewhere (const juce::String& words)
{
    elsewhere = words;
    const auto* handle = juce::isPositiveAndBelow (hovered, (int) declared.size()) ? &declared[(size_t) hovered] : nullptr;
    graph.setDescription (handle != nullptr && handle->about != nullptr ? handle->about() : words);
}

void HandleDrag::findUnderPointer() const
{
    if (makeHandles == nullptr)
        return;

    const auto& all = getHandles();
    hover (pointer.has_value() ? findHandleIn (all, *pointer) : -1);
}

void HandleDrag::hover (int index) const
{
    const auto wasID = getID (hovered);
    const auto* handle = juce::isPositiveAndBelow (index, (int) declared.size()) ? &declared[(size_t) index] : nullptr;
    hovered = named = handle != nullptr ? index : -1;

    // The pointer at each move, so that it is never one left from before; and the graph's words for what is under it.
    graph.setMouseCursor (handle != nullptr ? handle->cursor : cursorElsewhere);

    if (elsewhere.has_value())
        if (const auto words = handle == nullptr          ? *elsewhere
                               : handle->about != nullptr ? handle->about()
                                                          : juce::String();
            words != graph.getDescription())
            graph.setDescription (words);

    if (getID (hovered) != wasID)
        graph.repaint();
}

void HandleDrag::changed()
{
    stale = true;

    if (onCancelled != nullptr)
        onCancelled();

    graph.repaint();
}

void HandleDrag::revert (const std::vector<ParameterHandle*>& parameters)
{
    end();
    WheelBurst::endAll();

    // One step, named after the first, as its drag's is; a parameter at its default already changes nothing.
    for (auto* parameter : parameters)
        if (parameter != nullptr && parameter->isValid())
            parameter->beginGesture();

    for (auto* parameter : parameters)
        if (parameter != nullptr && parameter->isValid())
            if (const auto initial = parameter->getDefaultValue();
                initial.has_value() && ! juce::exactlyEqual (*initial, parameter->getBaseValue()))
                parameter->setValue (*initial);

    for (auto each = parameters.rbegin(); each != parameters.rend(); ++each)
        if (*each != nullptr && (*each)->isInGesture())
            (*each)->endGesture();

    changed();
}

juce::PopupMenu HandleDrag::getMenu (const Handle& handle)
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<juce::Component> safeGraph (&graph);

    for (auto* parameter : getShown (handle))
    {
        if (parameter == nullptr || ! parameter->isValid())
            continue;

        const auto section = makeParameterMenu (*parameter, graph,
                                                [this, safeGraph, parameter, at = handle.at]
                                                {
                                                    if (safeGraph != nullptr)
                                                        typeValue (*parameter, at);
                                                });

        for (juce::PopupMenu::MenuItemIterator item (section); item.next();)
            menu.addItem (item.getItem());
    }

    if (handle.addItems != nullptr)
    {
        juce::PopupMenu own;
        handle.addItems (own);

        if (own.getNumItems() > 0)
        {
            menu.addSeparator();

            for (juce::PopupMenu::MenuItemIterator item (own); item.next();)
                menu.addItem (item.getItem());
        }
    }

    return menu;
}

juce::PopupMenu HandleDrag::getMenuAt (juce::Point<float> position)
{
    const auto handle = getHandleAt (position);
    return handle.has_value() ? getMenu (*handle) : juce::PopupMenu();
}

void HandleDrag::typeValue (ParameterHandle& parameter, juce::Point<float> at)
{
    auto* parent = TypedField::findParent (graph);

    if (parent == nullptr || ! parameter.isValid() || ! graph.isShowing())
        return;

    // Over the handle, as wide as the parameter's least, most and value as its knob writes them, as a knob's field is.
    auto field = std::make_unique<TypedField> (graph);
    auto* const typed = &parameter;
    const auto range = parameter.getRange();
    field->setTitle (parameter.getName());
    field->getTarget = [this, at] (const juce::Component& in)
    { return in.getLocalArea (&graph, juce::Rectangle<int> (TypedField::getMinimumWidth(), controlHeight).withCentre (at.roundToInt())); };
    field->getTexts = [typed, range]
    {
        return juce::StringArray { describeValue (*typed, range.start), describeValue (*typed, range.end),
                                   describeValue (*typed, typed->getBaseValue()) };
    };
    field->onApply = [this, typed] (const juce::String& text)
    {
        const auto info = typed->getInfo();
        const auto value = info.has_value() ? parseParameterValue (*info, text) : typed->readText (text);

        if (! value.has_value())
            return;

        // A step of its own, as a value typed on a knob is, named as a drag of it.
        WheelBurst::endAll();
        typed->beginGesture();
        typed->setValue (*value);
        typed->endGesture();
        changed();
    };
    field->onFinished = [safeGraph = juce::Component::SafePointer<juce::Component> (&graph), this]
    {
        juce::MessageManager::callAsync (
            [safeGraph, this]
            {
                if (safeGraph == nullptr)
                    return;

                if (valueField != nullptr && valueField->isFinished())
                    valueField = nullptr;
            });
    };

    parent->addAndMakeVisible (*field);
    field->show (describeValue (parameter, parameter.getBaseValue()));
    valueField = std::move (field);
}

juce::TextEditor* HandleDrag::getValueField() const noexcept
{
    return valueField != nullptr && ! valueField->isFinished() ? valueField.get() : nullptr;
}

void HandleDrag::passWheelOn (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // As juce::Component's own passes it to its parent: past the graph's, which turns its handles.
    graph.juce::Component::mouseWheelMove (e, wheel); // NOLINT(bugprone-parent-virtual-call): the graph's own is what calls this
}

juce::String HandleDrag::getReadout() const
{
    if (taken)
        return describe (handles);

    return juce::isPositiveAndBelow (named, (int) declared.size()) ? describe (getShown (declared[(size_t) named])) : juce::String();
}

juce::String HandleDrag::getTooltip() const
{
    // Asked for as the pointer rests (the tooltip's window asks, not a paint): what is under it now.
    if (pointer.has_value() && ! held && ! taken)
        findUnderPointer();

    const auto* handle = getLitHandle();

    if (handle == nullptr)
        return {};

    if (handle->tooltip != nullptr)
        return handle->tooltip();

    juce::StringArray names;

    for (const auto* parameter : handle->parameters)
        if (parameter != nullptr && parameter->isValid())
            names.add (parameter->getName());

    const auto turns = handle->wheel != nullptr && handle->wheel->isValid();

    // The graph's own words for what is under the pointer first (the hint bar shows a tooltip in place of a description),
    // then the grammar, kept short: the bar is one line.
    auto text = graph.getDescription().trim();

    if (text.isNotEmpty() && ! text.endsWithChar ('.'))
        text << ".";

    if (text.isNotEmpty())
        text << " ";

    namespace keys = words::deviceGraph::handleKeys;

    if (names.isEmpty())
        return turns ? text + juce::String (keys::wheelAlone (handle->wheel->getName())) : juce::String();

    if (turns)
        return text
               + juce::String (handle->revertsOnDoubleClick ? keys::revertsWithWheel (handle->wheel->getName())
                                                            : keys::withWheel (handle->wheel->getName()));

    return text + juce::String (handle->revertsOnDoubleClick ? keys::reverts : keys::plain);
}

void HandleDrag::pointAt (std::optional<juce::Point<float>> position)
{
    pointer = position;
    findUnderPointer();
}

void HandleDrag::mouseEnter (const juce::MouseEvent& e)
{
    if (! held)
        pointAt (e.position);
}

void HandleDrag::mouseMove (const juce::MouseEvent& e)
{
    if (! held)
        pointAt (e.position);
}

void HandleDrag::mouseExit (const juce::MouseEvent&)
{
    if (held)
        pointer.reset();
    else
        pointAt (std::nullopt);
}

void HandleDrag::mouseDown (const juce::MouseEvent& e)
{
    movedFromPress = false;
    pointAt (e.position);
    held = true;

    if (! e.mods.isPopupMenu() || makeHandles == nullptr)
        return;

    // A right-click never acts as a left click: what a graph took for it goes back, and its menu shows.
    cancel();

    if (const auto handle = getHandleAt (e.position))
        if (auto menu = getMenu (*handle); menu.getNumItems() > 0)
            menu.showMenuAsync (getContextMenuOptions (graph, e));
}

void HandleDrag::mouseDrag (const juce::MouseEvent& e)
{
    // While a button is held, what is lit, the pointer's cursor and the graph's words stay as the press left them. A drag that
    // took nothing names in the readout what it is over, as the pointer goes.
    pointer = e.position;

    if (taken || makeHandles == nullptr)
        return;

    const auto was = getID (named); // before the handles may be made again, which finds it anew
    const auto& all = getHandles();
    named = findHandleIn (all, e.position);

    if (getID (named) != was)
        graph.repaint();
}

void HandleDrag::mouseUp (const juce::MouseEvent& e)
{
    held = false;

    // Let go under a menu the press showed (a right-click's), the graph is left: JUCE tells it of no exit while the menu blocks
    // it, and of an enter as the menu goes if the pointer is over it then.
    const auto over = ! graph.isCurrentlyBlockedByAnotherModalComponent() && graph.getLocalBounds().toFloat().contains (e.position);
    pointAt (over ? std::optional (e.position) : std::nullopt);
}

void HandleDrag::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;

    if (const auto* handle = findAt (e.position); handle != nullptr && handle->revertsOnDoubleClick)
        revert (getReverted (*handle));
}

void HandleDrag::componentMovedOrResized (juce::Component&, bool, bool wasResized)
{
    if (wasResized)
        handlesChanged();
}

void HandleDrag::listen (bool shouldListen)
{
    if (window != nullptr)
        window->removeKeyListener (this);

    window = shouldListen ? graph.getTopLevelComponent() : nullptr;

    // Added last, it hears a key before the window's other listeners: its shortcuts, which use up every key while a mouse
    // button is down (KeyDispatcher), and the computer keyboard. It takes Escape alone.
    if (window != nullptr)
        window->addKeyListener (this);
}

void HandleDrag::take (const Handle& handle)
{
    take (handle.parameters, handle.id);
}

void HandleDrag::take (std::vector<ParameterHandle*> taking, std::optional<int> handleID)
{
    end(); // a drag that never let go (a press while another was held) keeps what it did
    movedFromPress = false;

    // A turn of the wheel still open, the graph's or a knob's, is a step of its own, which the drag doesn't join.
    WheelBurst::endAll();

    handles = std::move (taking);
    starts.clear();

    for (auto* handle : handles)
        starts.push_back (handle != nullptr ? handle->getBaseValue() : 0.0f);

    // Its step begins now, as a knob's does as it is pressed, named after the first handle, whose gesture holds it and which
    // the others join; without a change it leaves nothing.
    for (auto* handle : handles)
        if (handle != nullptr)
            handle->beginGesture();

    taken = true;
    listen (true);

    // Lit while it is dragged, wherever the pointer goes.
    if (handleID.has_value())
    {
        dragged = handleID;
        graph.repaint();
    }
}

float HandleDrag::getStart (size_t handle) const
{
    return handle < starts.size() ? starts[handle] : 0.0f;
}

void HandleDrag::set (size_t handle, float value)
{
    if (! taken || handle >= handles.size() || handles[handle] == nullptr)
        return;

    const auto range = handles[handle]->getRange();
    const auto kept = juce::jlimit (range.start, range.end, value);

    if (! juce::exactlyEqual (kept, handles[handle]->getBaseValue()))
        handles[handle]->setValue (kept);
}

void HandleDrag::moveAlong (size_t handle, float moved, const std::function<float (float)>& placeOf,
                            const std::function<float (float)>& valueAt)
{
    // Not moved along this axis: as it was, exactly, as a round trip through the axis's pixels may not give it back.
    set (handle, juce::exactlyEqual (moved, 0.0f) ? getStart (handle) : valueAt (placeOf (getStart (handle)) + moved));
}

void HandleDrag::letGo()
{
    handles.clear();
    taken = false;
    listen (false);

    // What it moved has moved the handles; and the one it dragged is no longer lit for it.
    stale = true;

    if (dragged.has_value())
    {
        dragged.reset();
        graph.repaint();
    }
}

void HandleDrag::end()
{
    if (! taken)
        return;

    // The others' first, the first's last: its gesture holds the step.
    for (auto each = handles.rbegin(); each != handles.rend(); ++each)
        if (*each != nullptr)
            (*each)->endGesture();

    letGo();
}

bool HandleDrag::cancel()
{
    if (! taken)
        return false;

    // The others' first, which joined the step; then the first's, which takes the whole step back.
    for (auto each = handles.rbegin(); each != handles.rend(); ++each)
        if (*each != nullptr)
            (*each)->cancelGesture();

    letGo();

    if (onCancelled != nullptr)
        onCancelled();

    // What is under the pointer is lit at once, the handle taken back no longer; nothing while the pointer is off the graph (a
    // drag goes anywhere), as when the mouse goes up there.
    if (pointer.has_value() && ! graph.getLocalBounds().toFloat().contains (*pointer))
        pointer.reset();

    findUnderPointer();
    return true;
}

bool HandleDrag::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    return key == juce::KeyPress::escapeKey && cancel();
}

//==============================================================================
WheelGesture::WheelGesture (HandleDrag& graphsDrag)
    : drag (graphsDrag),
      burst (graphsDrag.graph)
{
}

bool WheelGesture::takes (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (WheelLatch::mayTake (drag.graph, e, wheel))
        return true;

    drag.passWheelOn (e, wheel);
    return false;
}

void WheelGesture::turn (ParameterHandle& handle, float newValue)
{
    // While the graph's drag is taken, the wheel would land in its step, which Escape takes back.
    if (drag.isTaken())
        return;

    // Another handle of the same graph (another band's Q) is a step of its own.
    if (turning != &handle)
        end();

    turning = &handle;
    burst.turn (
        [&handle]
        {
            if (! handle.isInGesture())
                handle.beginGesture();
        },
        [this]
        {
            if (turning != nullptr && turning->isInGesture())
                turning->endGesture();

            turning = nullptr;
        });

    handle.setValue (newValue);
}
} // namespace phazite::ui::graph
