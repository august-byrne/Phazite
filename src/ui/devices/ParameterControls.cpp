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

ParameterSource::ParameterSource (const DeviceHandle& handle)
    : device (handle)
{
}

ParameterSource::ParameterSource (std::vector<devices::ParameterInfo> parameters, std::function<ParameterHandle (int)> handles)
    : infos (std::move (parameters)),
      handleAt (std::move (handles))
{
}

const devices::ParameterInfo* ParameterSource::findInfo (devices::DeviceParameter parameter) const
{
    if (device.has_value())
        return findParameterInfo (*device, parameter);

    const auto index = parameter.getIndex();
    return juce::isPositiveAndBelow (index, (int) infos.size()) ? &infos[(size_t) index] : nullptr;
}

ParameterHandle ParameterSource::getHandle (devices::DeviceParameter parameter) const
{
    if (device.has_value())
        return getParameterOf (*device, parameter);

    return findInfo (parameter) != nullptr && handleAt != nullptr ? handleAt (parameter.getIndex()) : ParameterHandle();
}

std::vector<ParameterHandle> ParameterSource::getAllHandles() const
{
    if (device.has_value())
    {
        const auto* info = device->getInfo();
        return info != nullptr ? getAllParameters (*device, *info) : std::vector<ParameterHandle>();
    }

    std::vector<ParameterHandle> handles;

    for (int i = 0; i < (int) infos.size(); ++i)
        handles.push_back (handleAt != nullptr ? handleAt (i) : ParameterHandle());

    return handles;
}

std::vector<float> ParameterSource::getDefaultValues() const
{
    if (device.has_value())
    {
        const auto* info = device->getInfo();
        return info != nullptr ? ui::getDefaultValues (*info) : std::vector<float>();
    }

    std::vector<float> values;

    for (const auto& parameter : infos)
        values.push_back (parameter.defaultValue);

    return values;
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
namespace
{
    // Whether every option's first word is a number, so that the buttons can show the numbers alone ("12", "24" for "12
    // dB/oct" and "24 dB/oct"), the unit said once by the control's name and help.
    bool areAllNumbers (const std::vector<juce::String>& texts)
    {
        // not user text: the characters a number is written with
        return ! texts.empty()
               && std::all_of (texts.begin(), texts.end(), [] (const juce::String& text)
                               { return text.isNotEmpty() && text.containsAnyOf ("0123456789") && text.containsOnly ("0123456789.-+"); });
    }
} // namespace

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

    // A list of a choice's names: its longest option where the list's label puts it (LookAndFeel::positionComboBoxText(): all
    // but the chevron's width, inside JUCE's label's own border), a pixel for rounding. A list with pictures shows them
    // where it is wider by their room (getListWidthFor()), its names alone where it isn't.
    int getNamesListWidth (const devices::ParameterInfo& parameter)
    {
        auto longest = 0;

        for (const auto& choice : parameter.choices)
            longest = std::max (longest, getTextWidth (juce::Font (juce::FontOptions (TextSize::body)), toString (choice)));

        return longest + Space::xl + juce::Label().getBorderSize().getLeftAndRight() + 1;
    }

    // A switch's width: its text in the buttons' size, with room either side for the margins the look gives it
    // (LookAndFeel::drawButtonText()) and some air.
    int getSwitchWidth (const juce::String& text)
    {
        return getTextWidth (juce::Font (juce::FontOptions (TextSize::body)), text) + 2 * Space::m;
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
        pictures, // a PictureChoice: picture buttons where its cell holds them, else a list with the pictures
        toggle
    };

    int parameter = -1; // its place among the device's
    Kind kind = Kind::knob;
    ParameterHandle handle; // for the menu over it while it is still
    std::unique_ptr<juce::Label> name, value;
    std::unique_ptr<Knob> knob;
    std::unique_ptr<PictureList> box; // a list, with pictures where its entry gives them
    std::unique_ptr<ChoiceButtons> buttons;
    std::unique_ptr<PictureChoice> pictures;
    std::unique_ptr<ParameterSwitch> toggle;
    std::unique_ptr<ParameterAttachment> knobAttachment;
    std::unique_ptr<ChoiceAttachment> boxAttachment;
    int ownWidth = 0;     // its cell's least
    int buttonsWidth = 0; // a pictured choice's cell where it shows its buttons (getWidthsAt() grants it from what is spare)
    int nameLeft = 0;     // what its name takes at its left, where a row of strips carries names
    bool stacked = false; // buttons one over the other in a knob's cell (ParameterEntry::Shown::buttonsDown)

    // In a table of strips, with its row shown alone (showRowAlone()): its column's name, on it (a strip's caption) or at its
    // left (sideName, a list's or buttons'), and what its cell then takes; a strip's with its name squeezed, beside the widest of
    // its values and beside its default.
    juce::String columnName;
    std::unique_ptr<juce::Label> sideName;
    int aloneWidth = 0, aloneLeast = 0, aloneLeastAtDefault = 0, aloneNameLeft = 0;

    ParameterEntry::Test doesSomething;
    bool still = false;
    std::unique_ptr<Still> stillCover;
    std::vector<std::pair<juce::Component::SafePointer<juce::Component>, bool>> keptFocus;

    std::unique_ptr<Control> other; // the parameter that shares its cell
    ParameterEntry::Test showsOther;
    bool otherShown = false;
    bool keepsName = false; // its name over a table's column, shown while the other shows in its place

    juce::Component* getComponent() const
    {
        return knob != nullptr       ? static_cast<juce::Component*> (knob.get())
               : box != nullptr      ? static_cast<juce::Component*> (box.get())
               : buttons != nullptr  ? static_cast<juce::Component*> (buttons.get())
               : pictures != nullptr ? static_cast<juce::Component*> (pictures.get())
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

        if (sideName != nullptr && ! shown)
            sideName->setVisible (false);

        if (stillCover != nullptr)
            stillCover->setVisible (shown && still);
    }
};

int ParameterControls::getCellWidth (Size size)
{
    switch (size)
    {
        case Size::large:
            return knobSize + Space::m;
        case Size::strip:
        case Size::namedStrip:
            return compactKnobSize + Space::xs;
        case Size::compact:
            break;
    }

    return compactKnobSize + Space::m;
}

int ParameterControls::getCellHeight (Size size)
{
    switch (size)
    {
        case Size::large:
            return knobSize + 2 * labelLineHeight;
        case Size::strip:
        case Size::namedStrip:
            return valueStripHeight;
        case Size::compact:
            break;
    }

    return compactKnobSize + 2 * labelLineHeight;
}

int ParameterControls::getKnobWidth() const noexcept
{
    return size == Size::large ? knobSize : compactKnobSize; // a strip is narrowed no further than a compact knob is wide
}

int ParameterControls::getGap() const noexcept
{
    return isStrips() ? Space::xs : Space::s;
}

int ParameterControls::getNamesHeight() const
{
    if (size != Size::strip)
        return 0;

    for (const auto& control : controls)
        if (control->name != nullptr)
            return labelLineHeight;

    return 0;
}

int ParameterControls::getShortRowHeight()
{
    return controlHeight + labelLineHeight;
}

std::unique_ptr<ParameterControls::Control> ParameterControls::makeControl (const ParameterSource& device, const ParameterEntry& entry,
                                                                            const juce::String& dropFromNames, bool namedAbove)
{
    const auto* found = device.findInfo (entry.parameter);

    if (found == nullptr)
    {
        jassertfalse; // the device has no such parameter
        return nullptr;
    }

    const auto& parameter = *found;
    const auto fullName = toString (parameter.name);
    auto handle = device.getHandle (entry.parameter);
    const auto help = describeParameter (parameter, handle, entry.help);
    auto control = std::make_unique<Control>();
    control->parameter = entry.parameter.getIndex();
    control->handle = device.getHandle (entry.parameter);
    control->doesSomething = entry.doesSomething;
    const auto shownName = entry.shownName.isNotEmpty() ? entry.shownName : getShownName (fullName, dropFromNames);
    const auto knob = getKnobWidth();
    const auto gap = getGap();

    // A choice by its count: a scale (ParameterInfo::choicesAreAScale) as buttons where its options are two or three and
    // fit, else as a stepped knob; any other choice as buttons where its options are two to six and fit in three cells, else
    // as a list.
    auto kind = parameter.unit == devices::Unit::toggle ? Control::Kind::toggle : Control::Kind::knob;
    const auto texts = parameter.unit == devices::Unit::choice
                           ? (entry.buttonTexts.empty() ? getOptionTexts (parameter) : entry.buttonTexts)
                           : std::vector<juce::String>();

    if (parameter.unit == devices::Unit::choice)
    {
        switch (entry.shown)
        {
            case ParameterEntry::Shown::buttons:
            case ParameterEntry::Shown::buttonsByText:
            case ParameterEntry::Shown::buttonsDown:
                kind = Control::Kind::buttons;
                break;
            case ParameterEntry::Shown::list:
                kind = Control::Kind::list;
                break;
            case ParameterEntry::Shown::pictures:
                kind = Control::Kind::pictures;
                break;
            case ParameterEntry::Shown::byCount:
            {
                const auto count = (int) texts.size();
                auto widest = 0;

                for (const auto& text : texts)
                    widest = std::max (widest, getTextWidth (juce::Font (juce::FontOptions (TextSize::body)), text));

                const auto fits = count * (widest + 2 * Space::s) <= 3 * getCellWidth (size);

                if (parameter.choicesAreAScale)
                    kind = count <= 3 && fits ? Control::Kind::buttons : Control::Kind::knob;
                else
                    kind = count >= 2 && count <= 6 && fits ? Control::Kind::buttons : Control::Kind::list;

                break;
            }
        }
    }

    control->kind = kind;
    control->stacked = kind == Control::Kind::buttons && entry.shown == ParameterEntry::Shown::buttonsDown;
    jassert (! control->stacked || ((size == Size::compact || size == Size::large) && texts.size() == 2));

    // Its name over nothing for a switch, whose button carries it; else in the line under the control. In a table of strips,
    // over its column for its first row's alone; a strip that carries its name, on it, and a list or buttons, left of them.
    const auto namedOnStrip = size == Size::namedStrip && kind == Control::Kind::knob;
    const auto hasNameLine =
        entry.named && kind != Control::Kind::toggle && ! control->stacked && ! namedOnStrip && (size != Size::strip || namedAbove);
    const auto nameWidth = hasNameLine ? getTextWidth (getNameFont(), shownName) + Space::xs : 0;
    const auto nameLeft = size == Size::namedStrip ? nameWidth : 0; // what a name left of its control takes of the cell

    if (hasNameLine)
    {
        control->name = makeLabel (shownName);

        if (size == Size::namedStrip)
        {
            control->name->setJustificationType (juce::Justification::centredLeft);
            control->name->setBorderSize ({ 1, 0, 1, Space::xs });
            setThemeColour (*control->name, juce::Label::textColourId, &Palette::textMuted);
            control->nameLeft = nameLeft;
        }

        addAndMakeVisible (*control->name);
    }

    switch (kind)
    {
        case Control::Kind::knob:
        {
            if (isStrips())
            {
                auto strip = std::make_unique<ValueStrip> (fullName, parameter.defaultValue);

                if (namedOnStrip)
                    strip->setCaption (shownName);

                showAsParameter (*strip, parameter);
                control->knobAttachment = std::make_unique<ParameterAttachment> (*strip);
                control->knobAttachment->setParameter (std::move (handle));
                strip->refreshValue();
                control->ownWidth = std::max (strip->getPreferredWidth(), nameWidth) + gap; // as its parameter writes its values

                if (size == Size::strip)
                {
                    strip->setCaption (shownName);
                    control->aloneWidth = strip->getPreferredWidth() + gap;
                    control->aloneLeast = strip->getLeastWidth() + gap;
                    control->aloneLeastAtDefault = strip->getLeastWidthAtDefault() + gap;
                    strip->setCaption ({});
                }
                control->knob = std::move (strip);
                control->knob->setTooltip (help);
                addAndMakeVisible (*control->knob);
                hasKnobs = true;
                break;
            }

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
            control->ownWidth = std::max ({ knob + Space::m, getTextWidth (getNameFont(), shownName) + Space::xs,
                                            getWidestValueWidth (*control->knob, getNameFont()) + Space::xs });
            break;
        }
        case Control::Kind::buttons:
        {
            control->buttons = std::make_unique<ChoiceButtons> (device, entry.parameter,
                                                                entry.shown == ParameterEntry::Shown::buttonsByText
                                                                    ? ChoiceButtons::Direction::acrossByText
                                                                : control->stacked ? ChoiceButtons::Direction::down
                                                                                   : ChoiceButtons::Direction::across,
                                                                entry.tooltips, texts, entry.picture);

            if (entry.tooltips.empty())
                setTooltips (*control->buttons, help);

            addAndMakeVisible (*control->buttons);
            control->ownWidth = size == Size::namedStrip ? nameLeft + control->buttons->getCompactWidth() + gap
                                                         : std::max (control->buttons->getCompactWidth() + gap, nameWidth);
            control->aloneWidth = control->buttons->getCompactWidth() + gap;
            break;
        }
        case Control::Kind::list:
        {
            control->box = std::make_unique<PictureList> (entry.picture);
            control->box->setTitle (fullName);
            control->boxAttachment = std::make_unique<ChoiceAttachment> (*control->box);
            control->boxAttachment->setParameter (std::move (handle));
            control->box->setTooltip (help);
            addAndMakeVisible (*control->box);
            const auto listWidth = getNamesListWidth (parameter);
            control->ownWidth = size == Size::namedStrip ? nameLeft + listWidth + gap : std::max (listWidth + gap, nameWidth);
            control->aloneWidth = listWidth + gap;
            break;
        }
        case Control::Kind::pictures:
        {
            // As wide as a list of its names, so that pictures change nothing of the layout: its buttons where its cell has
            // the room for them, else its list, with the pictures where the cell has the room for them too.
            control->pictures = std::make_unique<PictureChoice> (device, entry.parameter, entry.picture);
            control->pictures->setTooltip (help);
            addAndMakeVisible (*control->pictures);
            const auto listWidth = getNamesListWidth (parameter);
            control->ownWidth = size == Size::namedStrip ? nameLeft + listWidth + gap : std::max (listWidth + gap, nameWidth);
            control->aloneWidth = listWidth + gap;
            control->buttonsWidth = std::max (control->ownWidth, nameLeft + control->pictures->getButtonsWidth() + gap);
            break;
        }
        case Control::Kind::toggle:
        {
            control->toggle = std::make_unique<ParameterSwitch> (device, entry.parameter, shownName, help);
            addAndMakeVisible (*control->toggle);
            control->ownWidth = getSwitchWidth (shownName) + gap;
            break;
        }
    }

    // In a table of strips, what its cell takes with its row alone: a list or buttons named at its left.
    if (size == Size::strip)
    {
        control->columnName = shownName;

        if (kind == Control::Kind::list || kind == Control::Kind::buttons || kind == Control::Kind::pictures)
        {
            control->sideName = makeLabel (shownName);
            control->sideName->setJustificationType (juce::Justification::centredLeft);
            control->sideName->setBorderSize ({ 1, 0, 1, Space::xs });
            setThemeColour (*control->sideName, juce::Label::textColourId, &Palette::textMuted);
            addChildComponent (*control->sideName);
            control->aloneNameLeft = getTextWidth (getNameFont(), shownName) + Space::xs;
            control->aloneWidth += control->aloneNameLeft;
        }
        else if (kind == Control::Kind::toggle)
        {
            control->aloneWidth = control->ownWidth;
        }
    }
    else
    {
        control->aloneWidth = control->ownWidth;
    }

    if (control->doesSomething != nullptr)
    {
        control->stillCover = std::make_unique<Still> (control->handle, *control->getComponent());
        addChildComponent (*control->stillCover);
    }

    // The parameter that shares its cell, hidden until its test shows it. Over a table, the column keeps its first row's
    // name whichever of the two shows there, as the other rows show either.
    if (entry.other != nullptr)
    {
        const auto keepsName = size == Size::strip && control->name != nullptr;
        control->keepsName = keepsName;
        control->other = makeControl (device, *entry.other, dropFromNames, namedAbove && ! keepsName);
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

ParameterControls::ParameterControls (const ParameterSource& device, const std::vector<ParameterEntry>& entries, int numColumns, Size s,
                                      const juce::String& dropFromNames)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      columns (numColumns > 0 ? numColumns : std::max (1, (int) entries.size())),
      size (s)
{
    auto tested = false;

    for (const auto& entry : entries)
    {
        // In a table of strips, the first row's names stand over their columns.
        if (auto control = makeControl (device, entry, dropFromNames, size != Size::strip || (int) controls.size() < columns))
        {
            tested = tested || control->doesSomething != nullptr || control->showsOther != nullptr
                     || (control->other != nullptr && control->other->doesSomething != nullptr);
            controls.push_back (std::move (control));
        }
    }

    // The device's values, for the tests, where there are any.
    if (tested)
    {
        allParameters = device.getAllHandles();
        values = device.getDefaultValues();
    }

    // Each column as wide as its widest control.
    std::vector<int> widths ((size_t) columns, 0);

    for (size_t i = 0; i < controls.size(); ++i)
        widths[i % (size_t) columns] = std::max (widths[i % (size_t) columns], getWidthOf (*controls[i]));

    for (const auto width : widths)
        preferredWidth += width;

    preferredHeight = getRowsHeight (columns);
    setSize (preferredWidth, preferredHeight);
    refresh();
}

ParameterControls::~ParameterControls() = default;

int ParameterControls::getRowHeight() const
{
    if (isStrips())
        return valueStripHeight;

    return hasKnobs ? getCellHeight (size) : getShortRowHeight();
}

int ParameterControls::getWidthOf (const Control& control) const
{
    return control.ownWidth;
}

int ParameterControls::getDrawnWidth (const Control& control, int columnWidth) const
{
    const auto knob = getKnobWidth();
    const auto gap = getGap();

    switch (control.kind)
    {
        case Control::Kind::knob:
            return isStrips() ? columnWidth - gap : knob;
        case Control::Kind::buttons:
            return std::min (columnWidth - gap, control.buttons->getCompactWidth());
        case Control::Kind::list:
        case Control::Kind::pictures:
            return columnWidth - gap;
        case Control::Kind::toggle:
            return std::min (columnWidth - gap, getSwitchWidth (control.toggle->getButtonText()));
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

        if (auto* strip = dynamic_cast<ValueStrip*> (control.knob.get()); named && strip != nullptr && strip->getCaption().isNotEmpty())
            strip->setCaption (name);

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
            case Control::Kind::pictures:
                jassert (parameter.unit == devices::Unit::choice);
                control.pictures->showParameter (device, shown);
                control.pictures->setTooltip (help);
                break;
            case Control::Kind::toggle:
                jassert (parameter.unit == devices::Unit::toggle);
                control.toggle->showParameter (device, shown, named ? name : control.toggle->getButtonText());
                control.toggle->setTooltip (help);
                break;
            case Control::Kind::knob:
                control.knob->setTitle (fullName);
                control.knob->setTooltip (help);

                if (control.value != nullptr)
                    control.value->setTooltip (help);

                control.knob->setDoubleClickReturnValue (true, parameter.defaultValue);
                showAsParameter (*control.knob, parameter);
                control.knobAttachment->setParameter (std::move (handle));

                if (auto* strip = dynamic_cast<ValueStrip*> (control.knob.get()))
                    strip->refreshValue();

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

juce::String ParameterControls::getNameOf (const juce::Component& component) const
{
    const auto nameOf = [] (const Control& control)
    {
        if (control.name != nullptr)
            return control.name->getText();

        return control.sideName != nullptr && control.sideName->isVisible() ? control.sideName->getText() : juce::String();
    };

    for (const auto& control : controls)
    {
        if (control->getComponent() == &component)
            return nameOf (*control);

        if (control->other != nullptr && control->other->getComponent() == &component)
            return nameOf (*control->other);
    }

    return {};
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

            if (control.value != nullptr)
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

                if (control->keepsName && ! rowAlone.has_value())
                    control->name->setVisible (true);
            }
        }

        update (*control);

        if (control->other != nullptr)
            update (*control->other);
    }
}

void ParameterControls::wrapWhereNarrow (bool shouldWrap)
{
    jassert (! shouldWrap || size != Size::strip); // a table's columns stay as they are named

    if (std::exchange (wraps, shouldWrap) != shouldWrap)
        resized();
}

void ParameterControls::spreadStrips (bool shouldSpread)
{
    jassert (! shouldSpread || size == Size::namedStrip); // a table's columns stay at their names' widths

    if (std::exchange (stripsSpread, shouldSpread) != shouldSpread)
        resized();
}

void ParameterControls::alignColumnsWith (const ParameterControls& above)
{
    jassert (&above != this && above.alignedWith != this && ! isStrips()); // a grid of cells under another's
    alignedWith = &above;
    resized();
}

void ParameterControls::setRowHeads (std::vector<juce::Component*> heads, int width)
{
    jassert (isStrips()); // a table's rows, or a row of strips that carry their names

    preferredWidth -= rowHeadWidth;
    rowHeads.clear();

    for (auto* head : heads)
    {
        rowHeads.emplace_back (head);
        addAndMakeVisible (*head);
    }

    rowHeadWidth = heads.empty() ? 0 : width + getGap();
    preferredWidth += rowHeadWidth;
    resized();
}

int ParameterControls::getColumnsAt (int width, bool wrapping) const
{
    // Its own, where their knobs fit side by side or it doesn't wrap; else as many as fit, one at least.
    const auto knob = getKnobWidth();
    const auto shown = std::max (1, std::min (columns, (int) controls.size()));
    return ! wrapping || shown * knob <= width ? columns : std::clamp (width / knob, 1, shown);
}

std::vector<int> ParameterControls::getWidthsAt (int width, int numColumns) const
{
    const auto knob = getKnobWidth();
    std::vector<int> widths ((size_t) numColumns, 0);

    for (size_t i = 0; i < controls.size(); ++i)
        widths[i % (size_t) numColumns] = std::max (widths[i % (size_t) numColumns], getWidthOf (*controls[i]));

    const auto wanted = std::accumulate (widths.begin(), widths.end(), 0);

    // Spread across the width given, if wider than the grid; a table of strips keeps its columns' own widths, at the left,
    // the width to spare its owner's (a picture's), unless it spreads (spreadStrips()).
    if (width >= wanted && isStrips() && ! stripsSpread)
        return widths;

    // Under another grid (alignColumnsWith()), as its columns spread, where both show all their columns in one row there and
    // each of its own fits.
    if (alignedWith != nullptr && numColumns == columns && alignedWith->columns == columns && width >= wanted
        && width >= alignedWith->getPreferredWidth())
    {
        const auto others = alignedWith->getWidthsAt (width, columns);
        auto fits = true;

        for (size_t c = 0; c < widths.size(); ++c)
            fits = fits && widths[c] <= others[c];

        if (fits)
            return others;
    }

    // Else across the columns that hold a control; one more than its controls (an aligned grid's) stays empty. Then a
    // pictured choice's column that is narrower than its buttons takes what they need from what the columns beside it were
    // given (grantButtonsWidths()).
    if (width >= wanted)
    {
        const auto own = widths;
        const auto holding = std::max (1, std::min (numColumns, (int) controls.size()));

        for (int c = 0; c < holding; ++c)
            widths[(size_t) c] += (width - wanted) / holding;

        grantButtonsWidths (widths, own, holding);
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

void ParameterControls::grantButtonsWidths (std::vector<int>& widths, const std::vector<int>& own, int holding) const
{
    const auto numColumns = (int) widths.size();
    std::vector<int> wantsButtons ((size_t) numColumns, 0);
    auto anyShort = false;

    for (size_t i = 0; i < controls.size(); ++i)
    {
        const auto c = i % (size_t) numColumns;

        if (controls[i]->kind == Control::Kind::pictures)
        {
            wantsButtons[c] = std::max (wantsButtons[c], controls[i]->buttonsWidth);
            anyShort = anyShort || widths[c] < wantsButtons[c];
        }
    }

    if (! anyShort)
        return;

    // In two groups, each keeping its width: the columns the last row fills, and those after them, so that the room the last
    // row leaves at the end (getRoomAtEnd(), where a part may stand) stays where it was.
    const auto lastRowFills = std::min (holding, (int) ((controls.size() - 1) % (size_t) numColumns + 1));

    const auto grantWithin = [&] (int from, int to)
    {
        auto total = 0;

        for (int c = from; c < to; ++c)
            total += widths[(size_t) c];

        // The columns whose buttons need least first, each all it needs or nothing, the others keeping their own widths.
        std::vector<int> pictured;

        for (int c = from; c < to; ++c)
            if (wantsButtons[(size_t) c] > own[(size_t) c])
                pictured.push_back (c);

        std::stable_sort (pictured.begin(), pictured.end(), [&] (int a, int b)
                          { return wantsButtons[(size_t) a] - own[(size_t) a] < wantsButtons[(size_t) b] - own[(size_t) b]; });

        std::vector<bool> granted ((size_t) numColumns, false);
        auto needed = 0;

        for (int c = from; c < to; ++c)
            needed += own[(size_t) c];

        auto grantedAny = false;

        for (const auto c : pictured)
        {
            const auto more = wantsButtons[(size_t) c] - own[(size_t) c];

            if (needed + more > total)
                break;

            needed += more;
            granted[(size_t) c] = true;
            grantedAny = true;
        }

        // Nothing it gives would show buttons that didn't show: the spread as it was.
        auto gainsButtons = false;

        for (int c = from; c < to; ++c)
            gainsButtons = gainsButtons || (granted[(size_t) c] && widths[(size_t) c] < wantsButtons[(size_t) c]);

        if (! grantedAny || ! gainsButtons)
            return;

        // What is left over spread across the others; where every column is granted, across them all.
        auto others = 0;

        for (int c = from; c < to; ++c)
            others += granted[(size_t) c] ? 0 : 1;

        const auto left = total - needed;
        auto given = 0;

        for (int c = from; c < to; ++c)
        {
            const auto base = granted[(size_t) c] ? wantsButtons[(size_t) c] : own[(size_t) c];
            const auto share = others > 0 ? (granted[(size_t) c] ? 0 : left / others) : left / (to - from);
            widths[(size_t) c] = base + share;
            given += widths[(size_t) c];
        }

        widths[(size_t) to - 1] += total - given; // the group as wide as it was, to the pixel
    };

    grantWithin (0, lastRowFills);
    grantWithin (lastRowFills, holding);
}

int ParameterControls::getWidthShowingButtons() const
{
    std::vector<int> own ((size_t) columns, 0), buttons ((size_t) columns, 0);

    for (size_t i = 0; i < controls.size(); ++i)
    {
        const auto c = i % (size_t) columns;
        own[c] = std::max (own[c], getWidthOf (*controls[i]));

        if (controls[i]->kind == Control::Kind::pictures)
            buttons[c] = std::max (buttons[c], controls[i]->buttonsWidth);
    }

    auto more = 0;

    for (size_t c = 0; c < own.size(); ++c)
        more += std::max (0, buttons[c] - own[c]);

    // A whole share for each column that holds a control, as getWidthsAt() spreads what is spare in whole pixels before it
    // grants it.
    const auto holding = std::max (1, std::min (columns, (int) controls.size()));
    return preferredWidth + (more + holding - 1) / holding * holding;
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

    return shown == 1 ? columns : 1; // one control: its row, as one at any width (its other columns empty)
}

int ParameterControls::getRowsHeight (int numColumns) const
{
    const auto rows = ((int) controls.size() + numColumns - 1) / numColumns;

    // A table's rows with a gap between each two, under its names.
    if (isStrips())
        return getNamesHeight() + rows * getRowHeight() + std::max (0, rows - 1) * Space::xs;

    return rows * getRowHeight();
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

int ParameterControls::getColumnsShownAt (int width, int height) const
{
    // As many columns as fit whole where it has the height for them, else as many as their knobs fit.
    const auto whole = getWholeColumnsAt (width, wraps);
    return height >= getRowsHeight (whole) ? whole : getColumnsAt (width, wraps);
}

DeviceLayout::EndRoom ParameterControls::getRoomAtEnd (int width, int height) const
{
    if (rowAlone.has_value() || controls.empty())
        return {};

    // As resized() places the rows.
    const auto inner = width - rowHeadWidth;
    const auto numColumns = std::max (1, getColumnsShownAt (inner, height));
    const auto widths = getWidthsAt (inner, numColumns);
    const auto lastRow = (int) ((controls.size() - 1) / (size_t) numColumns);
    const auto inLastRow = (controls.size() - 1) % (size_t) numColumns + 1;
    const auto rowHeight = getRowHeight();
    const auto top = getNamesHeight() + lastRow * (rowHeight + (isStrips() ? Space::xs : 0));
    auto used = rowHeadWidth;

    for (size_t c = 0; c < inLastRow && c < widths.size(); ++c)
        used += widths[c];

    if (used >= width)
        return {};

    // The cell of the last column, where the row leaves it free; else none but the room.
    const juce::Rectangle<int> room (used, top, width - used, rowHeight);

    if (inLastRow >= widths.size())
        return { room, room };

    auto lastX = rowHeadWidth;

    for (size_t c = 0; c + 1 < widths.size(); ++c)
        lastX += widths[c];

    return { room, juce::Rectangle<int> (lastX, top, widths.back(), rowHeight).getIntersection (room) };
}

int ParameterControls::getNarrowestWholeWidth() const
{
    auto widest = 0;

    for (const auto& control : controls)
        widest = std::max (widest, getWidthOf (*control));

    return widest;
}

void ParameterControls::placeControl (Control& control, juce::Rectangle<int> cell)
{
    // A strip's row: the control from the cell's left, the gap at its right; a name left of it where it carries one, and
    // its column's name over the table, on the names' line, where it has one.
    if (isStrips())
    {
        auto row = cell.withTrimmedRight (getGap());

        if (control.name != nullptr && size == Size::namedStrip)
            control.name->setBounds (row.removeFromLeft (std::min (row.getWidth(), control.nameLeft)));
        else if (control.name != nullptr)
            control.name->setBounds (cell.getX(), 0, std::min (cell.getWidth(), getWidth() - cell.getX()), getNamesHeight());

        const auto drawn =
            control.kind == Control::Kind::knob || control.kind == Control::Kind::list || control.kind == Control::Kind::pictures
                ? row.getWidth()
                : std::min (row.getWidth(), getDrawnWidth (control, cell.getWidth()));
        control.getComponent()->setBounds (row.withWidth (drawn));

        if (control.stillCover != nullptr)
            control.stillCover->setBounds (control.name != nullptr && size == Size::namedStrip
                                               ? control.getComponent()->getBounds().getUnion (control.name->getBounds())
                                               : control.getComponent()->getBounds());

        return;
    }

    // The control at the top of its cell (where a knob is in a grid of knobs), its name's line under it, and a knob's value
    // under that; a switch alone, its name on it.
    const auto knob = getKnobWidth();
    auto top = cell.removeFromTop (hasKnobs ? knob : controlHeight);
    const auto drawn = getDrawnWidth (control, cell.getWidth());

    if (control.kind == Control::Kind::knob)
        control.knob->setBounds (top.withSizeKeepingCentre (knob, knob));
    else if (control.stacked) // from the knobs' top, as tall as its buttons, in what the cell has
        control.getComponent()->setBounds (top.getX() + (top.getWidth() - drawn) / 2, top.getY(), drawn,
                                           std::min (control.buttons->getPreferredHeight(), top.getHeight() + cell.getHeight()));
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

void ParameterControls::showRowAlone (std::optional<int> row)
{
    jassert (isStrips() || ! row.has_value()); // a table of strips' row

    if (rowAlone == row)
        return;

    rowAlone = row;

    // Every row as it was: the heads, the names' line, and the strips without their columns' names.
    if (! rowAlone.has_value())
    {
        for (auto& head : rowHeads)
            if (head != nullptr)
                head->setVisible (true);

        for (auto& control : controls)
        {
            control->setVisible (true);

            if (control->sideName != nullptr)
                control->sideName->setVisible (false);

            if (auto* strip = dynamic_cast<ValueStrip*> (control->knob.get()); strip != nullptr && size == Size::strip)
                strip->setCaption ({});
        }
    }

    resized();
}

int ParameterControls::getAloneColumnsAt (int width) const
{
    // As many as fit whole, the same for every row, whose columns are the same; one at least.
    const auto perRow = std::max (1, std::min (columns, (int) controls.size()));

    for (auto n = perRow; n > 1; --n)
    {
        std::vector<int> widths ((size_t) n, 0);

        for (size_t i = 0; i < controls.size(); ++i)
        {
            auto& each = widths[(i % (size_t) columns) % (size_t) n];
            each = std::max (each, controls[i]->aloneWidth);
        }

        if (std::accumulate (widths.begin(), widths.end(), 0) <= width)
            return n;
    }

    return 1;
}

int ParameterControls::getMostAloneColumnsAt (int width) const
{
    const auto perRow = std::max (1, std::min (columns, (int) controls.size()));
    return std::max (getAloneColumnsAt (width), std::clamp (width / (getKnobWidth() + getGap()), 1, perRow));
}

int ParameterControls::getAloneLinesHeight (int numColumns) const
{
    const auto perRow = std::max (1, std::min (columns, (int) controls.size()));
    const auto lines = (perRow + numColumns - 1) / numColumns;
    return lines * getRowHeight() + (lines - 1) * Space::xs;
}

int ParameterControls::getRowAloneHeightForWidth (int width) const
{
    return getAloneLinesHeight (getAloneColumnsAt (width));
}

int ParameterControls::getRowAloneMinimumHeightForWidth (int width) const
{
    return getAloneLinesHeight (getMostAloneColumnsAt (width));
}

void ParameterControls::placeRowAlone()
{
    const auto shownRow = rowAlone.value_or (0);
    const auto rowHeight = getRowHeight();

    // As many columns as fit whole, or more where its lines would be taller than it is.
    auto n = getAloneColumnsAt (getWidth());

    while (n < getMostAloneColumnsAt (getWidth()) && getAloneLinesHeight (n) > getHeight())
        ++n;

    for (auto& head : rowHeads)
        if (head != nullptr)
            head->setVisible (false);

    // Each column as wide as its widest cell, sharing what is to spare. Where they are wider than the width: a list or buttons
    // without the name at their left (a list as narrow as a knob, its option's words saying it); then each narrowed by its
    // part of what the strips' names can be squeezed, so that none loses its name for another's; then by its part of what the
    // widest values take more than the defaults, which a strip rarely shows; and past that all alike.
    enum class Names
    {
        whole,
        noneAtTheLeft,
        squeezed,
        squeezedAtDefault
    };

    const auto measure = [this, n] (Names names)
    {
        std::vector<int> widths ((size_t) n, 0);

        for (size_t i = 0; i < controls.size(); ++i)
        {
            const auto& control = *controls[i];
            auto wanted = control.aloneWidth;

            if (names != Names::whole && control.sideName != nullptr)
                wanted = control.kind == Control::Kind::list || control.kind == Control::Kind::pictures
                             ? getKnobWidth() + getGap()
                             : control.aloneWidth - control.aloneNameLeft;
            else if (names == Names::squeezed && control.aloneLeast > 0)
                wanted = control.aloneLeast;
            else if (names == Names::squeezedAtDefault && control.aloneLeastAtDefault > 0)
                wanted = control.aloneLeastAtDefault;

            auto& each = widths[(i % (size_t) columns) % (size_t) n];
            each = std::max (each, wanted);
        }

        return widths;
    };
    const auto sum = [] (const std::vector<int>& widths) { return std::accumulate (widths.begin(), widths.end(), 0); };

    auto widths = measure (Names::whole);

    if (sum (widths) > getWidth())
        widths = measure (Names::noneAtTheLeft);

    for (const auto names : { Names::squeezed, Names::squeezedAtDefault })
    {
        const auto over = sum (widths) - getWidth();

        if (over <= 0)
            break;

        const auto least = measure (names);
        const auto canGive = sum (widths) - sum (least);

        for (size_t i = 0; i < widths.size(); ++i)
            widths[i] = over < canGive ? widths[i] - (over * (widths[i] - least[i]) + canGive - 1) / canGive : least[i];
    }

    const auto wanted = sum (widths);

    for (auto& each : widths)
        each = wanted > getWidth() ? each * getWidth() / std::max (1, wanted) : each + (getWidth() - wanted) / n;

    for (size_t i = 0; i < controls.size(); ++i)
    {
        auto& control = *controls[i];
        const auto inRow = (int) (i / (size_t) columns) == shownRow;
        control.setVisible (inRow);

        if (control.name != nullptr && size == Size::strip)
            control.name->setVisible (false); // the names' line, which the strips now carry

        if (! inRow)
            continue;

        const auto place = (int) (i % (size_t) columns), column = place % n, line = place / n;
        auto x = 0;

        for (int c = 0; c < column; ++c)
            x += widths[(size_t) c];

        const auto cell = juce::Rectangle<int> (x, line * (rowHeight + Space::xs), widths[(size_t) column], rowHeight);

        // A row that carries its names lays its cells out as it always does.
        if (size == Size::namedStrip)
        {
            placeControl (control, cell);
            continue;
        }

        auto area = cell.withTrimmedRight (getGap());

        if (auto* strip = dynamic_cast<ValueStrip*> (control.knob.get()))
            strip->setCaption (control.columnName);

        // A list's or buttons' name at its left where the cell has room for both; else the control alone, its options' words
        // saying what it is.
        const auto named = control.sideName != nullptr && area.getWidth() + getGap() >= control.aloneWidth;

        if (control.sideName != nullptr)
            control.sideName->setVisible (named);

        if (named)
            control.sideName->setBounds (area.removeFromLeft (control.aloneNameLeft));

        const auto fills =
            control.kind == Control::Kind::knob || control.kind == Control::Kind::list || control.kind == Control::Kind::pictures;
        control.getComponent()->setBounds (fills ? area
                                                 : area.withWidth (std::min (area.getWidth(), getDrawnWidth (control, cell.getWidth()))));

        if (control.stillCover != nullptr)
            control.stillCover->setBounds (control.getComponent()->getBounds());
    }
}

void ParameterControls::resized()
{
    if (rowAlone.has_value())
    {
        placeRowAlone();
        return;
    }

    const auto rowHeight = getRowHeight();
    // A table's rows under its names, a gap between each two, each named at its left.
    const auto width = getWidth() - rowHeadWidth;
    const auto numColumns = getColumnsShownAt (width, getHeight());
    const auto widths = getWidthsAt (width, numColumns);
    const auto top = getNamesHeight();
    const auto rowStep = rowHeight + (isStrips() ? Space::xs : 0);

    for (size_t r = 0; r < rowHeads.size(); ++r)
        if (auto* head = rowHeads[r].getComponent())
            head->setBounds (0, top + (int) r * rowStep, rowHeadWidth - getGap(), rowHeight);

    for (size_t i = 0; i < controls.size(); ++i)
    {
        auto& control = *controls[i];
        const auto column = (int) (i % (size_t) numColumns), row = (int) (i / (size_t) numColumns);
        auto x = rowHeadWidth;

        for (int c = 0; c < column; ++c)
            x += widths[(size_t) c];

        const auto cell = juce::Rectangle<int> (x, top + row * rowStep, widths[(size_t) column], rowHeight);
        placeControl (control, cell);

        if (control.other != nullptr)
            placeControl (*control.other, cell);
    }
}

//==============================================================================
ParameterSwitch::ParameterSwitch (const ParameterSource& device, devices::DeviceParameter parameter, const juce::String& buttonText,
                                  const juce::String& tooltip)
    : juce::TextButton (buttonText),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    setButtonIntent (*this, ButtonIntent::toggle);
    if (const auto* info = device.findInfo (parameter))
        setTitle (toString (info->name));

    setTooltip (tooltip);
    setClickingTogglesState (true);
    attachment.setParameter (device.getHandle (parameter));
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
    const auto pictureBox = getOptionPictureBox();

    // An option of a choice drawn as a picture: its chip as the look paints a choice's option (LookAndFeel), the picture
    // centred on it in the colour the option's name would take, made smaller where the button is narrower than the picture
    // and a margin on each side, so that no picture leaves its button.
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
            strokeOptionPicture (g, picture (option, getPictureBox()), ink.withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
        }

        // Where the picture is drawn: its box, or within the button less a margin on each side, in its proportions.
        juce::Rectangle<float> getPictureBox() const
        {
            const auto room = getLocalBounds().toFloat().reduced ((float) Space::xs);
            const auto scale = std::min ({ 1.0f, room.getWidth() / pictureBox.getWidth(), room.getHeight() / pictureBox.getHeight() });
            return pictureBox.withSize (pictureBox.getWidth() * std::max (0.0f, scale), pictureBox.getHeight() * std::max (0.0f, scale))
                .withCentre (getLocalBounds().toFloat().getCentre());
        }

    private:
        const ChoiceButtons::Picture picture;
        const int option;
    };
} // namespace

ChoiceButtons::ChoiceButtons (const ParameterSource& device, devices::DeviceParameter choiceParameter, Direction d,
                              const std::vector<juce::String>& tooltips, const std::vector<juce::String>& shownTexts, Picture picture)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      parameter (device.getHandle (choiceParameter)),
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

    if (direction == Direction::acrossByText)
    {
        auto total = 0;

        for (auto* button : buttons)
            total += button->getBestWidthForHeight (controlHeight);

        return total;
    }

    return direction == Direction::across      ? widest * buttons.size()
           : direction == Direction::twoAcross ? widest * std::min (2, buttons.size())
                                               : widest;
}

int ChoiceButtons::getTextWidthOf (int index) const
{
    // The margins a button's text keeps at each side (LookAndFeel::drawButtonText()), at most Space::s.
    return juce::roundToInt (std::ceil (
               juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (TextSize::body)), buttons[index]->getButtonText())))
           + 2 * Space::s;
}

int ChoiceButtons::getCompactWidth() const
{
    auto widest = pictures ? (int) pictureBox.getWidth() : 0;

    for (auto* button : buttons)
        widest = std::max (widest, juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (
                                       juce::Font (juce::FontOptions (TextSize::body)), button->getButtonText()))));

    if (direction == Direction::acrossByText && ! pictures)
    {
        auto total = 0;

        for (int i = 0; i < buttons.size(); ++i)
            total += getTextWidthOf (i);

        return total;
    }

    // The margins a button's text keeps at each side (LookAndFeel::drawButtonText()), at most Space::s.
    return (widest + 2 * Space::s) * (direction == Direction::down ? 1 : buttons.size());
}

int ChoiceButtons::getLeastWidth() const
{
    if (! pictures)
        return getCompactWidth();

    // Each picture whole within the margin a picture button keeps at each side (PictureOption's).
    return ((int) std::ceil (pictureBox.getWidth()) + 2 * Space::xs) * (direction == Direction::down ? 1 : buttons.size());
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
    return direction == Direction::across || direction == Direction::acrossByText ? controlHeight
           : direction == Direction::twoAcross                                    ? controlHeight * ((buttons.size() + 1) / 2)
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

    // Across by text: each as wide as its text wants, all narrowed alike where the width is less, the last taking what is left.
    if (direction == Direction::acrossByText)
    {
        area = area.withSizeKeepingCentre (area.getWidth(), std::min (area.getHeight(), controlHeight));
        std::vector<int> wanted;
        auto total = 0;

        for (int i = 0; i < buttons.size(); ++i)
        {
            wanted.push_back (pictures ? (int) pictureBox.getWidth() + 2 * Space::s : getTextWidthOf (i));
            total += wanted.back();
        }

        const auto room = area.getWidth();

        for (int i = 0; i < buttons.size(); ++i)
            buttons[i]->setBounds (i + 1 == buttons.size() ? area : area.removeFromLeft (wanted[(size_t) i] * room / std::max (1, total)));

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
    // Each option's name, as a picture button's tooltip says it.
    std::vector<juce::String> getOptionNames (const ParameterSource& device, devices::DeviceParameter parameter)
    {
        std::vector<juce::String> names;

        if (const auto* info = device.findInfo (parameter))
            for (const auto& choice : info->choices)
                names.push_back (toString (choice));

        return names;
    }
} // namespace

PictureChoice::PictureChoice (const ParameterSource& device, devices::DeviceParameter parameter, OptionPicture pictures)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      buttons (std::make_unique<ChoiceButtons> (device, parameter, ChoiceButtons::Direction::across, getOptionNames (device, parameter),
                                                std::vector<juce::String>(), pictures)),
      list (pictures),
      listWidth (PictureList::getWidthFor (getOptionNames (device, parameter), true))
{
    if (const auto* info = device.findInfo (parameter))
    {
        setTitle (toString (info->name));
        list.setTitle (toString (info->name));
    }

    attachment.setParameter (device.getHandle (parameter));
    addAndMakeVisible (*buttons);
    addChildComponent (list);
}

PictureChoice::~PictureChoice() = default;

int PictureChoice::getButtonsWidth() const
{
    return buttons->getCompactWidth();
}

void PictureChoice::showParameter (const DeviceHandle& device, devices::DeviceParameter parameter)
{
    buttons->showParameter (device, parameter);

    if (const auto* info = findParameterInfo (device, parameter))
    {
        setTitle (toString (info->name));
        list.setTitle (toString (info->name));
    }

    attachment.setParameter (getParameterOf (device, parameter));
}

void PictureChoice::setTooltip (const juce::String& tooltip)
{
    list.setTooltip (tooltip);
}

void PictureChoice::resized()
{
    // Its buttons where they all fit whole, at their own width in its middle; else its list, as wide as it.
    const auto shows = getWidth() >= getButtonsWidth();
    buttons->setVisible (shows);
    list.setVisible (! shows);

    if (shows)
        buttons->setBounds (getLocalBounds().withSizeKeepingCentre (getButtonsWidth(), getHeight()));
    else
        list.setBounds (getLocalBounds());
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
