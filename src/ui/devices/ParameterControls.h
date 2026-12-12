// SPDX-License-Identifier: AGPL-3.0-or-later
// Controls for some of a device's parameters, as its editor shows them: a knob with its name and value under it for one
// that turns, a list for one that picks a choice, a switch for one that is on or off, in a grid of a given number of
// columns, in the order given. Knobs are compact (compactKnobSize), or large for a device's main controls. A name that
// starts with the part's title drops it ("Filter Cutoff" is "Cutoff" under "Filter"); the control's title, which screen
// readers read, keeps the whole name. The DisplayTicker shows changes made elsewhere (automation, undo). Given more width
// than its grid, its columns spread; given less (a dense editor's, the multiband's), they narrow alike, each at least as
// wide as its knob, names and values squeezed to fit; and where a control would still be drawn past its edge, the columns
// of switches alone give way further, down to a switch and a gap, then those wider than a knob (the lists'), down to a
// knob's width; a name or a value reaches no further than its edge. Narrower than its columns' knobs side by side (a
// third of the dock), one whose part makes room for it (wrapWhereNarrow()) wraps into as many columns as fit, in more rows
// (getHeightForWidth()); any other narrows only.
#pragma once

#include "devices/core/DeviceParameter.h"
#include "model/devices/DeviceHandle.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace phazite::ui
{
// Editors name a device's parameters as devices::DeviceParameter (devices/core/DeviceParameter.h): by the device's enum, or
// what the device's own function gives for one it works out (an EQ band's, a pad's), so that a field's enum or a plain number
// passed for one doesn't compile.

// The parameter at that place among the device's, and its description; nullptr for a place it hasn't.
const devices::ParameterInfo* findParameterInfo (const DeviceHandle&, devices::DeviceParameter);

// A handle to the parameter at that place among the device's; its changes are undo steps named "Change" and its name, or
// undoName. None for a device that isn't there, and none, asserting, for a place the device hasn't.
ParameterHandle getParameterOf (const DeviceHandle&, devices::DeviceParameter, const juce::String& undoName = {});

// Handles to every one of a device's parameters, in its description's order, so that the device's enum indexes them (as many
// with the device gone, each then of nothing); and their values, each its default until readValues() reads it.
std::vector<ParameterHandle> getAllParameters (const DeviceHandle&, const devices::DeviceInfo&);
std::vector<float> getDefaultValues (const devices::DeviceInfo&);

// Each parameter's value as it is now (with its modulation) into values, in the same order: a device's values as one list,
// read once a refresh, which a picture reads by the device's enum. One whose parameter isn't there (its device gone) keeps
// the value it had.
void readValues (const std::vector<ParameterHandle>&, std::vector<float>& values);

// A parameter in a grid of controls: by the device's enum; the name shown under its control, where not its own (less the
// part's title, getShownName()); and what it does there, where not what its description says (ParameterInfo::help), as a
// sentence's worth without its name or a full stop (empty: nothing).
struct ParameterEntry
{
    // From what a parameter is made of (the device's enum, or a DeviceParameter), so that a list of them is a list of the enum's.
    template <typename Named>
        requires std::convertible_to<Named, devices::DeviceParameter>
    ParameterEntry (Named named, juce::String nameShown = {}, std::optional<juce::String> helpThere = {})
        : parameter (named),
          shownName (std::move (nameShown)),
          help (std::move (helpThere))
    {
    }

    devices::DeviceParameter parameter;
    juce::String shownName;
    std::optional<juce::String> help;
};

class ParameterControls : public juce::Component,
                          private DisplayTicker::Display
{
public:
    enum class Size
    {
        compact,
        large
    };

    // The parameters, in a grid of columns (0 for one row of all of them). A name starting with dropFromNames drops it,
    // unless its entry gives the name to show under its control.
    ParameterControls (const DeviceHandle&, const std::vector<ParameterEntry>& parameters, int columns = 0, Size = Size::compact,
                       const juce::String& dropFromNames = {});
    ~ParameterControls() override;

    // The size it takes: its grid's.
    int getPreferredWidth() const noexcept { return preferredWidth; }
    int getPreferredHeight() const noexcept { return preferredHeight; }

    // Makes it wrap into more rows where its knobs don't fit side by side (or, with false, narrow only, as it starts): for a
    // part that is as tall as that at the width it is given (DeviceLayout::Part::heightsAt). Placed again where that changes.
    void wrapWhereNarrow (bool shouldWrap = true);

    // Its height at a width: its own, or taller where that width wraps it into more rows (wrapWhereNarrow()).
    int getHeightForWidth (int width) const;

    // Its height at a width where it wraps (as wrapWhereNarrow() makes it), whether or not it does now.
    int getHeightWhereWrapped (int width) const;

    // A parameter's control, by the device's enum: a Knob, a juce::ComboBox or a juce::ToggleButton; nullptr if it has none.
    juce::Component* findControl (devices::DeviceParameter) const;

    // Shows other parameters of the device in the same controls, in the same order, each of the same kind as the one it
    // replaces (the drum sampler's pad shown, say): each control then changes its new parameter, titled after it.
    void showParameters (const DeviceHandle&, const std::vector<devices::DeviceParameter>&);

    // Shows the values as they are now; the ticker does it.
    void refresh();

    void resized() override;

    static int getCellWidth (Size);
    static int getCellHeight (Size);

private:
    struct Control;

    std::vector<std::unique_ptr<Control>> controls;
    const int columns;
    const Size size;
    int preferredWidth = 0, preferredHeight = 0;
    bool wraps = false;

    int getWidthOf (const Control&) const;
    int getColumnsAt (int width, bool wrapping) const; // as many as fit there, knob by knob, up to its own
    int getHeightForWidth (int width, bool wrapping) const;
    std::vector<int> getWidthsAt (int width, int numColumns) const; // each column's, narrowed or spread to the width
    void tick() override { refresh(); }
};

// A parameter's name without the words before it that its part's title has already said.
juce::String getShownName (const juce::String& name, const juce::String& partTitle);

// What a parameter's control says in the hint bar (its tooltip): what it does, what it ranges over and where it starts, and
// for a knob how to work it. Every control of a device's parameter says it, the grid's and those an editor places itself.
// What it does is its description's help, or the help given, which stands in for it there (empty: nothing).
juce::String describeParameter (const devices::ParameterInfo&, const ParameterHandle&,
                                const std::optional<juce::String>& help = std::nullopt);

//==============================================================================
// A switch as a button with its text, down while the switch is on, for a row of a part's own controls (an FM operator's
// Fixed, the sampler's Reverse): a click switches it, as one undo step, and a right-click shows its menu (ToggleAttachment).
// Titled with the parameter's name; the DisplayTicker shows changes made elsewhere (automation, undo).
class ParameterSwitch : public juce::TextButton,
                        private DisplayTicker::Display
{
public:
    ParameterSwitch (const DeviceHandle&, devices::DeviceParameter, const juce::String& buttonText, const juce::String& tooltip);
    ~ParameterSwitch() override;

    int getPreferredWidth();

private:
    ToggleAttachment attachment { *this };

    void tick() override { attachment.update(); }
};

//==============================================================================
// A choice's options as buttons, side by side, one above another (a switch's positions) or two to a row, in one frame, the one
// chosen on its chip (paintChoiceFrame(), paintChoiceOption()): a click picks one, as one undo step, as a compressor's
// characters and a multiband's band modes are picked; a right-click on any shows the choice's menu (Automate, Modulate:
// makeParameterMenu()). The DisplayTicker shows changes made elsewhere (automation, undo).
class ChoiceButtons : public juce::Component,
                      private DisplayTicker::Display
{
public:
    enum class Direction
    {
        across,
        down,
        twoAcross // in rows of two, the first two over the next two
    };

    // Each option's tooltip, in the choice's order, when given; and the text each button shows, where shorter than its
    // choice's name (a slope's "24" for "24 dB"), which the buttons' titles keep.
    ChoiceButtons (const DeviceHandle&, devices::DeviceParameter, Direction = Direction::across,
                   const std::vector<juce::String>& tooltips = {}, const std::vector<juce::String>& shownTexts = {});
    ~ChoiceButtons() override;

    juce::Button& getButton (int index) { return *buttons[index]; }
    int getNumButtons() const noexcept { return buttons.size(); }

    // The size it takes: each button as wide as its text needs, controlHeight tall.
    int getPreferredWidth() const;
    int getPreferredHeight() const;

    // The button of the option chosen now lit; the ticker does it.
    void refresh();

    void paint (juce::Graphics&) override; // the frame round the options
    void resized() override;

private:
    ParameterHandle parameter;
    ParameterMenuClicks menuClicks { *this, parameter }; // a right-click on any button shows the choice's menu
    const Direction direction;
    juce::OwnedArray<juce::TextButton> buttons;

    void tick() override { refresh(); }
};

//==============================================================================
// A choice's options along the top of an editor, each as wide as its name, in one frame, the one chosen on its chip: a device's
// modes (DeviceEditorBase::setModes(); the compressor's Compress and Duck). A mode is a value of the device's sound, of which one
// is in effect, so it is drawn as a choice, not as tabs, though each mode shows parts of its own. A click picks one, as one undo
// step; onChange then says which, as it does for a change made elsewhere (an undo, automation), which the DisplayTicker brings
// in. A right-click on an option shows the choice's menu. Each option is titled with the choice's name and its own.
class ChoiceTabs : public juce::Component,
                   private DisplayTicker::Display
{
public:
    ChoiceTabs (const DeviceHandle&, devices::DeviceParameter, const std::vector<juce::String>& tooltips = {});
    ~ChoiceTabs() override;

    juce::Button& getTab (int index) { return *tabs[index]; }
    int getNumTabs() const noexcept { return tabs.size(); }

    // The option chosen, as it last showed it.
    int getChosen() const noexcept { return chosen; }

    // Called with the option chosen as it changes: by a click, or by a change made elsewhere at the ticker's next refresh.
    std::function<void (int)> onChange;

    static constexpr int height = 24; // as the dock's view tabs' veils are tall

    // Its option chosen now on its chip. The ticker does it.
    void refresh();

    void paint (juce::Graphics&) override; // the frame round the options
    void resized() override;

private:
    ParameterHandle parameter;
    ParameterMenuClicks menuClicks { *this, parameter }; // a right-click on any tab shows the choice's menu
    juce::OwnedArray<juce::Button> tabs;
    int chosen = -1;

    void tick() override { refresh(); }
};
} // namespace phazite::ui
