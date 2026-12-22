// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PowerSwitch.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

PowerSwitch::PowerSwitch()
    : PowerSwitch (juce::String (words::powerSwitch::on))
{
}

PowerSwitch::PowerSwitch (const juce::String& name)
    : juce::Button (name)
{
    setButtonIntent (*this, ButtonIntent::toggle);
    setTitle (name);
    setClickingTogglesState (true);
}

juce::Rectangle<int> getSwitchKey (juce::Rectangle<int> bounds)
{
    const auto side = std::min (bounds.getWidth(), bounds.getHeight());
    const auto light = (float) std::min (side, SwitchTint::trackHitSize) * SwitchTint::light; // the arm's (getLampLight())
    auto key = (int) std::floor (light + 2.0f * SwitchTint::edge);
    key -= 1 - key % 2; // odd
    key = std::min (std::clamp (key, SwitchTint::leastKey, SwitchTint::key), side);
    return { bounds.getX() + (bounds.getWidth() - key) / 2, bounds.getY() + (bounds.getHeight() - key) / 2, key, key };
}

void paintPowerSymbol (juce::Graphics& g, const juce::Component& component, TintedIcon& symbol, const PowerSymbolState& state)
{
    const auto& p = getPalette (component);
    const auto look = getLook (component);
    const auto bounds = component.getLocalBounds().toFloat();
    const auto key = getSwitchKey (component.getLocalBounds()).toFloat();
    const auto enabled = component.isEnabled();
    const auto alpha = enabled ? 1.0f : SwitchTint::silenced;

    // Its key lit while it is lit at full strength; a track others' solos silence keeps its key out and its symbol faint, as a
    // key lit faintly read as neither. Its keyboard focus an outline SwitchTint::ringGap outside the key, or past a soloed
    // key's ring on the next whole pixel, as far as its bounds have room, so that the key keeps its size while it has the
    // focus.
    const auto litKey = state.lit && state.lightAlpha >= 1.0f;
    const auto room = std::min ({ key.getX() - bounds.getX(), key.getY() - bounds.getY(), bounds.getRight() - key.getRight(),
                                  bounds.getBottom() - key.getBottom() });
    const auto focusOut = std::min (state.ringed ? std::ceil (2.0f * SwitchTint::ringGap + SwitchTint::ring) : SwitchTint::ringGap, room);
    drawSwitchKey (g, look, p,
                   { .state = { .enabled = enabled,
                                .over = state.over && enabled,
                                .down = state.down && enabled,
                                .focused = isDrawnFocused (component),
                                .alpha = alpha },
                     .shape = MaterialShape::rounded (key, cornerRadius),
                     .bounds = bounds,
                     .lit = litKey ? std::optional (state.light) : std::nullopt,
                     .ground = state.ground,
                     .ringed = state.ringed,
                     .origin = getWindowOrigin (component),
                     .focusOut = focusOut });

    // The symbol: on a lit key the ink for its fill (getSwitchLitInk()); lit faintly (others' solos silence the track), in
    // its colour so faint on the key out; out, in the ink that reads on what it sits on, muted as a lamp's mark is, full under
    // the pointer.
    juce::Colour ink;

    if (litKey)
        ink = getSwitchLitInk (look, p, state.light, state.ground);
    else if (state.lit)
        ink = (state.light == SwitchLight::soloed ? p.soloed : p.playing).withMultipliedAlpha (state.lightAlpha);
    else
    {
        const auto surfaceInk = state.ground.has_value() ? getInkFor (*state.ground, p.text) : p.text;
        ink = state.over ? surfaceInk : surfaceInk.withMultipliedAlpha (TrackTint::markInk);
    }

    // SwitchTint::symbolInset inside the key's edges, its upright stroke down the middle of a pixel of the screen's where the
    // key's middle falls between two (at 200%), so that it doesn't blur.
    const auto side = key.getWidth() - 2.0f * SwitchTint::symbolInset;
    const auto scale = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto middle = (std::round (key.getCentreX() * scale - 0.5f) + 0.5f) / scale;
    // A picture on the window's whole pixels, which a move by whole pixels (rows scrolled) moves exactly (TintedIcon::drawOnPixels()).
    symbol.drawOnPixels (g, key.withSizeKeepingCentre (side, side).withCentre ({ middle, key.getCentreY() }),
                         ink.withMultipliedAlpha (alpha), getWindowOrigin (component));
}

void PowerSwitch::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    paintPowerSymbol (g, *this, symbol, { .lit = getToggleState(), .ground = ground, .over = isHighlighted, .down = isDown });
}

void PowerSwitch::setGround (std::optional<juce::Colour> newGround)
{
    if (ground != newGround)
    {
        ground = newGround;
        repaint();
    }
}
} // namespace phazite::ui
