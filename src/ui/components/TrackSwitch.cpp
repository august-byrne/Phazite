// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackSwitch.h"
#include "PowerSwitch.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>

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

    juce::String describeState (const MuteSolo& state)
    {
        if (state.muted)
            return state.soloed ? words::trackSwitch::states::mutedAndSoloed : words::trackSwitch::states::muted;

        if (state.soloed)
            return words::trackSwitch::states::soloed;

        return state.silencedBySolo ? words::trackSwitch::states::silencedBySolo : words::trackSwitch::states::playing;
    }
} // namespace

MuteSoloSwitch::MuteSoloSwitch (const juce::String& name)
    : juce::Button (name)
{
    setButtonIntent (*this, ButtonIntent::toggle);
    setMouseClickGrabsKeyboardFocus (false);
}

void MuteSoloSwitch::setGround (std::optional<juce::Colour> colour)
{
    if (colour != ground)
    {
        ground = colour;
        repaint();
    }
}

void MuteSoloSwitch::show (std::optional<MuteSolo> state, const juce::String& title, const juce::String& tooltip)
{
    if (state == shown && title == getTitle() && tooltip == getTooltip())
        return;

    shown = state;
    setEnabled (shown.has_value());
    setTitle (title); // what screen readers say
    setTooltip (tooltip);
    repaint();
}

void MuteSoloSwitch::clicked (const juce::ModifierKeys& mods)
{
    if (! shown.has_value())
        return;

    // A click (or Space while it has the keyboard focus) mutes; a right-click solos, alone or, with Ctrl, along with others.
    if (! mods.isPopupMenu())
        toggleMute();
    else
        toggleSolo (! mods.isCommandDown());

    update();
}

void MuteSoloSwitch::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    if (shown.has_value())
        paintMuteSoloLight (g, *this, symbol, *shown, isHighlighted, isDown, ground);
}

//==============================================================================
TrackSwitch::TrackSwitch (ProjectContext& projectContext)
    : MuteSoloSwitch (words::trackSwitch::muteAndSolo),
      context (projectContext)
{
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

    if (state.has_value())
        show (state, words::trackSwitch::titled (describeState (*state)), describeSwitch (*state));
    else
        show (std::nullopt, words::trackSwitch::muteAndSolo, {});
}

juce::String TrackSwitch::getStateText() const
{
    return getShown().has_value() ? describeState (*getShown()) : juce::String();
}

void TrackSwitch::toggleMute()
{
    phazite::toggleMute (context, track);
}

void TrackSwitch::toggleSolo (bool alone)
{
    if (alone)
        phazite::toggleSoloAlone (context, track);
    else
        phazite::toggleSolo (context, track);
}

void paintMuteSoloLight (juce::Graphics& g, const juce::Component& component, TintedIcon& symbol, const MuteSolo& state, bool isHighlighted,
                         bool isDown, std::optional<juce::Colour> ground)
{
    paintPowerSymbol (g, component, symbol,
                      { .lit = ! state.muted,
                        .light = state.soloed ? SwitchLight::soloed : SwitchLight::on,
                        .lightAlpha = state.silencedBySolo && ! state.soloed ? SwitchTint::silenced : 1.0f,
                        .ringed = state.soloed,
                        .ground = ground,
                        .over = isHighlighted,
                        .down = isDown });
}
} // namespace phazite::ui
