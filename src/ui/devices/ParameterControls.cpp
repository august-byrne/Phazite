// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ParameterControls.h"
#include "DeviceLayout.h"
#include "devices/core/Values.h"
#include "model/base/Utf8.h"
#include "ui/components/ValueText.h"
#include "ui/components/WheelBurst.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    std::unique_ptr<juce::Label> makeLabel (const juce::String& text)
    {
        auto label = std::make_unique<juce::Label> (juce::String(), text);
        label->setJustificationType (juce::Justification::centred);
        label->setFont (juce::FontOptions (TextSize::small));
        label->setMinimumHorizontalScale (0.8f);
        // Its words centred in the column, with half the gap between neighbours at each side (JUCE gives 5 px), so that two long
        // names side by side keep Space::xs between them.
        label->setBorderSize ({ 1, Space::xs / 2, 1, Space::xs / 2 });
        label->setInterceptsMouseClicks (false, false);
        return label;
    }

    // A click on one of a choice's options, a button or a tab (ChoiceButtons, ChoiceTabs): picks it, as one undo step. A
    // right-click's showed the menu, and picks nothing. Compared without the modulation, as a click on a modulated switch is.
    void pickOption (ParameterHandle& parameter, const ParameterMenuClicks& menuClicks, int option)
    {
        if (! menuClicks.isMenuClick() && devices::choice<int> (parameter.getBaseValue() - parameter.getRange().start) != option)
        {
            WheelBurst::endAll(); // a choice made is a step of its own
            parameter.setValue (parameter.getRange().start + (float) option);
        }
    }
} // namespace

const devices::ParameterInfo* findParameterInfo (const DeviceHandle& device, devices::DeviceParameter parameter)
{
    const auto* info = device.getInfo();
    const auto index = parameter.getIndex();
    return info != nullptr && juce::isPositiveAndBelow (index, info->parameters.size()) ? &info->parameters[(size_t) index] : nullptr;
}

ParameterHandle getParameterOf (const DeviceHandle& device, devices::DeviceParameter parameter, const juce::String& undoName)
{
    const auto* info = findParameterInfo (device, parameter);
    jassert (info != nullptr || device.getInfo() == nullptr); // a place beyond the device's parameters
    return info != nullptr ? device.getParameter (info->id, undoName) : ParameterHandle();
}

std::vector<ParameterHandle> getAllParameters (const DeviceHandle& device, const devices::DeviceInfo& info)
{
    jassert (device.getInfo() == nullptr || device.getInfo() == &info); // the device's own description
    std::vector<ParameterHandle> handles;

    for (const auto& parameter : info.parameters)
        handles.push_back (device.getParameter (parameter.id));

    return handles;
}

std::vector<float> getDefaultValues (const devices::DeviceInfo& info)
{
    std::vector<float> values;

    for (const auto& parameter : info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

void readValues (const std::vector<ParameterHandle>& parameters, std::vector<float>& values)
{
    jassert (values.size() == parameters.size());

    for (size_t i = 0; i < parameters.size() && i < values.size(); ++i)
        if (parameters[i].isValid())
            values[i] = parameters[i].getValue();
}

juce::String describeParameter (const devices::ParameterInfo& parameter, const ParameterHandle&, const std::optional<juce::String>& help)
{
    // What it does first, where that is said.
    const auto does = help.has_value() ? *help : toString (parameter.help);
    const auto name = toString (parameter.name);

    // What it ranges over and where it starts: after what it does, as a sentence of its own.
    namespace ranges = words::parameterControls::ranges;
    namespace sentences = words::parameterControls::rangesAsSentence;
    const auto asSentence = does.isNotEmpty();
    const auto range = [&parameter, asSentence]() -> juce::String
    {
        if (parameter.unit == devices::Unit::choice)
        {
            juce::StringArray choices;

            for (const auto& choice : parameter.choices)
                choices.add (toString (choice));

            const auto first = devices::choice<int> (parameter.defaultValue - parameter.minimum);
            return juce::isPositiveAndBelow (first, choices.size())
                       ? juce::String (ranges::choicesFirst (text::joinList (choices), choices[first]))
                       : juce::String (text::joinList (choices));
        }

        if (parameter.unit == devices::Unit::toggle)
        {
            if (devices::isOn (parameter.defaultValue))
                return asSentence ? sentences::onAtFirst : ranges::onAtFirst;

            return asSentence ? sentences::offAtFirst : ranges::offAtFirst;
        }

        // As its knob writes its value (showAsParameter()).
        const auto low = formatParameterValue (parameter, parameter.minimum), high = formatParameterValue (parameter, parameter.maximum),
                   first = formatParameterValue (parameter, parameter.defaultValue);
        return asSentence ? juce::String (sentences::number (low, high, first)) : juce::String (ranges::number (low, high, first));
    }();

    if (! asSentence)
        return words::parameterControls::described (name, range);

    return words::parameterControls::describedWithHelp (name, does, range);
}

juce::String getShownName (const juce::String& name, const juce::String& partTitle)
{
    if (partTitle.isNotEmpty() && name.startsWith (partTitle + " "))
        return name.substring (partTitle.length() + 1);

    const auto first = partTitle.upToFirstOccurrenceOf (" ", false, false);

    if (first.isNotEmpty() && name.startsWith (first + " "))
        return name.fromFirstOccurrenceOf (" ", false, false);

    return name;
}

//==============================================================================
std::vector<juce::String> getOptionTexts (const devices::ParameterInfo& parameter)
{
    std::vector<juce::String> texts, numbers;
    juce::String unit;
    auto sameUnit = true;

    for (const auto& choice : parameter.choices)
    {
        const auto text = toString (choice);
        texts.push_back (text);
        const auto number = text.upToFirstOccurrenceOf (" ", false, false);
        const auto after = text.fromFirstOccurrenceOf (" ", false, false);

        if (numbers.empty())
            unit = after;

        sameUnit = sameUnit && after.isNotEmpty() && after == unit;
        numbers.push_back (number);
    }

    return sameUnit && ! numbers.empty() && areAllNumbers (numbers) ? numbers : texts;
}

bool areAllNumbers (const std::vector<juce::String>& texts)
{
    // not user text: the characters a number is written with
    return ! texts.empty()
           && std::all_of (texts.begin(), texts.end(), [] (const juce::String& text)
                           { return text.isNotEmpty() && text.containsAnyOf ("0123456789") && text.containsOnly ("0123456789.-+"); });
}

namespace
{
    juce::Font getNameFont()
    {
        return juce::Font (juce::FontOptions (TextSize::small));
    }

    int getTextWidth (const juce::Font& font, const juce::String& text)
    {
        return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (font, text)));
    }

    // A switch's width: its text in the buttons' size, with room either side for the margins the look gives it
    // (LookAndFeel::drawButtonText()) and some air.
    int getSwitchWidth (const juce::String& text)
    {
        return getTextWidth (juce::Font (juce::FontOptions (TextSize::body)), text) + 2 * Space::m;
    }

    // The widest of the values a knob shows over its travel, each digit as wide as the widest: what its value's line needs.
    int getWidestValue (Knob& knob)
    {
        auto widest = 0;
        constexpr int steps = 16;

        for (int i = 0; i <= steps; ++i)
        {
            auto text = knob.getTextFromValue (knob.proportionOfLengthToValue ((double) i / steps));

            for (const auto digit : juce::String ("123456789")) // not user text: digits, each written as the widest
                text = text.replaceCharacter (digit, '0');

            widest = std::max (widest, getTextWidth (getNameFont(), text));
        }

        return widest;
    }

    // What each of a choice's buttons says in the hint bar: the choice's description, as a list's.
    void setTooltips (ChoiceButtons& buttons, const juce::String& help)
    {
        for (int i = 0; i < buttons.getNumButtons(); ++i)
            buttons.getButton (i).setTooltip (help);
    }

    // Its components' and their children's wish for the keyboard's focus, kept while a control is still and given back after.
    void collectFocus (juce::Component& component, std::vector<std::pair<juce::Component::SafePointer<juce::Component>, bool>>& kept)
    {
        kept.emplace_back (&component, component.getWantsKeyboardFocus());

        for (auto* child : component.getChildren())
            collectFocus (*child, kept);
    }
} // namespace

// Over a control that is still, its name and its value: it takes their presses, drags and keys (a click on the value would
// type one), and lets the wheel through to what is behind; a right-click shows the parameter's menu, as on the control, and
// the hint bar reads the control's tooltip there.
class ParameterControls::Still : public juce::Component,
                                 public juce::TooltipClient
{
public:
    Still (ParameterHandle& handle, juce::Component& coveredControl)
        : menuClicks (*this, handle),
          covered (coveredControl)
    {
        setWantsKeyboardFocus (false);
    }

    juce::String getTooltip() override { return findTooltip (covered); }

private:
    ParameterMenuClicks menuClicks;
    juce::Component& covered;

    // A control's tooltip, or its first part's that has one (a choice's buttons').
    static juce::String findTooltip (juce::Component& component)
    {
        if (auto* client = dynamic_cast<juce::TooltipClient*> (&component))
            if (const auto tip = client->getTooltip(); tip.isNotEmpty())
                return tip;

        for (auto* child : component.getChildren())
            if (const auto tip = findTooltip (*child); tip.isNotEmpty())
                return tip;

        return {};
    }
};

struct ParameterControls::Control
{
    enum class Kind
    {
        knob,
        buttons,
        list,
        toggle
    };

    int parameter = -1; // its place among the device's
    Kind kind = Kind::knob;
    ParameterHandle handle; // for the menu over it while it is still
    std::unique_ptr<juce::Label> name, value;
    std::unique_ptr<Knob> knob;
    std::unique_ptr<juce::ComboBox> box;
    std::unique_ptr<ChoiceButtons> buttons;
    std::unique_ptr<ParameterSwitch> toggle;
    std::unique_ptr<ParameterAttachment> knobAttachment;
    std::unique_ptr<ChoiceAttachment> boxAttachment;
    int ownWidth = 0; // its cell's least

    ParameterEntry::Test doesSomething;
    bool still = false;
    std::unique_ptr<Still> stillCover;
    std::vector<std::pair<juce::Component::SafePointer<juce::Component>, bool>> keptFocus;

    std::unique_ptr<Control> other; // the parameter that shares its cell
    ParameterEntry::Test showsOther;
    bool otherShown = false;

    juce::Component* getComponent() const
    {
        return knob != nullptr      ? static_cast<juce::Component*> (knob.get())
               : box != nullptr     ? static_cast<juce::Component*> (box.get())
               : buttons != nullptr ? static_cast<juce::Component*> (buttons.get())
                                    : static_cast<juce::Component*> (toggle.get());
    }

    // Whether the mouse holds it now: pressed on it, its name, its value or its cover.
    bool isHeld() const
    {
        for (auto* each : { static_cast<juce::Component*> (name.get()), static_cast<juce::Component*> (value.get()), getComponent(),
                            static_cast<juce::Component*> (stillCover.get()) })
            if (each != nullptr && each->isMouseButtonDown (true))
                return true;

        return false;
    }

    void setVisible (bool shown)
    {
        for (auto* each : { static_cast<juce::Component*> (name.get()), static_cast<juce::Component*> (value.get()), getComponent() })
            if (each != nullptr)
                each->setVisible (shown);

        if (stillCover != nullptr)
            stillCover->setVisible (shown && still);
    }
};

int ParameterControls::getCellWidth (Size size)
{
    return (size == Size::large ? knobSize : compactKnobSize) + Space::m;
}

int ParameterControls::getCellHeight (Size size)
{
    return (size == Size::large ? knobSize : compactKnobSize) + 2 * labelLineHeight;
}

int ParameterControls::getShortRowHeight()
{
    return controlHeight + labelLineHeight;
}

std::unique_ptr<ParameterControls::Control> ParameterControls::makeControl (const DeviceHandle& device, const ParameterEntry& entry,
                                                                            const juce::String& dropFromNames)
{
    const auto* found = findParameterInfo (device, entry.parameter);

    if (found == nullptr)
    {
        jassertfalse; // the device has no such parameter
        return nullptr;
    }

    const auto& parameter = *found;
    const auto fullName = toString (parameter.name);
    auto handle = device.getParameter (parameter.id);
    const auto help = describeParameter (parameter, handle, entry.help);
    auto control = std::make_unique<Control>();
    control->parameter = entry.parameter.getIndex();
    control->handle = device.getParameter (parameter.id);
    control->doesSomething = entry.doesSomething;
    const auto shownName = entry.shownName.isNotEmpty() ? entry.shownName : getShownName (fullName, dropFromNames);
    const auto knob = size == Size::large ? knobSize : compactKnobSize;

    // A choice by its count: two to six options whose buttons fit in three cells as buttons, more numbers as a stepped knob,
    // the rest as a list.
    auto kind = parameter.unit == devices::Unit::toggle ? Control::Kind::toggle : Control::Kind::knob;
    const auto texts = parameter.unit == devices::Unit::choice
                           ? (entry.buttonTexts.empty() ? getOptionTexts (parameter) : entry.buttonTexts)
                           : std::vector<juce::String>();

    if (parameter.unit == devices::Unit::choice)
    {
        switch (entry.shown)
        {
            case ParameterEntry::Shown::buttons:
                kind = Control::Kind::buttons;
                break;
            case ParameterEntry::Shown::list:
                kind = Control::Kind::list;
                break;
            case ParameterEntry::Shown::steppedKnob:
                kind = Control::Kind::knob;
                break;
            case ParameterEntry::Shown::byCount:
            {
                const auto count = (int) texts.size();
                auto widest = 0;

                for (const auto& text : texts)
                    widest = std::max (widest, getTextWidth (juce::Font (juce::FontOptions (TextSize::body)), text));

                kind = count >= 2 && count <= 6 && count * (widest + 2 * Space::s) <= 3 * getCellWidth (size) ? Control::Kind::buttons
                       : count > 6 && areAllNumbers (texts)                                                   ? Control::Kind::knob
                                                                                                              : Control::Kind::list;
                break;
            }
        }
    }

    control->kind = kind;

    // Its name over nothing for a switch, whose button carries it; else in the line under the control.
    if (kind != Control::Kind::toggle)
    {
        control->name = makeLabel (shownName);
        addAndMakeVisible (*control->name);
    }

    switch (kind)
    {
        case Control::Kind::knob:
        {
            control->knob = std::make_unique<Knob> (fullName, parameter.defaultValue);
            showAsParameter (*control->knob, parameter);
            control->knobAttachment = std::make_unique<ParameterAttachment> (*control->knob);
            control->knobAttachment->setParameter (std::move (handle));
            control->knob->setTooltip (help);
            control->value = makeLabel ({});
            control->value->setTooltip (help);
            control->knob->setValueReadout (control->value.get()); // a click on the value types one there
            setThemeColour (*control->value, juce::Label::textColourId, &Palette::textMuted);
            addAndMakeVisible (*control->knob);
            addAndMakeVisible (*control->value);
            hasKnobs = true;
            control->ownWidth = std::max (
                { knob + Space::m, getTextWidth (getNameFont(), shownName) + Space::xs, getWidestValue (*control->knob) + Space::xs });
            break;
        }
        case Control::Kind::buttons:
        {
            control->buttons = std::make_unique<ChoiceButtons> (device, entry.parameter, ChoiceButtons::Direction::across,
                                                                std::vector<juce::String>(), texts);
            setTooltips (*control->buttons, help);
            addAndMakeVisible (*control->buttons);
            control->ownWidth =
                std::max (control->buttons->getCompactWidth() + Space::s, getTextWidth (getNameFont(), shownName) + Space::xs);
            break;
        }
        case Control::Kind::list:
        {
            control->box = std::make_unique<juce::ComboBox>();
            control->box->setTitle (fullName);
            control->boxAttachment = std::make_unique<ChoiceAttachment> (*control->box);
            control->boxAttachment->setParameter (std::move (handle));
            control->box->setTooltip (help);
            addAndMakeVisible (*control->box);
            auto longest = 0;

            for (const auto& choice : parameter.choices)
                longest = std::max (longest, getTextWidth (juce::Font (juce::FontOptions (TextSize::body)), toString (choice)));

            // The longest option where the list's label puts it (LookAndFeel::positionComboBoxText(): all but the chevron's
            // width, inside JUCE's label's own border), a pixel for rounding, and the gap between cells.
            control->ownWidth = std::max (longest + Space::xl + juce::Label().getBorderSize().getLeftAndRight() + 1 + Space::s,
                                          getTextWidth (getNameFont(), shownName) + Space::xs);
            break;
        }
        case Control::Kind::toggle:
        {
            control->toggle = std::make_unique<ParameterSwitch> (device, entry.parameter, shownName, help);
            addAndMakeVisible (*control->toggle);
            control->ownWidth = getSwitchWidth (shownName) + Space::s;
            break;
        }
    }

    if (control->doesSomething != nullptr)
    {
        control->stillCover = std::make_unique<Still> (control->handle, *control->getComponent());
        addChildComponent (*control->stillCover);
    }

    // The parameter that shares its cell, hidden until its test shows it.
    if (entry.other != nullptr)
    {
        control->other = makeControl (device, *entry.other, dropFromNames);
        control->showsOther = entry.showsOther;

        if (control->other != nullptr)
        {
            control->other->setVisible (false);
            control->ownWidth = std::max (control->ownWidth, control->other->ownWidth);
            control->other->ownWidth = control->ownWidth;
        }
    }

    return control;
}

ParameterControls::ParameterControls (const DeviceHandle& device, const std::vector<ParameterEntry>& entries, int numColumns, Size s,
                                      const juce::String& dropFromNames)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      columns (numColumns > 0 ? numColumns : std::max (1, (int) entries.size())),
      size (s)
{
    auto tested = false;

    for (const auto& entry : entries)
    {
        if (auto control = makeControl (device, entry, dropFromNames))
        {
            tested = tested || control->doesSomething != nullptr || control->showsOther != nullptr
                     || (control->other != nullptr && control->other->doesSomething != nullptr);
            controls.push_back (std::move (control));
        }
    }

    // The device's values, for the tests, where there are any.
    if (tested)
        if (const auto* info = device.getInfo())
        {
            allParameters = getAllParameters (device, *info);
            values = getDefaultValues (*info);
        }

    // Each column as wide as its widest control.
    std::vector<int> widths ((size_t) columns, 0);

    for (size_t i = 0; i < controls.size(); ++i)
        widths[i % (size_t) columns] = std::max (widths[i % (size_t) columns], getWidthOf (*controls[i]));

    for (const auto width : widths)
        preferredWidth += width;

    const auto rows = ((int) controls.size() + columns - 1) / columns;
    preferredHeight = rows * getRowHeight();
    setSize (preferredWidth, preferredHeight);
    refresh();
}

ParameterControls::~ParameterControls() = default;

int ParameterControls::getRowHeight() const
{
    return hasKnobs ? getCellHeight (size) : getShortRowHeight();
}

int ParameterControls::getWidthOf (const Control& control) const
{
    return control.ownWidth;
}

int ParameterControls::getDrawnWidth (const Control& control, int columnWidth) const
{
    const auto knob = size == Size::large ? knobSize : compactKnobSize;

    switch (control.kind)
    {
        case Control::Kind::knob:
            return knob;
        case Control::Kind::buttons:
            return std::min (columnWidth - Space::s, control.buttons->getCompactWidth());
        case Control::Kind::list:
            return columnWidth - Space::s;
        case Control::Kind::toggle:
            return std::min (columnWidth - Space::s, getSwitchWidth (control.toggle->getButtonText()));
    }

    return knob;
}

void ParameterControls::showParameters (const DeviceHandle& device, const std::vector<devices::DeviceParameter>& parameters,
                                        const std::vector<juce::String>& names,
                                        const std::vector<std::optional<devices::DeviceParameter>>& others)
{
    const auto show = [&device] (Control& control, devices::DeviceParameter shown, const juce::String& name)
    {
        const auto* found = findParameterInfo (device, shown);

        if (found == nullptr)
        {
            jassertfalse; // the device has no such parameter
            return;
        }

        const auto& parameter = *found;
        const auto fullName = toString (parameter.name);
        auto handle = device.getParameter (parameter.id);
        const auto help = describeParameter (parameter, handle);
        control.parameter = shown.getIndex();
        control.handle = device.getParameter (parameter.id);
        const auto named = name.isNotEmpty();

        if (named && control.name != nullptr)
            control.name->setText (name, juce::dontSendNotification);

        switch (control.kind)
        {
            case Control::Kind::list:
                jassert (parameter.unit == devices::Unit::choice);
                control.box->setTitle (fullName);
                control.box->setTooltip (help);
                control.boxAttachment->setParameter (std::move (handle));
                break;
            case Control::Kind::buttons:
                jassert (parameter.unit == devices::Unit::choice);
                control.buttons->showParameter (device, shown);
                setTooltips (*control.buttons, help);
                break;
            case Control::Kind::toggle:
                jassert (parameter.unit == devices::Unit::toggle);
                control.toggle->showParameter (device, shown, named ? name : control.toggle->getButtonText());
                control.toggle->setTooltip (help);
                break;
            case Control::Kind::knob:
                control.knob->setTitle (fullName);
                control.knob->setTooltip (help);
                control.value->setTooltip (help);
                control.knob->setDoubleClickReturnValue (true, parameter.defaultValue);
                showAsParameter (*control.knob, parameter);
                control.knobAttachment->setParameter (std::move (handle));
                break;
        }
    };

    for (size_t n = 0; n < controls.size() && n < parameters.size(); ++n)
    {
        auto& control = *controls[n];
        show (control, parameters[n], n < names.size() ? names[n] : juce::String());

        if (control.other != nullptr && n < others.size() && others[n].has_value())
            show (*control.other, *others[n], {});
    }

    refresh();
}

juce::Component* ParameterControls::findControl (devices::DeviceParameter parameter) const
{
    for (const auto& control : controls)
    {
        if (control->parameter == parameter.getIndex())
            return control->getComponent();

        if (control->other != nullptr && control->other->parameter == parameter.getIndex())
            return control->other->getComponent();
    }

    return nullptr;
}

bool ParameterControls::isStill (devices::DeviceParameter parameter) const
{
    for (const auto& control : controls)
    {
        if (control->parameter == parameter.getIndex())
            return control->still;

        if (control->other != nullptr && control->other->parameter == parameter.getIndex())
            return control->other->still;
    }

    return false;
}

void ParameterControls::showStill (Control& control, bool still)
{
    if (std::exchange (control.still, still) == still)
        return; // changed only as the answer does

    // Faint, its name and value too; its presses and keys taken.
    for (auto* each : { static_cast<juce::Component*> (control.name.get()), static_cast<juce::Component*> (control.value.get()),
                        control.getComponent() })
        if (each != nullptr)
            each->setAlpha (still ? SwitchTint::partOff : 1.0f);

    auto* component = control.getComponent();

    if (still)
    {
        control.keptFocus.clear();
        collectFocus (*component, control.keptFocus);

        for (auto& [each, wanted] : control.keptFocus)
            if (each != nullptr)
                each->setWantsKeyboardFocus (false);

        if (component->hasKeyboardFocus (true))
            component->giveAwayKeyboardFocus();
    }
    else
    {
        for (auto& [each, wanted] : control.keptFocus)
            if (each != nullptr)
                each->setWantsKeyboardFocus (wanted);

        control.keptFocus.clear();
    }

    if (control.stillCover != nullptr)
    {
        control.stillCover->setVisible (still && component->isVisible());
        control.stillCover->toFront (false);
    }
}

void ParameterControls::refresh()
{
    if (! allParameters.empty())
        readValues (allParameters, values);

    showValues (values);
}

void ParameterControls::refresh (const std::vector<float>& deviceValues)
{
    jassert (allParameters.empty() || deviceValues.size() == allParameters.size()); // every one of the device's values
    refreshedByOwner = true;
    showValues (deviceValues);
}

void ParameterControls::showValues (const std::vector<float>& deviceValues)
{
    // A control the mouse holds keeps how it shows (still or not, or which of its cell's two) until it is let go, so that what
    // a drag turns stays in view; the next refresh after shows the change.
    const auto update = [this, &deviceValues] (Control& control)
    {
        if (control.knobAttachment != nullptr)
        {
            control.knobAttachment->update();
            control.value->setText (control.knob->getTextFromValue (control.knob->getValue()), juce::dontSendNotification);
        }

        if (control.boxAttachment != nullptr)
            control.boxAttachment->update();

        if (control.doesSomething != nullptr && ! control.isHeld())
            showStill (control, ! control.doesSomething (deviceValues));
    };

    for (const auto& control : controls)
    {
        // Which of a shared cell's two shows: changed only as the answer does.
        if (control->other != nullptr && control->showsOther != nullptr && ! control->isHeld() && ! control->other->isHeld())
        {
            const auto otherNow = control->showsOther (deviceValues);

            if (std::exchange (control->otherShown, otherNow) != otherNow)
            {
                control->setVisible (! otherNow);
                control->other->setVisible (otherNow);
            }
        }

        update (*control);

        if (control->other != nullptr)
            update (*control->other);
    }
}

void ParameterControls::wrapWhereNarrow (bool shouldWrap)
{
    if (std::exchange (wraps, shouldWrap) != shouldWrap)
        resized();
}

int ParameterControls::getColumnsAt (int width, bool wrapping) const
{
    // Its own, where their knobs fit side by side or it doesn't wrap; else as many as fit, one at least.
    const auto knob = size == Size::large ? knobSize : compactKnobSize;
    const auto shown = std::max (1, std::min (columns, (int) controls.size()));
    return ! wrapping || shown * knob <= width ? columns : std::clamp (width / knob, 1, shown);
}

std::vector<int> ParameterControls::getWidthsAt (int width, int numColumns) const
{
    const auto knob = size == Size::large ? knobSize : compactKnobSize;
    std::vector<int> widths ((size_t) numColumns, 0);

    for (size_t i = 0; i < controls.size(); ++i)
        widths[i % (size_t) numColumns] = std::max (widths[i % (size_t) numColumns], getWidthOf (*controls[i]));

    const auto wanted = std::accumulate (widths.begin(), widths.end(), 0);

    // Spread across the width given, if wider than the grid.
    if (width >= wanted)
    {
        for (auto& each : widths)
            each += (width - wanted) / std::max (1, numColumns);

        return widths;
    }

    // Narrowed, if narrower: the widest columns first, down to the next widest, until the grid fits or each column that
    // holds a control is a knob wide, so that a column that needs less keeps what it needs as long as it can. A list, buttons
    // or a switch is drawn as narrow as its column, its words squeezed: the last resort.
    const auto held = std::min (numColumns, (int) controls.size());

    for (int c = held; c < numColumns; ++c)
        widths[(size_t) c] = 0;

    for (auto total = std::accumulate (widths.begin(), widths.end(), 0); total > width;)
    {
        const auto widest = std::max_element (widths.begin(), widths.end());

        if (*widest <= knob)
            break;

        --*widest;
        --total;
    }

    return widths;
}

int ParameterControls::getWholeColumnsAt (int width, bool wrapping) const
{
    const auto shown = std::max (1, std::min (columns, (int) controls.size()));

    if (! wrapping)
        return columns;

    for (auto n = shown; n > 1; --n)
    {
        std::vector<int> widths ((size_t) n, 0);

        for (size_t i = 0; i < controls.size(); ++i)
            widths[i % (size_t) n] = std::max (widths[i % (size_t) n], getWidthOf (*controls[i]));

        if (std::accumulate (widths.begin(), widths.end(), 0) <= width)
            return n == shown ? columns : n;
    }

    return 1;
}

int ParameterControls::getRowsHeight (int numColumns) const
{
    return ((int) controls.size() + numColumns - 1) / numColumns * getRowHeight();
}

int ParameterControls::getHeightForWidth (int width, bool wrapping) const
{
    return getRowsHeight (getColumnsAt (width, wrapping));
}

int ParameterControls::getHeightForWidth (int width) const
{
    return getHeightForWidth (width, wraps);
}

int ParameterControls::getPreferredHeightForWidth (int width) const
{
    return std::max (getHeightForWidth (width), getRowsHeight (getWholeColumnsAt (width, wraps)));
}

int ParameterControls::getHeightWhereWrapped (int width) const
{
    return getHeightForWidth (width, true);
}

void ParameterControls::placeControl (Control& control, juce::Rectangle<int> cell)
{
    // The control at the top of its cell (where a knob is in a grid of knobs), its name's line under it, and a knob's value
    // under that; a switch alone, its name on it.
    const auto knob = size == Size::large ? knobSize : compactKnobSize;
    auto top = cell.removeFromTop (hasKnobs ? knob : controlHeight);
    const auto drawn = getDrawnWidth (control, cell.getWidth());

    if (control.kind == Control::Kind::knob)
        control.knob->setBounds (top.withSizeKeepingCentre (knob, knob));
    else
        control.getComponent()->setBounds (top.withSizeKeepingCentre (drawn, controlHeight));

    // A name or a value as wide as its column, but no further than the grid's edge where its column reaches past it: its
    // words centred, and squeezed where they must be, in what is left.
    const auto label = [this] (juce::Rectangle<int> area) { return area.withRight (std::min (area.getRight(), getWidth())); };

    if (control.name != nullptr)
        control.name->setBounds (label (cell.removeFromTop (labelLineHeight)));

    if (control.value != nullptr)
        control.value->setBounds (label (cell.removeFromTop (labelLineHeight)));

    if (control.stillCover != nullptr)
    {
        auto covered = control.getComponent()->getBounds();

        for (const auto* line : { control.name.get(), control.value.get() })
            if (line != nullptr)
                covered = covered.getUnion (line->getBounds());

        control.stillCover->setBounds (covered);
    }
}

void ParameterControls::resized()
{
    const auto rowHeight = getRowHeight();
    // As many columns as fit whole where it has the height for them, else as many as their knobs fit.
    const auto whole = getWholeColumnsAt (getWidth(), wraps);
    const auto numColumns = getHeight() >= getRowsHeight (whole) ? whole : getColumnsAt (getWidth(), wraps);
    const auto widths = getWidthsAt (getWidth(), numColumns);

    for (size_t i = 0; i < controls.size(); ++i)
    {
        auto& control = *controls[i];
        const auto column = (int) (i % (size_t) numColumns), row = (int) (i / (size_t) numColumns);
        auto x = 0;

        for (int c = 0; c < column; ++c)
            x += widths[(size_t) c];

        const auto cell = juce::Rectangle<int> (x, row * rowHeight, widths[(size_t) column], rowHeight);
        placeControl (control, cell);

        if (control.other != nullptr)
            placeControl (*control.other, cell);
    }
}

//==============================================================================
ParameterSwitch::ParameterSwitch (const DeviceHandle& device, devices::DeviceParameter parameter, const juce::String& buttonText,
                                  const juce::String& tooltip)
    : juce::TextButton (buttonText),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    setButtonIntent (*this, ButtonIntent::toggle);
    if (const auto* info = findParameterInfo (device, parameter))
        setTitle (toString (info->name));

    setTooltip (tooltip);
    setClickingTogglesState (true);
    attachment.setParameter (getParameterOf (device, parameter));
}

ParameterSwitch::~ParameterSwitch() = default;

int ParameterSwitch::getPreferredWidth()
{
    return getBestWidthForHeight (controlHeight);
}

void ParameterSwitch::showParameter (const DeviceHandle& device, devices::DeviceParameter parameter, const juce::String& buttonText)
{
    if (const auto* info = findParameterInfo (device, parameter))
        setTitle (toString (info->name));

    setButtonText (buttonText);
    attachment.setParameter (getParameterOf (device, parameter));
}

//==============================================================================
namespace
{
    // A picture's room in an option of a choice (ChoiceButtons::Picture): an icon's width, as tall as small text.
    const auto pictureBox = juce::Rectangle<float> (0.0f, 0.0f, (float) Space::xl, TextSize::small);

    // An option of a choice drawn as a picture: its chip as the look paints a choice's option (LookAndFeel), the picture
    // centred on it in the colour the option's name would take.
    class PictureOption : public juce::TextButton
    {
    public:
        PictureOption (ChoiceButtons::Picture p, int o)
            : picture (std::move (p)),
              option (o)
        {
        }

        void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
        {
            getLookAndFeel().drawButtonBackground (g, *this, findColour (juce::TextButton::buttonColourId), isMouseOver, isMouseDown);
            const auto& p = getPalette (*this);
            const auto ink = getToggleState()
                                 ? getLitInk (getLook (*this), p,
                                              { .kind = LitKind::chosen, .intent = getButtonIntent (*this), .ink = getChoiceChip (p).ink })
                                 : findColour (juce::TextButton::textColourOffId);
            g.setColour (ink.withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
            g.strokePath (picture (option, pictureBox.withCentre (getLocalBounds().toFloat().getCentre())),
                          juce::PathStrokeType (iconLineWeight, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

    private:
        const ChoiceButtons::Picture picture;
        const int option;
    };
} // namespace

ChoiceButtons::ChoiceButtons (const DeviceHandle& device, devices::DeviceParameter choiceParameter, Direction d,
                              const std::vector<juce::String>& tooltips, const std::vector<juce::String>& shownTexts, Picture picture)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      parameter (getParameterOf (device, choiceParameter)),
      direction (d),
      pictures (picture != nullptr)
{
    const auto info = parameter.getInfo();

    if (! info.has_value())
        return;

    setTitle (toString (info->name));
    const auto count = (int) info->choices.size();

    for (int i = 0; i < count; ++i)
    {
        const auto choice = toString (info->choices[(size_t) i]);
        const auto shown = juce::isPositiveAndBelow (i, (int) shownTexts.size()) ? shownTexts[(size_t) i] : choice;
        auto& button = picture != nullptr ? *buttons.add (std::make_unique<PictureOption> (picture, i))
                                          : *buttons.add (std::make_unique<juce::TextButton> (shown));
        button.setTitle (words::parameterControls::choiceTitle (toString (info->name), choice));
        setButtonRole (button, ButtonRole::choiceOption); // in the one frame paint() draws round them all

        if (juce::isPositiveAndBelow (i, (int) tooltips.size()))
            button.setTooltip (tooltips[(size_t) i]);

        button.onClick = [this, i]
        {
            pickOption (parameter, menuClicks, i);
            refresh();
        };
        addAndMakeVisible (button);
    }

    refresh();
}

ChoiceButtons::~ChoiceButtons() = default;

int ChoiceButtons::getPreferredWidth() const
{
    if (pictures)
        return getCompactWidth();

    auto widest = 0;

    for (auto* button : buttons)
        widest = std::max (widest, button->getBestWidthForHeight (controlHeight));

    return direction == Direction::across      ? widest * buttons.size()
           : direction == Direction::twoAcross ? widest * std::min (2, buttons.size())
                                               : widest;
}

int ChoiceButtons::getCompactWidth() const
{
    auto widest = pictures ? (int) pictureBox.getWidth() : 0;

    for (auto* button : buttons)
        widest = std::max (widest, juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (
                                       juce::Font (juce::FontOptions (TextSize::body)), button->getButtonText()))));

    // The margins a button's text keeps at each side (LookAndFeel::drawButtonText()), at most Space::s.
    return (widest + 2 * Space::s) * buttons.size();
}

void ChoiceButtons::showParameter (const DeviceHandle& device, devices::DeviceParameter choiceParameter)
{
    parameter = getParameterOf (device, choiceParameter);
    const auto info = parameter.getInfo();

    if (! info.has_value())
        return;

    setTitle (toString (info->name));

    for (int i = 0; i < buttons.size() && i < (int) info->choices.size(); ++i)
        buttons[i]->setTitle (words::parameterControls::choiceTitle (toString (info->name), toString (info->choices[(size_t) i])));

    refresh();
}

int ChoiceButtons::getPreferredHeight() const
{
    return direction == Direction::across      ? controlHeight
           : direction == Direction::twoAcross ? controlHeight * ((buttons.size() + 1) / 2)
                                               : controlHeight * buttons.size();
}

void ChoiceButtons::refresh()
{
    const auto chosen = devices::choice<int> (parameter.getValue() - parameter.getRange().start);

    for (int i = 0; i < buttons.size(); ++i)
        buttons[i]->setToggleState (i == chosen, juce::dontSendNotification);
}

void ChoiceButtons::paint (juce::Graphics& g)
{
    paintChoiceFrame (g, *this, getChoiceFrame (*this).toFloat(), isEnabled() ? 1.0f : 0.5f);
}

void ChoiceButtons::resized()
{
    if (buttons.isEmpty())
        return;

    auto area = getLocalBounds();

    // In rows of two: the rows sharing the height, the two in a row its width, the second taking what the first leaves.
    if (direction == Direction::twoAcross)
    {
        const auto rows = (buttons.size() + 1) / 2;

        for (int row = 0; row < rows; ++row)
        {
            auto line = row + 1 < rows ? area.removeFromTop (area.getHeight() / (rows - row)) : area;
            auto* first = buttons[row * 2];
            auto* second = row * 2 + 1 < buttons.size() ? buttons[row * 2 + 1] : nullptr;
            first->setBounds (second != nullptr ? line.removeFromLeft (line.getWidth() / 2) : line);

            if (second != nullptr)
                second->setBounds (line);
        }

        return;
    }

    // Shared evenly, the last taking what is left; across, at most controlHeight tall, in the middle.
    if (direction == Direction::across)
        area = area.withSizeKeepingCentre (area.getWidth(), std::min (area.getHeight(), controlHeight));

    const auto count = buttons.size();
    const auto step = (direction == Direction::across ? area.getWidth() : area.getHeight()) / count;

    for (int i = 0; i < count; ++i)
    {
        auto* button = buttons[i];

        if (i + 1 == count)
            button->setBounds (area);
        else if (direction == Direction::across)
            button->setBounds (area.removeFromLeft (step));
        else
            button->setBounds (area.removeFromTop (step));
    }
}

//==============================================================================
namespace
{
    // One of a device's modes along its editor's top, as wide as its name in body text: an option of a choice, on its chip
    // while it is the one in effect (paintChoiceOption()), in the frame ChoiceTabs paints round them all.
    class ModeOption : public juce::Button
    {
    public:
        explicit ModeOption (const juce::String& name)
            : juce::Button (name)
        {
            setButtonIntent (*this, ButtonIntent::pick);
        }

        static juce::Font getFont() { return juce::Font (juce::FontOptions (TextSize::body)); }

        int getIdealWidth() const
        {
            return juce::roundToInt (juce::GlyphArrangement::getStringWidth (getFont(), getButtonText())) + 2 * TabTint::textInset;
        }

        void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
        {
            const auto& p = getPalette (*this);
            const auto alpha = isEnabled() ? 1.0f : 0.5f;
            const auto chip = getChoiceChip (p);
            paintChoiceOption (g, *this, getLocalBounds().toFloat(), chip, getToggleState(), isMouseOver, isMouseDown,
                               isDrawnFocused (*this), alpha);
            const auto ink =
                getLitInk (getLook (*this), p, { .kind = LitKind::chosen, .intent = getButtonIntent (*this), .ink = chip.ink });
            g.setColour ((getToggleState() ? ink : p.text).withMultipliedAlpha (alpha));
            g.setFont (getFont());
            g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, false);
        }
    };
} // namespace

ChoiceTabs::ChoiceTabs (const DeviceHandle& device, devices::DeviceParameter choiceParameter, const std::vector<juce::String>& tooltips)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      parameter (getParameterOf (device, choiceParameter))
{
    const auto info = parameter.getInfo();

    if (! info.has_value())
        return;

    setTitle (toString (info->name));

    for (int i = 0; i < (int) info->choices.size(); ++i)
    {
        const auto choice = toString (info->choices[(size_t) i]);
        auto& tab = *tabs.add (std::make_unique<ModeOption> (choice));
        tab.setTitle (words::parameterControls::choiceTitle (toString (info->name), choice));

        if (juce::isPositiveAndBelow (i, (int) tooltips.size()))
            tab.setTooltip (tooltips[(size_t) i]);

        tab.onClick = [this, i]
        {
            pickOption (parameter, menuClicks, i);
            refresh();
        };
        addAndMakeVisible (tab);
    }

    refresh();
}

ChoiceTabs::~ChoiceTabs() = default;

void ChoiceTabs::refresh()
{
    const auto now = devices::choice<int> (parameter.getValue() - parameter.getRange().start, std::max (1, tabs.size()));

    for (int i = 0; i < tabs.size(); ++i)
        tabs[i]->setToggleState (i == now, juce::dontSendNotification);

    if (now == chosen)
        return;

    chosen = now;

    if (onChange)
        onChange (chosen);
}

int ChoiceTabs::getIdealWidth() const
{
    auto width = 0;

    for (auto* tab : tabs)
        width += static_cast<ModeOption*> (tab)->getIdealWidth();

    return width;
}

void ChoiceTabs::paint (juce::Graphics& g)
{
    paintChoiceFrame (g, *this, getChoiceFrame (*this).toFloat(), isEnabled() ? 1.0f : 0.5f);
}

void ChoiceTabs::resized()
{
    // Each as wide as its name wants, from the left, side by side in one frame.
    auto area = getLocalBounds();

    for (auto* tab : tabs)
        tab->setBounds (area.removeFromLeft (std::min (static_cast<ModeOption*> (tab)->getIdealWidth(), area.getWidth())));
}
} // namespace phazite::ui
