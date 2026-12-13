// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ParameterControls.h"
#include "DeviceLayout.h"
#include "devices/core/Values.h"
#include "model/base/Utf8.h"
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
    const auto labelHeight = juce::roundToInt (TextSize::small) + Space::xs;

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

juce::String describeParameter (const devices::ParameterInfo& parameter, const ParameterHandle& handle,
                                const std::optional<juce::String>& help)
{
    // What it does first, where that is said.
    const auto does = help.has_value() ? *help : toString (parameter.help);
    const auto name = toString (parameter.name);

    // What it ranges over and where it starts: after what it does, as a sentence of its own.
    namespace ranges = words::parameterControls::ranges;
    namespace sentences = words::parameterControls::rangesAsSentence;
    const auto asSentence = does.isNotEmpty();
    const auto range = [&parameter, &handle, asSentence]() -> juce::String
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

        const auto low = handle.getText (parameter.minimum), high = handle.getText (parameter.maximum),
                   first = handle.getText (parameter.defaultValue);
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
struct ParameterControls::Control
{
    int parameter = -1; // its place among the device's
    std::unique_ptr<Knob> knob;
    std::unique_ptr<juce::ComboBox> box;
    std::unique_ptr<juce::ToggleButton> toggle; // for a parameter that is on or off
    std::unique_ptr<ParameterAttachment> knobAttachment;
    std::unique_ptr<ChoiceAttachment> boxAttachment;
    std::unique_ptr<ToggleAttachment> toggleAttachment;
    std::unique_ptr<juce::Label> name, value;
};

int ParameterControls::getCellWidth (Size size)
{
    return (size == Size::large ? knobSize : compactKnobSize) + Space::l;
}

int ParameterControls::getCellHeight (Size size)
{
    return (size == Size::large ? knobSize : compactKnobSize) + 2 * labelHeight;
}

ParameterControls::ParameterControls (const DeviceHandle& device, const std::vector<ParameterEntry>& entries, int numColumns, Size s,
                                      const juce::String& dropFromNames)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      columns (numColumns > 0 ? numColumns : std::max (1, (int) entries.size())),
      size (s)
{
    for (const auto& entry : entries)
    {
        const auto* found = findParameterInfo (device, entry.parameter);

        if (found == nullptr)
        {
            jassertfalse; // the device has no such parameter
            continue;
        }

        const auto& parameter = *found;
        const auto fullName = toString (parameter.name);
        auto handle = device.getParameter (parameter.id);
        const auto help = describeParameter (parameter, handle, entry.help);
        auto control = std::make_unique<Control>();
        control->parameter = entry.parameter.getIndex();
        control->name = makeLabel (entry.shownName.isNotEmpty() ? entry.shownName : getShownName (fullName, dropFromNames));
        addAndMakeVisible (*control->name);

        if (parameter.unit == devices::Unit::choice)
        {
            control->box = std::make_unique<juce::ComboBox>();
            control->box->setTitle (fullName);
            control->boxAttachment = std::make_unique<ChoiceAttachment> (*control->box);
            control->boxAttachment->setParameter (std::move (handle));
            control->box->setTooltip (help);
            addAndMakeVisible (*control->box);
        }
        else if (parameter.unit == devices::Unit::toggle)
        {
            control->toggle = std::make_unique<juce::ToggleButton>();
            setButtonIntent (*control->toggle, ButtonIntent::toggle);
            control->toggle->setTitle (fullName);
            control->toggleAttachment = std::make_unique<ToggleAttachment> (*control->toggle);
            control->toggleAttachment->setParameter (std::move (handle));
            control->toggle->setTooltip (help);
            addAndMakeVisible (*control->toggle);
        }
        else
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
        }

        controls.push_back (std::move (control));
    }

    // Each column as wide as its widest control.
    std::vector<int> widths ((size_t) columns, 0);

    for (size_t i = 0; i < controls.size(); ++i)
        widths[i % (size_t) columns] = std::max (widths[i % (size_t) columns], getWidthOf (*controls[i]));

    for (const auto width : widths)
        preferredWidth += width;

    const auto rows = ((int) controls.size() + columns - 1) / columns;
    preferredHeight = rows * getCellHeight (size);
    setSize (preferredWidth, preferredHeight);
    refresh();
}

ParameterControls::~ParameterControls() = default;

int ParameterControls::getWidthOf (const Control& control) const
{
    // A list wide enough for its choices' names.
    return control.box != nullptr ? getCellWidth (Size::compact) * 3 / 2 + Space::s : getCellWidth (size);
}

void ParameterControls::showParameters (const DeviceHandle& device, const std::vector<devices::DeviceParameter>& parameters)
{
    for (size_t n = 0; n < controls.size() && n < parameters.size(); ++n)
    {
        const auto* found = findParameterInfo (device, parameters[n]);

        if (found == nullptr)
        {
            jassertfalse; // the device has no such parameter
            continue;
        }

        const auto& parameter = *found;
        auto& control = *controls[n];
        const auto fullName = toString (parameter.name);
        auto handle = device.getParameter (parameter.id);
        const auto help = describeParameter (parameter, handle);
        control.parameter = parameters[n].getIndex();

        if (control.box != nullptr)
        {
            jassert (parameter.unit == devices::Unit::choice);
            control.box->setTitle (fullName);
            control.box->setTooltip (help);
            control.boxAttachment->setParameter (std::move (handle));
        }
        else if (control.toggle != nullptr)
        {
            jassert (parameter.unit == devices::Unit::toggle);
            control.toggle->setTitle (fullName);
            control.toggle->setTooltip (help);
            control.toggleAttachment->setParameter (std::move (handle));
        }
        else
        {
            control.knob->setTitle (fullName);
            control.knob->setTooltip (help);
            control.value->setTooltip (help);
            control.knob->setDoubleClickReturnValue (true, parameter.defaultValue);
            showAsParameter (*control.knob, parameter);
            control.knobAttachment->setParameter (std::move (handle));
        }
    }

    refresh();
}

juce::Component* ParameterControls::findControl (devices::DeviceParameter parameter) const
{
    for (const auto& control : controls)
    {
        if (control->parameter == parameter.getIndex())
        {
            if (control->knob != nullptr)
                return control->knob.get();

            if (control->toggle != nullptr)
                return control->toggle.get();

            return control->box.get();
        }
    }

    return nullptr;
}

void ParameterControls::refresh()
{
    for (const auto& control : controls)
    {
        if (control->knobAttachment != nullptr)
        {
            control->knobAttachment->update();
            control->value->setText (control->knob->getTextFromValue (control->knob->getValue()), juce::dontSendNotification);
        }

        if (control->boxAttachment != nullptr)
            control->boxAttachment->update();

        if (control->toggleAttachment != nullptr)
            control->toggleAttachment->update();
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

    // Narrowed alike, if narrower, each column that holds a control at least a knob wide.
    const auto held = std::min (numColumns, (int) controls.size());

    for (int c = 0; c < numColumns; ++c)
        widths[(size_t) c] = c < held ? std::max (knob, widths[(size_t) c] * width / std::max (1, wanted)) : 0;

    // How far past the width a control is drawn, as resized() places it: a knob or a switch in the middle of its column, a
    // list as wide as its column but Space::s.
    const auto drawnPast = [this, &widths, held, numColumns, knob, width]
    {
        auto x = 0, past = std::numeric_limits<int>::min();

        for (int c = 0; c < held; ++c)
        {
            const auto columnWidth = widths[(size_t) c];
            auto inside = columnWidth; // the least space a control of the column leaves at its right

            for (auto i = (size_t) c; i < controls.size(); i += (size_t) numColumns)
            {
                const auto& control = *controls[i];
                const auto drawn = control.box != nullptr ? columnWidth - Space::s : control.toggle != nullptr ? controlHeight : knob;
                inside = std::min (inside, (columnWidth - drawn) - (columnWidth - drawn) / 2);
            }

            x += columnWidth;
            past = std::max (past, x - inside - width);
        }

        return past;
    };

    // Where one is, columns give way further, a pixel at a time from the widest: first those of switches alone, down to a
    // switch and a gap, then those wider than a knob (the lists'), down to a knob's width. A layout whose controls are all
    // drawn inside stays as it is.
    std::vector<bool> switchesAlone ((size_t) held, true);

    for (size_t i = 0; i < controls.size(); ++i)
        if (controls[i]->toggle == nullptr)
            switchesAlone[i % (size_t) numColumns] = false;

    const auto findWidest = [&widths, &switchesAlone, held, knob] (bool switches)
    {
        auto widest = -1;

        for (int c = 0; c < held; ++c)
        {
            const auto least = switchesAlone[(size_t) c] ? controlHeight + Space::s : knob;

            if ((! switches || switchesAlone[(size_t) c]) && widths[(size_t) c] > least
                && (widest < 0 || widths[(size_t) c] > widths[(size_t) widest]))
                widest = c;
        }

        return widest;
    };

    while (drawnPast() > 0)
    {
        auto widest = findWidest (true);

        if (widest < 0)
            widest = findWidest (false);

        if (widest < 0)
            break;

        --widths[(size_t) widest];
    }

    return widths;
}

int ParameterControls::getHeightForWidth (int width, bool wrapping) const
{
    const auto numColumns = getColumnsAt (width, wrapping);
    return ((int) controls.size() + numColumns - 1) / numColumns * getCellHeight (size);
}

int ParameterControls::getHeightForWidth (int width) const
{
    return getHeightForWidth (width, wraps);
}

int ParameterControls::getHeightWhereWrapped (int width) const
{
    return getHeightForWidth (width, true);
}

void ParameterControls::resized()
{
    const auto knob = size == Size::large ? knobSize : compactKnobSize;
    const auto cellHeight = getCellHeight (size);
    const auto numColumns = getColumnsAt (getWidth(), wraps);
    const auto widths = getWidthsAt (getWidth(), numColumns);

    for (size_t i = 0; i < controls.size(); ++i)
    {
        auto& control = *controls[i];
        const auto column = (int) (i % (size_t) numColumns), row = (int) (i / (size_t) numColumns);
        auto x = 0;

        for (int c = 0; c < column; ++c)
            x += widths[(size_t) c];

        auto cell = juce::Rectangle<int> (x, row * cellHeight, widths[(size_t) column], cellHeight);
        auto top = cell.removeFromTop (knob);

        if (control.knob != nullptr)
            control.knob->setBounds (top.withSizeKeepingCentre (knob, knob));
        else if (control.toggle != nullptr)
            control.toggle->setBounds (top.withSizeKeepingCentre (controlHeight, controlHeight));
        else
            control.box->setBounds (top.withSizeKeepingCentre (cell.getWidth() - Space::s, controlHeight));

        // A name or a value as wide as its column, but no further than the grid's edge where its column reaches past it: its
        // words centred, and squeezed where they must be, in what is left.
        const auto label = [this] (juce::Rectangle<int> area) { return area.withRight (std::min (area.getRight(), getWidth())); };
        control.name->setBounds (label (cell.removeFromTop (labelHeight)));

        if (control.value != nullptr)
            control.value->setBounds (label (cell.removeFromTop (labelHeight)));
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

//==============================================================================
ChoiceButtons::ChoiceButtons (const DeviceHandle& device, devices::DeviceParameter choiceParameter, Direction d,
                              const std::vector<juce::String>& tooltips, const std::vector<juce::String>& shownTexts)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      parameter (getParameterOf (device, choiceParameter)),
      direction (d)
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
        auto& button = *buttons.add (std::make_unique<juce::TextButton> (shown));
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
    auto widest = 0;

    for (auto* button : buttons)
        widest = std::max (widest, button->getBestWidthForHeight (controlHeight));

    return direction == Direction::across      ? widest * buttons.size()
           : direction == Direction::twoAcross ? widest * std::min (2, buttons.size())
                                               : widest;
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
