// SPDX-License-Identifier: AGPL-3.0-or-later
#include "OutlineStrip.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <utility>

namespace phazite::ui
{
namespace
{
    constexpr int numbersHeight = 16;
    constexpr int narrowestName = 18; // for a letter of a name and the dots of one cut short
} // namespace

OutlineStrip::OutlineStrip()
{
    setAccessible (false);
}

void OutlineStrip::setOutline (const Outline& newOutline)
{
    outline = &newOutline;
    selected = -1;
    repaint();
}

void OutlineStrip::setSelected (int section)
{
    if (std::exchange (selected, section) != section)
        repaint();
}

int OutlineStrip::getNumSections() const
{
    return outline != nullptr ? (int) outline->sections.size() : 0;
}

int OutlineStrip::barToX (int bar) const
{
    return outline != nullptr ? juce::roundToInt (getWidth() * bar / (double) juce::jmax (1, outline->getLengthInBars())) : 0;
}

juce::Rectangle<int> OutlineStrip::getColumn (int section) const
{
    if (! juce::isPositiveAndBelow (section, getNumSections()))
        return {};

    auto start = 0;

    for (int i = 0; i < section; ++i)
        start += outline->sections[(size_t) i].bars;

    const auto left = barToX (start);
    const auto right = barToX (start + outline->sections[(size_t) section].bars);
    const auto isLast = section == getNumSections() - 1;
    return { left, 0, juce::jmax (1, right - left - (isLast ? 0 : OutlineTint::gap)), juce::jmax (0, getHeight() - numbersHeight) };
}

juce::Rectangle<int> OutlineStrip::getFilled (int section) const
{
    const auto column = getColumn (section);

    if (column.isEmpty())
        return {};

    const auto energy = outline->sections[(size_t) section].energy;
    return column.withTop (column.getBottom()
                           - juce::jlimit (juce::jmin (OutlineTint::lowest, column.getHeight()), column.getHeight(),
                                           juce::roundToInt (energy * (float) column.getHeight())));
}

void OutlineStrip::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    auto bar = 0;

    for (int i = 0; i < getNumSections(); ++i)
    {
        const auto& section = outline->sections[(size_t) i];
        const auto column = getColumn (i), filled = getFilled (i);
        const auto hue = getTrackHue (section.getColour(), *this);
        const auto isSelected = i == selected;

        g.setColour (hue.withAlpha (OutlineTint::column));
        g.fillRoundedRectangle (column.toFloat(), SectionTint::corner);
        g.setColour (hue.withAlpha (isSelected ? OutlineTint::selectedEnergy : OutlineTint::energy));
        g.fillRoundedRectangle (filled.toFloat(), SectionTint::corner);

        if (isSelected)
        {
            g.setColour (p.text);
            g.drawRoundedRectangle (filled.toFloat().reduced (0.5f), SectionTint::corner, 1.0f);
        }

        // The names on one line, along the bottom, whatever the energy; none where not a letter of it would show.
        if (const auto name = filled.withTop (filled.getBottom() - OutlineTint::lowest).reduced (Space::xs, 0);
            name.getWidth() >= narrowestName)
        {
            g.setColour (p.text);
            g.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
            g.drawText (section.name, name, juce::Justification::centredLeft, true);
        }

        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        g.drawText (juce::String (bar + 1), column.withY (column.getBottom()).withHeight (numbersHeight).withTrimmedLeft (Space::xs),
                    juce::Justification::centredLeft, false);
        bar += section.bars;
    }
}

void OutlineStrip::mouseDown (const juce::MouseEvent& e)
{
    for (int i = 0; i < getNumSections(); ++i)
        if (const auto column = getColumn (i); e.x >= column.getX() && e.x < column.getRight())
        {
            if (onSelect != nullptr)
                onSelect (i);

            return;
        }
}
} // namespace phazite::ui
