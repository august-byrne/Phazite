// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PowerSwitch.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>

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

void PowerSwitch::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    // As a track's switch is drawn (TrackSwitch::paintButton()): the light in the middle, as large (getLampLight()), a wash under
    // the pointer.
    const auto& p = getPalette (*this);
    const auto light = getLampLight (getLocalBounds().toFloat());
    const auto holderSide = juce::roundToInt (light.getWidth() * 2.0f); // on whole pixels, inside its bounds
    const auto holder = getLocalBounds().withSizeKeepingCentre (holderSide, holderSide).getIntersection (getLocalBounds());

    // A lamp (ui/theme/Materials.h). Off: a hollow ring. On: lit, a disc.
    drawLamp (g, getLook (*this), p,
              { .holder = { .enabled = isEnabled(),
                            .over = isHighlighted && isEnabled(),
                            .down = isDown && isEnabled(),
                            .on = getToggleState(),
                            .focused = isDrawnFocused (*this) },
                .holderShape = MaterialShape::rounded (holder.toFloat(), cornerRadius),
                .light = light,
                .bounds = getLocalBounds().toFloat(),
                .colour = p.playing,
                .lit = getToggleState(),
                .hot = isHighlighted,
                .alpha = isEnabled() ? 1.0f : SwitchTint::silenced });
}
} // namespace phazite::ui
