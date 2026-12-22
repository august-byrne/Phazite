// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StatusItem.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::ui
{
StatusItem::StatusItem (const juce::String& title)
    : juce::Button (title)
{
    setButtonIntent (*this, ButtonIntent::open); // its menu or its window; Low Latency a switch (StatusBar.cpp)
    setTitle (title);
    setMouseClickGrabsKeyboardFocus (false);
    setWantsKeyboardFocus (false); // until it has an action (setAction())
}

void StatusItem::setAction (std::function<void()> action)
{
    onClick = std::move (action);
    setWantsKeyboardFocus (onClick != nullptr);
    repaint();
}

void StatusItem::show (const juce::String& shown, Emphasis shownEmphasis)
{
    if (shown == getButtonText() && shownEmphasis == emphasis)
        return;

    emphasis = shownEmphasis;
    setButtonText (shown);
    setTitle (shown); // what screen readers say
    repaint();
}

void StatusItem::setTooltipSource (std::function<juce::String()> source)
{
    tooltipSource = std::move (source);
}

juce::String StatusItem::getTooltip()
{
    if (tooltipSource == nullptr)
        return juce::Button::getTooltip();

    constexpr juce::uint32 heldMilliseconds = 2000;

    if (const auto now = juce::Time::getMillisecondCounter(); heldTooltip.isEmpty() || now - tooltipHeldAt >= heldMilliseconds)
    {
        heldTooltip = tooltipSource();
        tooltipHeldAt = now;
    }

    return heldTooltip;
}

void StatusItem::showProgress (std::optional<double> shown)
{
    if (shown.has_value() == progress.has_value() && (! shown.has_value() || juce::exactlyEqual (*shown, *progress)))
        return;

    progress = shown;
    repaint();
}

void StatusItem::setIcon (Icon shownIcon)
{
    icon = std::make_unique<TintedIcon> (shownIcon);
    measured = false;
    repaint();
}

juce::Font StatusItem::getFont() const
{
    return LookAndFeel::getNumberFont (TextSize::small);
}

int StatusItem::getWidthFor (const juce::String& shown) const
{
    return (int) std::ceil (juce::GlyphArrangement::getStringWidth (getFont(), shown)) + 2 * Space::s
           + (icon != nullptr ? Shell::statusIconSize + Space::xs : 0) + (progress.has_value() ? Shell::statusProgressWidth + Space::s : 0);
}

int StatusItem::getPreferredWidth() const
{
    if (! measured || measuredText != getButtonText() || measuredWithProgress != progress.has_value())
    {
        measuredText = getButtonText();
        measuredWithProgress = progress.has_value();
        measuredWidth = getWidthFor (measuredText);
        measured = true;
    }

    return measuredWidth;
}

void StatusItem::lookAndFeelChanged()
{
    juce::Button::lookAndFeelChanged();
    measured = false; // another font, maybe
}

void StatusItem::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto& p = getPalette (*this);
    const auto pill =
        getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth() - (float) Space::xs, (float) Shell::statusItemHeight);

    // Switched on (Low Latency): washed in its edge, as a switch that is on is (isDrawnAsSwitch()), so that it shows
    // from afar; with the keyboard's focus, inside the gap the focus outline leaves (ButtonTint::focusGap), as a key
    // that is on is in every look: where the focus colour is the lit edge's, the outline over that edge showed nothing.
    const auto on = getToggleState();
    const auto focused = isDrawnFocused (*this);
    const auto shape = MaterialShape::rounded (pill, cornerRadius);

    if (on)
        drawLit (g, getLook (*this), p,
                 { .shape = focused ? shape.withArea (pill.reduced (ButtonTint::focusGap)) : shape,
                   .bounds = getLocalBounds().toFloat(),
                   .fill = p.switchedOn,
                   .edge = p.switchedOnEdge,
                   .litIn = LitIn::switchColours });

    // As VS Code's status bar items: a rounded pill under the pointer, as tall as the items, a little in from its
    // sides; a quiet key's wash (ui/theme/Materials.h), over the lit one while it is on, where a click does something.
    drawKey (g, getLook (*this), p,
             { .intent = getButtonIntent (*this),
               .face = KeyFace::quiet,
               // Enabled here means clickable: an item that a click does nothing on shows no wash under the pointer.
               .state = { .enabled = onClick != nullptr, .over = isHighlighted, .down = isDown, .focused = focused },
               .shape = shape,
               .bounds = getLocalBounds().toFloat() });

    auto area = getLocalBounds().reduced (Space::s, 0);
    const auto ink = on ? getLitInk (getLook (*this), p, { .kind = LitKind::switchedOn, .intent = getButtonIntent (*this) })
                     : emphasis == Emphasis::warning ? p.warning
                     : emphasis == Emphasis::normal  ? p.text
                                                     : p.textMuted;

    if (icon != nullptr)
    {
        icon->draw (g,
                    area.removeFromLeft (Shell::statusIconSize)
                        .toFloat()
                        .withSizeKeepingCentre ((float) Shell::statusIconSize, (float) Shell::statusIconSize),
                    ink);
        area.removeFromLeft (Space::xs);
    }

    if (progress.has_value())
    {
        const auto bar = area.removeFromRight (Shell::statusProgressWidth)
                             .toFloat()
                             .withSizeKeepingCentre ((float) Shell::statusProgressWidth, (float) Shell::statusProgressHeight);
        area.removeFromRight (Space::s);
        const auto corner = bar.getHeight() / 2.0f;
        g.setColour (p.background);
        g.fillRoundedRectangle (bar, corner);
        g.setColour (p.accent);
        g.fillRoundedRectangle (bar.withWidth (std::max (bar.getHeight(), bar.getWidth() * (float) *progress)), corner);
    }

    g.setColour (ink);
    g.setFont (getFont());
    g.drawText (getButtonText(), area, juce::Justification::centred, false);
}
} // namespace phazite::ui
