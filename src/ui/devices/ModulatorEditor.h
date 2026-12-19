// SPDX-License-Identifier: AGPL-3.0-or-later
// A modulator's editor (docs/design.md, section 10; roadmap step 2.3), which its chip in the Devices view pops out
// (ui/mixer/ModulatorSlots.h), on the device editors' frame (DeviceLayout, ParameterControls): its name and its On switch,
// then its pictures, taking the width (its output over the last seconds; a step sequencer's steps, drawn with the mouse; a
// breakpoint envelope's points, dragged and bent with the mouse or moved from the keyboard), then its parameters as a
// device's are, each by what it is (a choice of a few as buttons, of many as a list, a switch as a button) with its name and
// value under it; a breakpoint envelope's points are its picture's alone. A macro's is its one knob. It works through the
// model's ModulationModel.h and ParameterHandles, so the model owns every undo step.
#pragma once

#include "model/modulation/ModulationModel.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PowerSwitch.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace phazite::ui
{
class DeviceLayout;
class ParameterControls;

class ModulatorEditor : public juce::Component,
                        private DisplayTicker::Display
{
public:
    ModulatorEditor (ProjectContext&, ModulatorID);
    ~ModulatorEditor() override;

    ModulatorID getModulator() const noexcept { return modulator; }

    // A parameter's control, by its ID (a Knob, a ChoiceButtons, a juce::ComboBox or a ParameterSwitch); nullptr if the
    // editor has none.
    juce::Component* findControl (const juce::String& parameterID) const;

    void paint (juce::Graphics&) override;
    void resized() override;

    struct Scope;
    struct Steps;
    struct Breakpoints;

private:
    ProjectContext& context;
    const ModulatorID modulator;
    juce::Label title;
    PowerSwitch power; // a modulator's, not a macro's: on or off
    std::unique_ptr<Scope> scope;
    std::unique_ptr<Steps> steps;             // a step sequencer's
    std::unique_ptr<Breakpoints> breakpoints; // a breakpoint envelope's
    juce::StringArray parameterIDs;           // in the modulator's order, which the controls name them by
    std::unique_ptr<ParameterControls> controls;
    std::unique_ptr<DeviceLayout> layout;
    ParameterHandle rateType; // a modulator's with a rate: what its Rate is counted in

    int getTitleRowHeight() const; // its name's row and the gap under it; none for a macro's
    void showRateAsItPlays();
    bool isRateInHertz() const;

    void refresh();       // the output, the steps and the points, as they are now
    void tick() override; // refresh(), at each of the displays' ticks while it shows
};
} // namespace phazite::ui
