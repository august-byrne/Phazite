// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PeakBar.h"
#include "ValueText.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>

#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

namespace
{
    constexpr float fallDbPerTick = 20.0f / (0.5f * (float) DisplayTicker::ticksPerSecond); // 20 dB in half a second
    constexpr float moveDb = 0.25f;                                                         // the least it shows moving
    constexpr int clipTicksLit = (int) (PeakBarTint::clipSeconds * (float) DisplayTicker::ticksPerSecond);
} // namespace

PeakBar::PeakBar()
    : DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    // It fills itself (paint()), so that a repaint as its level moves, many a second while the song plays, paints it alone.
    setOpaque (true);
    setTitle (words::peakBar::title);
    setInterceptsMouseClicks (false, false);
}

PeakBar::~PeakBar() = default;

void PeakBar::setSource (LevelSource newSource)
{
    source = std::move (newSource);
    level = shown = LevelSource::silenceDb;
    clipTicks = 0;
    tick();
    repaint();
}

void PeakBar::setFillColour (juce::Colour newFill)
{
    if (fill != newFill)
    {
        fill = newFill;
        repaint();
    }
}

void PeakBar::tick()
{
    source.refresh();
    const auto wasMeasuring = std::exchange (measuring, source.isMeasuring());

    // The louder channel: rises at once, falls steadily, holds no peak.
    auto measured = (float) LevelSource::silenceDb;

    if (measuring)
        for (int ch = 0; ch < std::max (1, source.getNumChannels()); ++ch)
            measured = std::max (measured, source.getAndClearLevel (ch));

    level = juce::jmax (measured, level - fallDbPerTick, (float) LevelSource::silenceDb);

    // A clip lights its top for a while, from the last one.
    const auto wasLit = clipTicks > 0;
    clipTicks = measured > maxDb ? clipTicksLit : std::max (0, clipTicks - 1);

    // Only what moves what is drawn repaints: levels under its range all look the same, so in silence it repaints nothing.
    const auto drawnMoved = std::abs (juce::jmax (level, minDb) - juce::jmax (shown, minDb)) > moveDb || (level > minDb) != (shown > minDb);

    if (drawnMoved || wasLit != (clipTicks > 0) || measuring != wasMeasuring)
    {
        shown = level;
        repaint();
    }
}

void PeakBar::paint (juce::Graphics& g)
{
    // On the surface of the header it sits on, beside its wash (TrackHeader::getWashArea()): it paints all of itself, so
    // that a repaint as its level moves paints it alone.
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);

    if (! measuring || ! fill.has_value())
        return;

    // The trough, faint in the track's colour, its whole height; the level up from the bottom, brighter: both its outline, a
    // track's mark's, its ends in the look's corners, filled, the level's cut at its top (fillTrackMark()).
    const auto look = getLook (*this);
    const TrackMarkSpec bar { .area = getLocalBounds().toFloat() };
    fillTrackMark (g, look, bar, fill->withAlpha (PeakBarTint::trough));

    // Its outline filled in a colour within rows from the top of one: the whole rows, and the share of the one above them
    // that it covers, as a share of the colour (what a level's top drawn between rows covers of that row).
    const auto fillRows = [&] (float top, float bottom, juce::Colour colour)
    {
        const auto whole = std::ceil (top);

        if (whole < bottom)
        {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (juce::Rectangle<float>::leftTopRightBottom (bar.area.getX(), whole, bar.area.getRight(), bottom)
                                    .getSmallestIntegerContainer());
            fillTrackMark (g, look, bar, colour);
        }

        if (whole > top)
        {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (juce::Rectangle<float>::leftTopRightBottom (bar.area.getX(), whole - 1.0f, bar.area.getRight(), whole)
                                    .getSmallestIntegerContainer());
            fillTrackMark (g, look, bar, colour.withMultipliedAlpha (whole - top));
        }
    };

    if (shown > minDb)
    {
        const auto proportion = (juce::jlimit (minDb, maxDb, shown) - minDb) / (maxDb - minDb);
        fillRows (bar.area.getBottom() - proportion * bar.area.getHeight(), bar.area.getBottom(), fill->brighter (PeakBarTint::brighter));
    }

    if (clipTicks > 0)
        fillRows (bar.area.getY(), bar.area.getY() + (float) PeakBarTint::clipHeight, p.danger);
}

juce::String PeakBar::getLevelText() const
{
    if (! measuring)
        return words::peakBar::readout::noSoundOfItsOwn;

    const auto text = shown > minDb ? formatDecibels (shown) : juce::String (words::peakBar::readout::silent);
    return clipTicks > 0 ? juce::String (words::peakBar::readout::clipped (text)) : text;
}

std::unique_ptr<juce::AccessibilityHandler> PeakBar::createAccessibilityHandler()
{
    // Screen readers read it as a value that can't be changed: the level now.
    class Value final : public juce::AccessibilityTextValueInterface
    {
    public:
        explicit Value (const PeakBar& b)
            : bar (b)
        {
        }

        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return bar.getLevelText(); }
        void setValueAsString (const juce::String&) override {}

    private:
        const PeakBar& bar;
    };

    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::progressBar, juce::AccessibilityActions(),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}
} // namespace phazite::ui
