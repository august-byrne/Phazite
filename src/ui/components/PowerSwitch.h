// SPDX-License-Identifier: AGPL-3.0-or-later
// An on/off switch that looks as a track's mute switch does (TrackSwitch.h), in every place where something is switched on or
// off (the owner, 2026-11-06: "all ON switches that we have right now should be unified to the same green toggle item that is
// used in the track lanes"): a device, in the Devices view and the mixer; a modulator; a part of a device, as a synth's LFO or
// a wavetable's oscillator; an EQ's band. The power symbol on a small key (the owner's choice, 2026-12-20, of the candidates
// painted in every look): a key, as every other toggle in each look is drawn, says it can be clicked, where a small light
// didn't; the power symbol says on and off, as Logic's and Cubase's device switches do. On, the key filled in the playing
// colour made deep enough to differ from it off by 3:1 in brightness, not by hue alone (ui/theme/Materials.h:
// getSwitchLitFill()), with nothing glowing, so that a column of keys on reads calm and the one off stands out as a gap; its
// symbol white on a fill deep enough for it in the light mode, dark on a lighter fill in the dark (getSwitchLitInk()). Off, the
// look's key at rest with the symbol in the ink of the surface it sits on. A click switches it; screen readers read it as a
// switch, on or off.
#pragma once

#include "ui/theme/Icons.h"
#include "ui/theme/Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
// What a switch's key shows: lit, as on (a device on, a track playing: the playing green) or soloed (the solo yellow), or its
// symbol faint by lightAlpha with the key out (a track others' solos silence: a key lit faintly read as neither); a ring round
// the key in the solo colour, lit or out (ringed: a soloed track's, its cue besides the hue); out, its symbol in the ink that
// reads on what it sits on (ground: a tinted place's colour, a selected track header's wash; else the surface, in the text
// colour), muted as a lamp's mark is, full under the pointer. Lit, its fill reads SwitchTint::litContrast on the ground too.
struct PowerSymbolState
{
    bool lit = false;
    SwitchLight light = SwitchLight::on;
    float lightAlpha = 1.0f;
    bool ringed = false;
    std::optional<juce::Colour> ground {};
    bool over = false, down = false;
};

// The key a switch draws in its bounds (a component's local bounds), on whole pixels in their middle, and the light a track's arm
// draws in bounds as large (ArmButton.h: paintArmLamp()), so that the two beside each other are one size: SwitchTint::key in a
// switch SwitchTint::trackHitSize large, SwitchTint::leastKey in a smaller one; odd, so that the symbol's upright stroke runs
// down the middle of a pixel. The whole bounds take clicks.
juce::Rectangle<int> getSwitchKey (juce::Rectangle<int> bounds);

// A switch drawn over the component's bounds: its key (getSwitchKey(); ui/theme/Materials.h: drawSwitchKey()) with the power
// symbol on it, SwitchTint::symbolInset inside its edges; with the keyboard's focus, an outline round the key (and round a
// soloed key's ring), the key its own size.
void paintPowerSymbol (juce::Graphics&, const juce::Component&, TintedIcon&, const PowerSymbolState&);

class PowerSwitch : public juce::Button
{
public:
    // Named for screen readers and tooltips ("On", or what it switches: "LFO on").
    PowerSwitch();
    explicit PowerSwitch (const juce::String& name);

    // The colour it sits on, where that isn't the surface, which its symbol and its lit key read against (a mixer strip's
    // plate). Set it again as the look changes.
    void setGround (std::optional<juce::Colour>);

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    TintedIcon symbol { Icon::power };
    std::optional<juce::Colour> ground;
};
} // namespace phazite::ui
