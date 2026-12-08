// SPDX-License-Identifier: AGPL-3.0-or-later
// What the editors of Phazite's own devices show of their devices' parameters (src/ui/devices/), compared with
// golden/editors/controls.txt: each mode's columns, each part's title and switch, and each control in order with the name
// shown for it, its parameter's ID and its kind, and whether its tooltip says more than the parameter's range. Editors
// name parameters by their devices' enums, and a number from another enum compiles: titles, tooltips and the tests'
// lookups all follow from the same number, so that a control showing another parameter shows here, and nowhere else.
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Devices.h"
#include "model/project/internal/Project.h"
#include "ui/components/Controls.h"
#include "ui/components/PowerSwitch.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/ParameterControls.h"

#include <map>

namespace
{
constexpr const char* aboutTheControls =
    "# What each editor of Phazite's own devices shows of its device's parameters (tests/GoldenEditorTests.cpp): its modes'\n"
    "# tabs, then each mode's columns, each part's title and switch, and each control in order: the name shown for it, its\n"
    "# parameter's ID, its kind, and what its tooltip says besides the parameter's range: help (the parameter's own), help\n"
    "# here (its editor's, in the parameter's place) or own tooltip (its editor's whole). A change here is a change to what an\n"
    "# editor shows: regenerate with PHAZITE_UPDATE_GOLDEN=1 and read the difference.\n";

juce::String toString (std::string_view text)
{
    return phazite::toString (text);
}

// What kind of control shows a parameter.
juce::String getKind (const juce::Component& control)
{
    if (dynamic_cast<const phazite::ui::Knob*> (&control) != nullptr)
        return "knob";

    if (dynamic_cast<const phazite::ui::ValueSlider*> (&control) != nullptr)
        return "slider";

    if (dynamic_cast<const juce::ComboBox*> (&control) != nullptr)
        return "list";

    if (dynamic_cast<const juce::ToggleButton*> (&control) != nullptr)
        return "switch";

    if (dynamic_cast<const phazite::ui::PowerSwitch*> (&control) != nullptr)
        return "part switch";

    if (dynamic_cast<const phazite::ui::ParameterSwitch*> (&control) != nullptr)
        return "button";

    if (dynamic_cast<const phazite::ui::ChoiceButtons*> (&control) != nullptr)
        return "buttons";

    if (dynamic_cast<const phazite::ui::ChoiceTabs*> (&control) != nullptr)
        return "tabs";

    return "picture";
}

// The name shown for a control: in a grid of controls, the label over its value; a button's text; else its title.
juce::String getShownName (juce::Component& control)
{
    if (auto* grid = dynamic_cast<phazite::ui::ParameterControls*> (control.getParentComponent()))
    {
        const auto index = grid->getIndexOfChildComponent (&control);

        if (auto* label = index > 0 ? dynamic_cast<juce::Label*> (grid->getChildComponent (index - 1)) : nullptr)
            return label->getText();
    }

    if (auto* button = dynamic_cast<juce::Button*> (&control); button != nullptr && button->getButtonText().isNotEmpty())
        return button->getButtonText();

    return control.getTitle();
}

// What a control's tooltip says besides its parameter's range, if anything.
juce::String describeHelp (juce::Component& control, const phazite::DeviceHandle& device, phazite::devices::DeviceParameter parameter)
{
    auto* client = dynamic_cast<juce::SettableTooltipClient*> (&control);
    const auto* info = phazite::ui::findParameterInfo (device, parameter);

    if (client == nullptr || info == nullptr || client->getTooltip().isEmpty())
        return {};

    const auto tooltip = client->getTooltip();
    const auto handle = phazite::ui::getParameterOf (device, parameter);
    const auto plain = phazite::ui::describeParameter (*info, handle, juce::String());

    if (tooltip == plain)
        return {};

    if (tooltip == phazite::ui::describeParameter (*info, handle))
        return "help";

    const auto range = plain.fromFirstOccurrenceOf (": ", false, false);

    if (tooltip.startsWith (toString (info->name) + ": ")
        && tooltip.endsWith (". " + range.substring (0, 1).toUpperCase() + range.substring (1)))
        return "help here";

    return "own tooltip";
}

void addTitledControls (juce::Component& component, juce::StringArray& lines)
{
    if (dynamic_cast<juce::Slider*> (&component) != nullptr || dynamic_cast<juce::ComboBox*> (&component) != nullptr
        || dynamic_cast<juce::ToggleButton*> (&component) != nullptr || dynamic_cast<phazite::ui::ChoiceButtons*> (&component) != nullptr)
    {
        lines.add ("    " + component.getTitle() + " | " + getKind (component));
        return;
    }

    for (auto* child : component.getChildren())
        addTitledControls (*child, lines);
}

void findGrids (juce::Component& component, std::vector<phazite::ui::ParameterControls*>& grids)
{
    if (auto* grid = dynamic_cast<phazite::ui::ParameterControls*> (&component))
        grids.push_back (grid);

    for (auto* child : component.getChildren())
        findGrids (*child, grids);
}

struct Describer
{
    const phazite::DeviceHandle& device;
    std::map<juce::Component*, int> parameters; // every control the editor has, by the device's enum

    juce::String describe (juce::Component& control) const
    {
        const auto parameter = findParameter (control);

        if (parameter < 0)
            return getShownName (control) + " | no parameter | " + getKind (control);

        auto line =
            getShownName (control) + " | " + toString (device.getInfo()->parameters[(size_t) parameter].id) + " | " + getKind (control);

        if (const auto help = describeHelp (control, device, phazite::devices::DeviceParameter::atIndex (parameter)); help.isNotEmpty())
            line << " | " << help;

        return line;
    }

    // The parameter a control shows; one the editor finds by another (a part switch of each mode for one parameter, the Age's),
    // by its title, the parameter's name.
    int findParameter (juce::Component& control) const
    {
        if (const auto found = parameters.find (&control); found != parameters.end())
            return found->second;

        const auto& all = device.getInfo()->parameters;

        for (size_t i = 0; i < all.size(); ++i)
            if (control.getTitle() == toString (all[i].name))
                return (int) i;

        return -1;
    }

    // The controls in a part's content, in the order of its children, depth first.
    void addControls (juce::Component& component, juce::StringArray& lines) const
    {
        if (parameters.count (&component) > 0)
        {
            lines.add ("    " + describe (component));
            return;
        }

        for (auto* child : component.getChildren())
            addControls (*child, lines);
    }
};

juce::StringArray describeEditor (const phazite::devices::DeviceInfo& info)
{
    auto song = phazite::createSong();
    const auto id = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], std::string (info.typeID).c_str());
    REQUIRE (id.isValid());
    const auto device = phazite::makeDeviceHandle (*song, id);
    auto editor = phazite::ui::createDeviceEditor (device);
    auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());
    REQUIRE (editor != nullptr);
    juce::StringArray lines;
    lines.add ("== " + toString (info.name) + " (" + toString (info.typeID) + ")");

    // An editor outside the editors' frame (the EQ's) finds no control by its parameter: its controls by their titles, which
    // are their parameters' names, and kinds, in the order of its children.
    if (base == nullptr)
    {
        lines.add ("an editor of its own: its controls by their titles");
        addTitledControls (*editor, lines);
        editor = nullptr;
        return lines;
    }

    // Every control, by the parameter it shows: each grid's (a parameter may show in several, one a mode), then those the
    // editor placed itself.
    Describer describer { device, {} };
    std::vector<phazite::ui::ParameterControls*> grids;
    findGrids (*editor, grids);

    for (int mode = 0; mode < base->getNumLayouts(); ++mode)
    {
        const auto& layout = base->getModeLayout (mode);

        for (int column = 0; column < layout.getNumColumns(); ++column)
            for (int part = 0; part < layout.getNumParts (column); ++part)
                if (auto* content = layout.getContent (column, part))
                    findGrids (*content, grids);
    }

    const auto count = (int) info.parameters.size();

    for (auto* grid : grids)
        for (int parameter = 0; parameter < count; ++parameter)
            if (auto* control = grid->findControl (phazite::devices::DeviceParameter::atIndex (parameter)))
                describer.parameters.emplace (control, parameter);

    for (int parameter = 0; parameter < count; ++parameter)
        if (auto* control = base->findControl (phazite::devices::DeviceParameter::atIndex (parameter)))
            describer.parameters.emplace (control, parameter);

    if (auto* tabs = base->getModeTabs())
        lines.add ("modes: " + describer.describe (*tabs));

    for (int mode = 0; mode < base->getNumLayouts(); ++mode)
    {
        if (auto* tabs = base->getModeTabs())
            lines.add ("-- mode " + juce::String (mode + 1) + ": " + tabs->getTab (mode).getButtonText());

        const auto& layout = base->getModeLayout (mode);

        for (int column = 0; column < layout.getNumColumns(); ++column)
        {
            lines.add ("column " + juce::String (column + 1));

            for (int part = 0; part < layout.getNumParts (column); ++part)
            {
                auto title = "  part: " + layout.getTitle (column, part);

                if (auto* partSwitch = layout.getTitleSwitch (column, part))
                    title << " [" << describer.describe (*partSwitch) << "]";

                lines.add (title);

                if (auto* content = layout.getContent (column, part))
                    describer.addControls (*content, lines);
            }
        }
    }

    editor = nullptr; // before its song
    return lines;
}
} // namespace

TEST_SUITE ("golden")
{
    TEST_CASE ("Golden editors: each editor of Phazite's own devices shows the same parameters, in the same places, by the same names")
    {
        juce::StringArray lines;

        for (const auto* info : phazite::getOwnDevices())
        {
            CAPTURE (std::string (info->name));
            lines.addArray (describeEditor (*info));
        }

        const auto text = juce::String (aboutTheControls) + lines.joinIntoString ("\n") + "\n";
        phazite::test::checkGoldenText ("editors/controls.txt", text, [] (const juce::String& expected, const juce::String& actual)
                                        { return phazite::test::compareLines (expected, actual, 40); });
    }
}
