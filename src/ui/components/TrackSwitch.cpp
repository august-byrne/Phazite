// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackSwitch.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-components.h>

#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;

namespace
{
    juce::String describeSwitch (const MuteSolo& state)
    {
        if (state.muted && state.soloed)
            return words::trackSwitch::tooltips::mutedAndSoloed;

        if (state.muted)
            return words::trackSwitch::tooltips::muted;

        if (state.soloed)
            return words::trackSwitch::tooltips::soloed;

        if (state.silencedBySolo)
            return words::trackSwitch::tooltips::silencedBySolo;

        return words::trackSwitch::tooltips::playing;
    }
} // namespace

TrackSwitch::TrackSwitch (ProjectContext& projectContext)
    : juce::Button (words::trackSwitch::muteAndSolo),
      context (projectContext)
{
    setButtonIntent (*this, ButtonIntent::toggle);
    setMouseClickGrabsKeyboardFocus (false);
    update();
}

void TrackSwitch::setTrack (TrackID id)
{
    track = id;
    update();
}

void TrackSwitch::update()
{
    const auto state = track.isValid() ? getMuteSolo (context, track) : std::nullopt;

    if (state == shown && getTitle().isNotEmpty())
        return;

    shown = state;
    setEnabled (shown.has_value());
    setTitle (shown.has_value() ? juce::String (words::trackSwitch::titled (getStateText()))
                                : juce::String (words::trackSwitch::muteAndSolo)); // what screen readers say
    setTooltip (shown.has_value() ? describeSwitch (*shown) : juce::String());
    repaint();
}

void TrackSwitch::setMarkInk (std::optional<juce::Colour> ink)
{
    if (ink != markInk)
    {
        markInk = ink;
        repaint();
    }
}

juce::String TrackSwitch::getStateText() const
{
    if (! shown.has_value())
        return {};

    if (shown->muted)
        return shown->soloed ? words::trackSwitch::states::mutedAndSoloed : words::trackSwitch::states::muted;

    if (shown->soloed)
        return words::trackSwitch::states::soloed;

    return shown->silencedBySolo ? words::trackSwitch::states::silencedBySolo : words::trackSwitch::states::playing;
}

void TrackSwitch::clicked (const juce::ModifierKeys& mods)
{
    if (! shown.has_value())
        return;

    // A click (or Space while it has the keyboard focus) mutes; a right-click solos, alone or, with Ctrl, along with others.
    if (! mods.isPopupMenu())
        toggleMute (context, track);
    else if (mods.isCommandDown())
        toggleSolo (context, track);
    else
        toggleSoloAlone (context, track);

    update();
}

void TrackSwitch::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    if (shown.has_value())
        paintMuteSoloLight (g, *this, *shown, isHighlighted, isDown, markInk);
}

void paintMuteSoloLight (juce::Graphics& g, const juce::Component& component, const MuteSolo& state, bool isHighlighted, bool isDown,
                         std::optional<juce::Colour> markInk)
{
    const auto& p = getPalette (component);
    // The light as large as a switch of the usual size's, however large the switch is to click (SwitchTint::trackHitSize).
    const auto bounds = component.getLocalBounds().toFloat();
    const auto size = std::min ({ bounds.getWidth(), bounds.getHeight(), (float) SwitchTint::size }) * SwitchTint::light;
    const auto light = bounds.withSizeKeepingCentre (size, size);

    // A lamp (ui/theme/Materials.h), a mark of the header. Muted: the light out, a hollow ring in the colour of the arm's sign
    // beside it (the ink of the surface it sits on, muted: Materials.h). Otherwise lit, on an edge that keeps it
    // apart from a tinted header: faint while others' solos silence it, in the solo colour while it is soloed, with a ring
    // around it. Outlined in the focus colour while it has the keyboard, as a key is.
    drawLamp (g, getLook (component), p,
              { .holder = { .enabled = component.isEnabled(),
                            .over = isHighlighted,
                            .down = isDown,
                            .on = ! state.muted,
                            .focused = isDrawnFocused (component) },
                .holderShape = MaterialShape::rounded (bounds, cornerRadius),
                .light = light,
                .bounds = bounds,
                .colour = state.soloed ? p.soloed : p.playing.withMultipliedAlpha (state.silencedBySolo ? SwitchTint::silenced : 1.0f),
                .lit = ! state.muted,
                .hot = isHighlighted,
                .markInk = markInk,
                .halo = state.soloed ? std::optional (p.soloed) : std::nullopt });
}
} // namespace phazite::ui
