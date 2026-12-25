// SPDX-License-Identifier: AGPL-3.0-or-later
// The inspector's page of a track, a folder or the master (InspectorPage.h): what a mixer strip shows of it, in the
// strip's own parts so that each looks and works the same in both (StripRows.h, DeviceSlots.h), with the values a strip has no
// room for written out, and what a strip leaves out: whether a folder mixes its tracks as a bus, and its automation. Its rows
// run as the sound does: what comes in, the effects, the volume and the pan, where it goes.
#pragma once

#include "DeviceSlots.h"
#include "InspectorPage.h"
#include "StripRows.h"
#include "model/mixer/MixerModel.h"
#include "ui/components/Controls.h"
#include "ui/components/FrozenButton.h"
#include "ui/components/TrackSwitch.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>

namespace phazite::ui
{
class CommandBridge;

class InspectorTrackPage : public InspectorPage
{
public:
    InspectorTrackPage (CommandBridge&, ProjectContext&, TrackID); // the master's by its track's ID (getMasterTrack())
    ~InspectorTrackPage() override;

    bool take (const Inspector::Target&) override;
    void refresh() override;
    void viewChanged() override { showLanesButton(); }
    void updateValues() override;

private:
    // A slider with its value at its right, in a column the page's sliders share.
    struct SliderRow : public juce::Component
    {
        SliderRow (juce::Component& slider, strip::ValueReadout& value);
        void resized() override;

        juce::Component& slider;
        strip::ValueReadout& value;
    };

    // Where the sound goes, as a strip has it at its foot: a row for each send, the output's under them, and beside that the
    // button that adds a send.
    struct OutputList : public juce::Component
    {
        OutputList (CommandBridge&, ProjectContext&);
        ~OutputList() override;

        void show (TrackID, const std::optional<Channel>&);
        void clear() { sends.clear(); } // for another channel, or another project's
        int getPreferredHeight() const;
        void resized() override;

        ProjectContext& context;
        TrackID track;
        strip::SendRows sends;
        strip::OutputRow output;
        IconButton addSend;
    };

    ProjectContext& context;
    TrackID track;
    bool isMaster = false;
    std::optional<Channel> channel;    // nothing for the master
    std::optional<MuteSolo> saidState; // what the line under its name says of its switch
    bool armed = false;                // as its input's row was shown
    int laidOutEffects = -1;           // how tall the effects were as the page was laid out last

    strip::InputButton input;
    DeviceSlots effects;
    juce::TextButton busButton;
    Fader volume;
    strip::PanControl pan;
    strip::ValueReadout volumeValue, panValue;
    SliderRow volumeRow { volume, volumeValue }, panRow { pan, panValue };
    ParameterAttachment volumeAttachment { volume }, panAttachment { pan.slider };
    OutputList outputs;
    juce::ComboBox modeBox;
    juce::TextButton lanesButton;
    FrozenButton frozen; // while the track is
    TrackSwitch muteSolo;

    void showTrack();
    void showAbout();
    void showBusButton();
    void showLanesButton();
};
} // namespace phazite::ui
