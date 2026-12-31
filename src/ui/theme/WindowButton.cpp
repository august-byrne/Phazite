// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WindowButton.h"
#include "ButtonRole.h"
#include "LookAndFeel.h"

#include <PhaziteText/ui-theme.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::theme;

namespace
{
    Icon getGlyph (WindowButton::Kind kind)
    {
        switch (kind)
        {
            case WindowButton::Kind::minimise:
                return Icon::minimiseWindow;
            case WindowButton::Kind::maximise:
                return Icon::maximiseWindow;
            case WindowButton::Kind::close:
            default:
                return Icon::close;
        }
    }

    juce::String getTitleOf (WindowButton::Kind kind, bool isOn)
    {
        switch (kind)
        {
            case WindowButton::Kind::minimise:
                return words::windowButtons::minimize;
            case WindowButton::Kind::maximise:
                return isOn ? words::windowButtons::restore : words::windowButtons::maximize;
            case WindowButton::Kind::close:
            default:
                return words::windowButtons::close;
        }
    }
} // namespace

WindowButton::WindowButton (Kind k)
    : juce::Button (getTitleOf (k, false)),
      kind (k),
      glyph (getGlyph (k))
{
    if (kind == Kind::maximise)
        glyphWhileOn.emplace (Icon::restoreWindow);

    setButtonIntent (*this, ButtonIntent::act);
    setTitle (getTitleOf (kind, false));
    setMouseClickGrabsKeyboardFocus (false);
    setWantsKeyboardFocus (false); // the system's own keys (Alt+F4, Win+Up) do what they do
}

void WindowButton::setDimmed (bool shouldBeDimmed)
{
    if (dimmed == shouldBeDimmed)
        return;

    dimmed = shouldBeDimmed;
    repaint();
}

void WindowButton::buttonStateChanged()
{
    if (const auto title = getTitleOf (kind, getToggleState()); title != getTitle())
        setTitle (title);
}

void WindowButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto& p = getPalette (*this);
    const auto lit = isHighlighted || isDown;
    const auto closes = kind == Kind::close;

    if (lit)
        g.fillAll (closes ? juce::Colour (Shell::closeButtonColour) : isDown ? p.selected : p.hover);

    // Each glyph as big as Windows draws its own, whatever its drawing's size beside the others.
    auto& shown = getToggleState() && glyphWhileOn.has_value() ? *glyphWhileOn : glyph;
    shown.draw (g, getLocalBounds().toFloat().withSizeKeepingCentre (Shell::windowGlyphSize, Shell::windowGlyphSize),
                (lit && closes ? juce::Colour (Shell::closeButtonText) : p.text).withMultipliedAlpha (dimmed ? Shell::inactiveAlpha : 1.0f),
                IconFit::drawing);
}
} // namespace phazite::ui
