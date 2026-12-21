// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ParameterMuteSolo.h"
#include "ParameterControls.h"
#include "devices/core/DeviceInfo.h"
#include "devices/core/Values.h"
#include "ui/components/Controls.h"
#include "ui/theme/DesignTokens.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-devices.h>

#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices::parameterMuteSolo;
namespace switchWords = ::phazite::text::ui::components::trackSwitch;

namespace
{
    juce::String describeState (const MuteSolo& state, ParameterMuteSolo::Kind kind)
    {
        if (state.muted)
            return state.soloed ? switchWords::states::mutedAndSoloed : switchWords::states::muted;

        if (state.soloed)
            return switchWords::states::soloed;

        if (state.silencedBySolo)
            return kind == ParameterMuteSolo::Kind::pad ? words::pads::silencedBySolo : words::bands::silencedBySolo;

        return switchWords::states::playing;
    }

    juce::String describeSwitch (const MuteSolo& state, ParameterMuteSolo::Kind kind)
    {
        const auto pad = kind == ParameterMuteSolo::Kind::pad;

        if (state.muted && state.soloed)
            return pad ? words::pads::tooltips::mutedAndSoloed : words::bands::tooltips::mutedAndSoloed;

        if (state.muted)
            return pad ? words::pads::tooltips::muted : words::bands::tooltips::muted;

        if (state.soloed)
            return pad ? words::pads::tooltips::soloed : words::bands::tooltips::soloed;

        if (state.silencedBySolo)
            return pad ? words::pads::tooltips::silencedBySolo : words::bands::tooltips::silencedBySolo;

        return pad ? words::pads::tooltips::playing : words::bands::tooltips::playing;
    }

    std::string_view getID (const DeviceHandle& device, devices::DeviceParameter parameter)
    {
        const auto* info = findParameterInfo (device, parameter);
        return info != nullptr ? info->id : std::string_view();
    }
} // namespace

ParameterMuteSolo::ParameterMuteSolo (const DeviceHandle& handle, Kind k)
    : MuteSoloSwitch (switchWords::muteAndSolo),
      device (handle),
      kind (k)
{
    update();
}

void ParameterMuteSolo::setParameters (devices::DeviceParameter muteParameter, devices::DeviceParameter soloParameter,
                                       const std::vector<devices::DeviceParameter>& kindSolos, const juce::String& switched)
{
    name = switched;
    mute = getParameterOf (device, muteParameter);
    solo = getParameterOf (device, soloParameter);
    soloID = getID (device, soloParameter);
    solos.clear();
    soloIDs.clear();
    own = 0;
    [[maybe_unused]] auto found = false; // read by the assertion alone, which a release build leaves out

    for (const auto each : kindSolos)
    {
        if (each == soloParameter)
        {
            own = solos.size();
            found = true;
        }

        soloIDs.push_back (getID (device, each));
        solos.push_back (getParameterOf (device, each));
    }

    jassert (found); // its kind's solos hold its own
    shownOnce = false;
    update();
}

juce::PopupMenu ParameterMuteSolo::getParametersMenu()
{
    return makeParametersMenu ({ { words::menu::mute, &mute }, { words::menu::solo, &solo } }, *this);
}

void ParameterMuteSolo::setPlaysAlone (std::function<bool (size_t)> test, const juce::String& state, const juce::String& tip)
{
    playsAlone = std::move (test);
    stillState = state;
    stillTip = tip;
    shownOnce = false;
    update();
}

bool ParameterMuteSolo::countsSolo (size_t part) const
{
    return devices::isOn (solos[part].getValue()) && (playsAlone == nullptr || playsAlone (part));
}

void ParameterMuteSolo::showStill (bool isStill)
{
    if (std::exchange (still, isStill) == isStill)
        return;

    setAlpha (still ? SwitchTint::partOff : 1.0f);
    setWantsKeyboardFocus (! still);

    if (still && hasKeyboardFocus (false))
        giveAwayKeyboardFocus();
}

void ParameterMuteSolo::update()
{
    if (! mute.isValid() || ! solo.isValid())
    {
        shownOnce = false;
        show (std::nullopt, name.isEmpty() ? juce::String (switchWords::muteAndSolo) : juce::String (words::untitled (name)), {});
        return;
    }

    // A solo silences the others only where its part plays alone, as what is heard goes.
    MuteSolo state { devices::isOn (mute.getValue()), devices::isOn (solo.getValue()), false };
    const auto nowStill = playsAlone != nullptr && ! playsAlone (own);

    if (! nowStill && ! state.soloed && ! state.muted)
        for (size_t part = 0; part < solos.size(); ++part)
            state.silencedBySolo = state.silencedBySolo || (part != own && countsSolo (part));

    // Its words made again only as what it shows changes, not at every tick.
    if (shownOnce && nowStill == still && getShown() == state)
        return;

    shownOnce = true;
    showStill (nowStill);

    if (still)
        show (state, words::titled (name, stillState), stillTip);
    else
        show (state, words::titled (name, describeState (state, kind)), describeSwitch (state, kind));
}

void ParameterMuteSolo::clicked (const juce::ModifierKeys& mods)
{
    if (! still)
        MuteSoloSwitch::clicked (mods);
}

void ParameterMuteSolo::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    MuteSoloSwitch::paintButton (g, isHighlighted && ! still, isDown && ! still);
}

void ParameterMuteSolo::toggleMute()
{
    mute.setValue (devices::isOn (mute.getValue()) ? 0.0f : 1.0f);
}

void ParameterMuteSolo::toggleSolo (bool alone)
{
    if (alone)
        device.switchOnAlone (soloID, soloIDs);
    else
        solo.setValue (devices::isOn (solo.getValue()) ? 0.0f : 1.0f);
}
} // namespace phazite::ui
