// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's one switch for mute and solo (docs/design.md, section 8), in its playlist header, its mixer strip and the
// inspector: one switch, as FL Studio's mute switch is (the owner, 2026-11-01: separate M and S buttons took room and said the
// same twice), drawn as every on/off switch is (PowerSwitch.h: the power symbol on a small key, the owner's choice of
// 2026-12-20). Lit, the track plays: a click mutes it, the key going out, and another click plays it again. A right-click solos
// the track alone, as in FL Studio, and again unsolos it; Ctrl+right-click solos it along with the tracks soloed already. A
// soloed track's key is lit in the solo colour and ringed in it, the ring its cue besides the hue (ringed alone while the track
// is muted too). Soloing never changes the mute switches (FL Studio's solo does, a long-standing complaint): a track that other
// tracks' solos silence shows its key out and its symbol faint in the playing colour. Neither is an undo step, as in many DAWs.
// The key's fill tells the states apart as well as colour: lit, out, ringed, faint.
#pragma once

#include "model/base/IDs.h"
#include "model/mixer/MixerModel.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
// One key for mute and solo (paintMuteSoloLight()), whatever it switches: a track's (TrackSwitch), a container's chain's
// (ui/mixer/ContainerEditor.h), a drum pad's and a Multiband band's (ui/devices/ParameterMuteSolo.h). A click (or Space while
// it has the keyboard focus) mutes, and another plays again; a right-click solos it alone, and again unsolos it; Ctrl+right-
// click solos it along with those soloed already. What it switches, and the words it reads, are its kind's.
class MuteSoloSwitch : public juce::Button
{
public:
    explicit MuteSoloSwitch (const juce::String& name);

    virtual void update() = 0; // shows the state as it is now (show())

    // On a tinted place (a track's header), the colour under it: its symbol out takes the ink that reads there, and its lit
    // key's fill reads on it as on the surface; none elsewhere (a mixer strip, the inspector), where it sits on the surface.
    // The place sets it again as its tint changes.
    void setGround (std::optional<juce::Colour>);

    void clicked (const juce::ModifierKeys&) override;
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

protected:
    // What it shows (none: nothing to switch, disabled and blank), what screen readers say of it and its tooltip.
    void show (std::optional<MuteSolo>, const juce::String& title, const juce::String& tooltip);
    const std::optional<MuteSolo>& getShown() const noexcept { return shown; }

    virtual void toggleMute() = 0;
    virtual void toggleSolo (bool alone) = 0; // alone: alone, or unsoloed where it was soloed alone; else along with others

    // Button's other clicked(), which clicked (mods) would hide; protected, as Button has it, so that a switch below may name
    // it too (ParameterMuteSolo): private here, it would be beyond their reach, which GCC refuses.
    using juce::Button::clicked;

private:
    std::optional<MuteSolo> shown;
    std::optional<juce::Colour> ground;
    TintedIcon symbol { Icon::power };
};

class TrackSwitch : public MuteSoloSwitch
{
public:
    explicit TrackSwitch (ProjectContext&);

    void setTrack (TrackID); // an empty ID for none
    void update() override;  // shows the track's mute and solo as they are now

    // What it shows, in words, for the inspector beside it and for screen readers: "Playing", "Muted", "Soloed", "Muted
    // and soloed", or "Silent while other tracks are soloed"; nothing without a track.
    juce::String getStateText() const;

private:
    ProjectContext& context;
    TrackID track;

    void toggleMute() override;
    void toggleSolo (bool alone) override;
};

// A switch for mute and solo, a track's or a container's chain's (ui/mixer/ContainerEditor.h), as it shows a state
// (PowerSwitch.h: paintPowerSymbol()): its key lit in the playing colour, out while muted, lit in the solo colour and ringed in
// it while soloed (out and ringed while muted too), out with its symbol faint while others' solos silence it; a wash under the
// pointer; the focus outline while it is drawn with the keyboard's focus (ui::isDrawnFocused()). On a tinted place, ground is
// its colour (TrackSwitch::setGround()), else none: the surface; its symbol drawn in symbol, which the switch keeps.
void paintMuteSoloLight (juce::Graphics&, const juce::Component&, TintedIcon& symbol, const MuteSolo&, bool isHighlighted, bool isDown,
                         std::optional<juce::Colour> ground = std::nullopt);
} // namespace phazite::ui
