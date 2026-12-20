// SPDX-License-Identifier: AGPL-3.0-or-later
// One key for mute and solo (ui/components/TrackSwitch.h: MuteSoloSwitch) of a part of a device that plays beside others of
// its kind, as a track does beside the tracks: a drum pad among the pads, a Multiband band among the bands. It switches the
// device's own toggles for them (padNMute and padNSolo, lowMute and lowSolo), so that automation moves them as any parameter
// and each change is an undo step named as a change of it is; a right-click's solo alone sets the kind's solos in one
// (DeviceHandle::switchOnAlone()). While others of its kind are soloed and it isn't, its key shows it silent by their solos.
// A part that plays no sound of its own now (setPlaysAlone()) has a key that changes nothing heard: faint and still, saying
// why, its solo silencing none of the others; its toggles keep their values, which apply again once it plays alone.
#pragma once

#include "devices/core/DeviceParameter.h"
#include "model/devices/DeviceHandle.h"
#include "ui/components/TrackSwitch.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string_view>
#include <vector>

namespace phazite::ui
{
class ParameterMuteSolo : public MuteSoloSwitch
{
public:
    enum class Kind
    {
        pad,
        band
    };

    ParameterMuteSolo (const DeviceHandle&, Kind);

    // What it switches: its mute and its solo, and its kind's solos, its own among them; and the name of what it switches
    // ("Pad 38", "Low"), which its title says to screen readers.
    void setParameters (devices::DeviceParameter mute, devices::DeviceParameter solo, const std::vector<devices::DeviceParameter>& solos,
                        const juce::String& name);

    // Whether each part of its kind (by its place among the solos setParameters() took) plays a sound of its own now; without
    // it, each does. stillState is what screen readers say of the key while its part doesn't, stillTip its tooltip then.
    void setPlaysAlone (std::function<bool (size_t part)>, const juce::String& stillState, const juce::String& stillTip);

    bool isStill() const noexcept { return still; } // faint, taking no clicks, as its part plays nothing alone

    // Its toggles' parameter menus, Mute and Solo, each a submenu (makeParametersMenu()), for a right-click on the name
    // beside it: its own right-click solos, as a track's does.
    juce::PopupMenu getParametersMenu();

    void update() override; // reads its toggles and shows them, when they changed; its owner calls it at each tick

    void clicked (const juce::ModifierKeys&) override;
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    DeviceHandle device;
    Kind kind;
    juce::String name;
    ParameterHandle mute, solo;
    std::vector<ParameterHandle> solos; // the kind's solos, its own among them
    size_t own = 0;                     // its own's place among them
    std::string_view soloID;
    std::vector<std::string_view> soloIDs;
    std::function<bool (size_t)> playsAlone;
    juce::String stillState, stillTip;
    bool still = false;
    bool shownOnce = false; // update() has shown the toggles as they are, which it shows again only as they change

    bool countsSolo (size_t part) const;
    void showStill (bool);

    void toggleMute() override;
    void toggleSolo (bool alone) override;

    using MuteSoloSwitch::clicked;
};
} // namespace phazite::ui
