// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LevelHistoryView.h"
#include "DeviceTint.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    constexpr int numberedDips = 3;     // the deepest reductions shown with their decibels
    constexpr float smallestDip = 0.5f; // dB: shallower ones aren't numbered
    constexpr double jumpSlack = 0.25;  // beats further than its tempo would have taken the song: it jumped there
    constexpr size_t mostLinesAtOnce = 64;

    // Levels and reductions so near silence that their traces don't show (a tenth of a pixel or so).
    constexpr float unseenLevel = 0.1f, unseenReduction = 0.05f;
} // namespace

LevelHistoryView::LevelHistoryView (const juce::String& title, float lowestLevel, float range)
    : lowest (lowestLevel),
      reductionRange (range)
{
    setTitle (title);
    describe();

    drag.onCancelled = [this] { repaint(); };

    // Near the line, the line: its parameter. There an up-and-down arrow, the line lit, and the hint bar says what a drag does
    // (its tooltip).
    drag.makeHandles = [this]
    {
        placedLevel = line != nullptr ? line->getValue() : 0.0f;

        if (line == nullptr || ! line->isValid())
            return std::vector<graph::Handle>();

        return std::vector<graph::Handle> { { .parameters = { line },
                                              .shape = graph::Handle::Shape::horizontalLine,
                                              .at = { 0.0f, getYForLevel (placedLevel) },
                                              .reach = GraphTint::grabDistance * 0.5f,
                                              .cursor = juce::MouseCursor::UpDownResizeCursor,
                                              .tooltip = [this]
                                              {
                                                  namespace tips = words::levelHistoryView::lineTooltips;
                                                  return juce::String (lineKind == LineKind::ceiling ? tips::ceiling : tips::threshold);
                                              } } };
    };

    // The line moved since (its value set by its knob, automated or modulated): its handle with it.
    drag.handlesMoved = [this] { return line != nullptr && ! juce::exactlyEqual (line->getValue(), placedLevel); };
}

juce::String LevelHistoryView::getTooltip()
{
    return drag.getTooltip();
}

bool LevelHistoryView::isLineLit() const
{
    return drag.getLit().has_value();
}

void LevelHistoryView::describe()
{
    namespace descriptions = words::levelHistoryView::descriptions;
    const auto shown = keyName.isNotEmpty() ? juce::String (descriptions::ducking (keyName))
                       : gainRange > 0.0f   ? juce::String (descriptions::turnedUpOrDown)
                                            : juce::String (descriptions::turnedDown);
    if (line == nullptr)
        setDescription (shown);
    else
        setDescription (lineKind == LineKind::ceiling ? descriptions::withCeiling (shown) : descriptions::withThreshold (shown));
}

void LevelHistoryView::push (double milliseconds, const SongTime& song, std::span<const Levels> levels)
{
    // Two bars at the tempo where the playhead is.
    span = barsShown * std::max (song.barLength, 0.25) * 60000.0 / std::max (song.bpm, 1.0);

    // The beats and bars the song passed since the last reading, while it plays.
    if (song.playing && ! readings.empty())
        addLines (readings.back().milliseconds, milliseconds, song);

    // Each reading over its share of the time since the last, those in one half column as one: the loudest of what came in
    // and went out and the key, and the furthest it turned (down, or up below 0).
    const auto from = readings.empty() || readings.back().milliseconds >= milliseconds ? milliseconds : readings.back().milliseconds;
    const auto bucket = span / std::max (2.0, 2.0 * (double) getLevels().area.getWidth());
    const auto bucketOf = [bucket] (double time) { return std::ceil (time / bucket - 1.0e-9); };

    for (size_t i = 0; i < levels.size(); ++i)
    {
        const auto& each = levels[i];
        const auto time = from + (milliseconds - from) * (double) (i + 1) / (double) levels.size();

        if (! readings.empty() && bucketOf (readings.back().milliseconds) >= bucketOf (time))
        {
            auto& last = readings.back();
            last.milliseconds = time;
            last.input = std::max (last.input, each.input);
            last.output = std::max (last.output, each.output);
            last.key = std::max (last.key, each.key);

            if (std::abs (each.reduction) > std::abs (last.reduction))
                last.reduction = each.reduction;

            continue;
        }

        readings.push_back ({ time, each.input, each.output, each.reduction, each.key });
    }

    lastSong = song;
    ++pushes;

    // What scrolled out at the left goes, but the reading the traces come in from.
    const auto oldest = milliseconds - span;

    while (readings.size() > 1 && readings[1].milliseconds <= oldest)
        readings.pop_front();

    while (! lines.empty() && lines.front().milliseconds < oldest)
        lines.pop_front();

    // Only what moves the picture repaints: a history of silence doesn't, scrolled on (docs/archive/performance-audit.md, section 8).
    std::vector<float> numbers { line != nullptr ? line->getValue() : 0.0f, isLineLit() ? 1.0f : 0.0f, (float) span, gainRange };

    if (! isFlat())
        numbers.push_back ((float) (pushes % 1000000));

    if (drawn.changed (std::move (numbers)))
        repaint();
}

void LevelHistoryView::addLines (double fromMilliseconds, double toMilliseconds, const SongTime& song)
{
    const auto elapsed = toMilliseconds - fromMilliseconds;
    const auto perMillisecond = song.bpm / 60000.0;

    if (elapsed <= 0.0 || perMillisecond <= 0.0 || song.beatLength <= 0.0 || song.barLength <= 0.0)
        return;

    // Where the song was at the last reading; or, where it jumped since (a loop going round, a click in a ruler) or didn't
    // play, where its tempo would have brought it from.
    auto from = lastSong.beat;

    if (const auto moved = song.beat - from; ! lastSong.playing || moved <= 0.0 || moved > 2.0 * elapsed * perMillisecond + jumpSlack)
        from = song.beat - elapsed * perMillisecond;

    // Each of the time signature's beats passed since, counted from the start of the bar the playhead is in, every bar's
    // length from it a bar's: each at the moment the song passed it, between the two readings.
    std::vector<Line> passed;

    for (auto n = std::floor ((song.beat - song.barStart) / song.beatLength); passed.size() < mostLinesAtOnce; n -= 1.0)
    {
        const auto beat = song.barStart + n * song.beatLength;

        if (beat <= from)
            break;

        const auto intoBars = n * song.beatLength / song.barLength;
        passed.push_back (
            { fromMilliseconds + (beat - from) / (song.beat - from) * elapsed, std::abs (intoBars - std::round (intoBars)) < 1.0e-6 });
    }

    lines.insert (lines.end(), passed.rbegin(), passed.rend());
}

bool LevelHistoryView::isFlat() const
{
    return lines.empty()
           && std::all_of (readings.begin(), readings.end(),
                           [this] (const Reading& reading)
                           {
                               return reading.input <= lowest + unseenLevel && reading.output <= lowest + unseenLevel
                                      && std::abs (reading.reduction) < unseenReduction
                                      && (showsReduction() || reading.key <= lowest + unseenLevel);
                           });
}

float LevelHistoryView::getXForTime (double milliseconds) const
{
    const auto area = getLevels().area;
    const auto newest = readings.empty() ? milliseconds : readings.back().milliseconds;
    return area.getRight() - (float) ((newest - milliseconds) / span) * area.getWidth();
}

std::vector<LevelHistoryView::Line> LevelHistoryView::getLines() const
{
    std::vector<Line> shown;

    if (readings.empty())
        return shown;

    const auto oldest = readings.back().milliseconds - span;

    for (const auto& each : lines)
        if (each.milliseconds >= oldest)
            shown.push_back (each);

    return shown;
}

void LevelHistoryView::setLine (ParameterHandle* handle, const juce::String& name, LineKind kind)
{
    // Taken away (or another given) mid-drag: the drag's step ends as it is.
    if (handle != line)
        drag.end();

    line = handle;
    lineName = name;
    lineKind = kind;
    drag.handlesChanged();
    describe();
    repaint();
}

void LevelHistoryView::setReductionScale (float decibels, float shareOfHeight)
{
    reductionRange = std::max (1.0f, decibels);
    reductionShare = juce::jlimit (0.1f, 1.0f, shareOfHeight);
    repaint();
}

void LevelHistoryView::setGainAroundMiddle (float decibels)
{
    if (juce::exactlyEqual (decibels, gainRange))
        return;

    gainRange = std::max (0.0f, decibels);
    describe();
    repaint();
}

void LevelHistoryView::setKey (const juce::String& name, TrackColourKey colour)
{
    if (name == keyName && colour == keyColour)
        return;

    keyName = name;
    keyColour = colour;
    describe();
    repaint();
}

float LevelHistoryView::getNewestReduction() const
{
    return readings.empty() ? 0.0f : readings.back().reduction;
}

float LevelHistoryView::getNewestInput() const
{
    return readings.empty() ? lowest : readings.back().input;
}

graph::LevelAxis LevelHistoryView::getLevels() const
{
    return { getLocalBounds().toFloat().reduced (1.0f), lowest, 0.0f };
}

float LevelHistoryView::getYForLevel (float decibels) const
{
    return getLevels().yFor (decibels);
}

float LevelHistoryView::getReductionY (float reduction) const
{
    const auto inner = getLevels().area;
    return inner.getY() + juce::jlimit (0.0f, 1.0f, reduction / reductionRange) * inner.getHeight() * reductionShare;
}

float LevelHistoryView::getHighestOutputY (juce::Range<float> columns) const
{
    const auto levels = getLevels();
    auto highest = levels.area.getBottom();

    for (int i = 0; i < (int) readings.size(); ++i)
        if (const auto across = getReadingSpan (i); across.getEnd() >= columns.getStart() && across.getStart() <= columns.getEnd())
            highest = std::min (highest, levels.yFor (juce::jlimit (lowest, 0.0f, readings[(size_t) i].output)));

    return highest;
}

std::vector<graph::PlacedText> LevelHistoryView::getLabels() const
{
    std::vector<graph::PlacedText> placed;
    const auto levels = getLevels();
    const auto inner = levels.area;
    const juce::Font font { juce::FontOptions (TextSize::small) };
    const auto gap = (float) Space::xs;
    const auto widthOf = [&font] (const juce::String& text)
    { return std::ceil (juce::GlyphArrangement::getStringWidth (font, text)) + 1.0f; };

    if (line != nullptr)
    {
        const auto text = juce::String (words::levelHistoryView::lineReading (lineName, graph::formatDecibels (line->getValue())));
        const auto y = levels.yFor (line->getValue());
        const auto above = y - gap - font.getHeight();
        graph::placeLabel (placed, font, text, { inner.getRight() - gap - widthOf (text), above >= inner.getY() ? above : y + gap }, inner);
    }

    if (readings.empty() || showsGainAroundMiddle() || ! showsReduction())
        return placed;

    // The deepest dips numbered, each the deepest of its third of what shows.
    const auto start = readings.back().milliseconds - span;

    for (int stretch = 0; stretch < numberedDips; ++stretch)
    {
        const auto from = start + span * stretch / numberedDips, to = start + span * (stretch + 1) / numberedDips;
        const Reading* deepest = nullptr;

        for (const auto& reading : readings)
            if (reading.milliseconds > from && reading.milliseconds <= to && (deepest == nullptr || reading.reduction > deepest->reduction))
                deepest = &reading;

        if (deepest == nullptr || deepest->reduction < smallestDip)
            continue;

        const auto text = "-" + juce::String (deepest->reduction, 1);
        const auto width = widthOf (text);
        const auto x = juce::jlimit (inner.getX(), inner.getRight() - width, getXForTime (deepest->milliseconds) - width * 0.5f);
        const auto columns = juce::Range<float> (x - gap, x + width + gap);
        const auto under = getReductionY (deepest->reduction) + gap;
        const auto clears = under + font.getHeight() + gap <= getHighestOutputY (columns);
        const juce::Rectangle<float> wanted { x, clears ? under : inner.getY(), width, font.getHeight() };

        if (graph::placeLabel (placed, font, text, wanted.getPosition(), inner))
            continue;

        // Where it meets a label placed before it (the line's reading, at the right end, where the newest dip is), once more
        // just under that label, where it clears what went out there; else it gives way.
        auto below = inner.getBottom();

        for (const auto& other : placed)
            if (other.box.expanded (gap).intersects (wanted))
            {
                below = other.box.getBottom() + gap + 1.0f;
                break;
            }

        if (below + font.getHeight() + gap <= getHighestOutputY (columns))
            graph::placeLabel (placed, font, text, { x, below }, inner);
    }

    return placed;
}

juce::Path LevelHistoryView::makeTrace (float Reading::* value, const std::function<float (float)>& yFor) const
{
    // A line through the readings, each at the middle of the time it covers (since the one before), from the start of the
    // first's to the end of the last's: so that readings fewer than the columns draw as lines between them, not as steps, and
    // a tick that came late spreads over as long as it lasted.
    juce::Path trace;

    if (readings.empty())
        return trace;

    trace.startNewSubPath (getReadingSpan (0).getStart(), yFor (readings.front().*value));

    for (size_t i = 0; i < readings.size(); ++i)
    {
        const auto across = getReadingSpan ((int) i);
        trace.lineTo (0.5f * (across.getStart() + across.getEnd()), yFor (readings[i].*value));
    }

    trace.lineTo (getReadingSpan ((int) readings.size() - 1).getEnd(), yFor (readings.back().*value));
    return trace;
}

int LevelHistoryView::getNumReadings() const noexcept
{
    return (int) readings.size();
}

juce::Range<float> LevelHistoryView::getReadingSpan (int index) const
{
    if (! juce::isPositiveAndBelow (index, (int) readings.size()))
        return {};

    const auto& reading = readings[(size_t) index];
    const auto from = index > 0 ? readings[(size_t) index - 1].milliseconds : reading.milliseconds;
    return { getXForTime (from), getXForTime (reading.milliseconds) };
}

float LevelHistoryView::getReduction (int index) const
{
    return juce::isPositiveAndBelow (index, (int) readings.size()) ? readings[(size_t) index].reduction : 0.0f;
}

void LevelHistoryView::clear()
{
    readings.clear();
    lines.clear();
    pushes = 0;

    if (drawn.changed ({}))
        repaint();
}

void LevelHistoryView::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto tint = getDeviceTint (*this);
    const auto levels = getLevels();
    const auto inner = levels.area;
    graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

    {
        // Within the graph: what scrolled past its left edge doesn't show.
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (inner.getSmallestIntegerContainer());

        // The beats, faint, and the bars, stronger, under the sound, where the song was as it played.
        for (const auto& each : lines)
        {
            g.setColour (p.text.withAlpha (each.bar ? GraphTint::zeroLine : GraphTint::grid));
            g.drawVerticalLine (juce::roundToInt (getXForTime (each.milliseconds)), inner.getY(), inner.getBottom());
        }

        graph::paintLevelGrid (g, p, levels, 12.0f, true);

        if (! readings.empty())
        {
            const auto yFor = [&levels, this] (float decibels) { return levels.yFor (juce::jlimit (lowest, 0.0f, decibels)); };
            const auto reductionY = [this] (float reduction) { return getReductionY (reduction); };
            const auto firstX = getXForTime (readings.front().milliseconds), lastX = getXForTime (readings.back().milliseconds);
            const auto filled = [firstX, lastX] (juce::Path trace, float baseY)
            {
                trace.lineTo (lastX, baseY);
                trace.lineTo (firstX, baseY);
                trace.closeSubPath();
                return trace;
            };

            // What comes in, pale, and what goes out, in the device's colour over it, outlined: where the device turns the
            // sound down, what went out dips under what came in.
            const auto in = makeTrace (&Reading::input, yFor);
            g.setColour (p.textMuted.withAlpha (GraphTint::spectrumFill * 2.0f));
            g.fillPath (filled (in, inner.getBottom()));

            const auto out = makeTrace (&Reading::output, yFor);
            g.setColour (tint.withAlpha (GraphTint::partCurve * 2.0f));
            g.fillPath (filled (out, inner.getBottom()));
            g.setColour (tint);
            g.strokePath (out, juce::PathStrokeType (1.0f));

            // Turning up as well as down, its gain as a line about the middle, up where it turned up and down where it turned
            // down.
            if (showsGainAroundMiddle())
            {
                const auto middle = inner.getCentreY();
                const auto gainY = [&inner, middle, this] (float reduction)
                { return middle + juce::jlimit (-1.0f, 1.0f, reduction / gainRange) * inner.getHeight() * 0.5f; };
                g.setColour (p.text.withAlpha (GraphTint::zeroLine));
                g.drawHorizontalLine (juce::roundToInt (middle), inner.getX(), inner.getRight());
                g.setColour (p.danger);
                g.strokePath (makeTrace (&Reading::reduction, gainY), juce::PathStrokeType (1.5f));
            }
            // Listening to another track, that track as a line in its colour, named, which the threshold's line crosses where
            // the sound dips: how far it turned down is the dips themselves.
            else if (! showsReduction())
            {
                g.setColour (getTrackHue (keyColour, *this));
                g.strokePath (makeTrace (&Reading::key, yFor), juce::PathStrokeType (1.5f));
                g.setFont (juce::FontOptions (TextSize::small));
                g.drawText (keyName, inner.reduced ((float) Space::xs), juce::Justification::bottomLeft, true);
            }
            else
            {
                // Turned down: hanging from the top, as deep as it went.
                const auto down = makeTrace (&Reading::reduction, reductionY);
                g.setColour (p.danger.withAlpha (GraphTint::partCurve * 2.0f));
                g.fillPath (filled (down, inner.getY()));
                g.setColour (p.danger);
                g.strokePath (down, juce::PathStrokeType (1.0f));
            }
        }
    }

    // The line across, with its name and level: lit while the pointer is near it, and while it is dragged.
    if (line != nullptr)
    {
        const auto y = levels.yFor (line->getValue());
        const auto lit = isLineLit();
        g.setColour (p.text.withAlpha (lit ? 1.0f : GraphTint::marker * 1.5f));
        g.drawLine (inner.getX(), y, inner.getRight(), y, lit ? 2.0f : 1.0f);
    }

    // The line's reading and the dips' numbers, each on the graph's ground, over the traces and the line.
    g.setFont (juce::FontOptions (TextSize::small));

    for (const auto& label : getLabels())
    {
        g.setColour (p.background);
        g.fillRect (label.box);
        g.setColour (p.textMuted);
        g.drawText (label.text, label.box, juce::Justification::centred, false);
    }
}

//==============================================================================
void LevelHistoryView::mouseDown (const juce::MouseEvent& e)
{
    // Near the line, from its value set by hand (graph::HandleDrag).
    if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
        drag.take (*handle);
}

void LevelHistoryView::mouseDrag (const juce::MouseEvent& e)
{
    if (line == nullptr || ! drag.isTaken())
        return;

    const auto levels = getLevels();
    const auto perPixel = (levels.high - levels.low) / std::max (1.0f, levels.area.getHeight());
    const auto range = line->getRange();
    drag.set (0, range.snapToLegalValue (juce::jlimit (range.start, range.end, drag.getStart (0) - drag.getMoved (e).y * perPixel)));
    repaint();
}

void LevelHistoryView::mouseUp (const juce::MouseEvent&)
{
    drag.end();
}
} // namespace phazite::ui
