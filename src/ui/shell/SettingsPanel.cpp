// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SettingsPanel.h"
#include "AssistantSettings.h"
#include "ModelPanel.h"
#include "model/base/Numbers.h"
#include "model/commands/CommandRegistry.h"
#include "model/mixer/MixerModel.h"
#include "model/transport/TransportModel.h"
#include "player/engine/AudioDevices.h"
#include "player/mixer/PlayedLevels.h"
#include "services/AiControl.h"
#include "services/ChatSetup.h"
#include "services/ModelStore.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <utility>

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace menuWords = ::phazite::text::ui::input;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace units = ::phazite::text::units;

juce::String getGroupName (SettingsGroup group)
{
    namespace said = words::settingsPanel::groups;

    switch (group)
    {
        case SettingsGroup::audio:
            return said::audio;
        case SettingsGroup::midi:
            return said::midi;
        case SettingsGroup::recording:
            return said::recording;
        case SettingsGroup::appearance:
            return said::appearance;
        case SettingsGroup::help:
            return said::help;
        case SettingsGroup::editing:
            return said::editing;
        case SettingsGroup::files:
            return said::files;
        case SettingsGroup::versions:
            return said::versions;
        case SettingsGroup::startup:
            return said::startup;
        case SettingsGroup::updates:
            return said::updates;
        case SettingsGroup::privacy:
            return said::privacy;
        case SettingsGroup::models:
            return said::models;
        case SettingsGroup::assistant:
            return said::assistant;
        case SettingsGroup::aiControl:
            return said::aiControl;
        case SettingsGroup::shortcuts:
            return said::shortcuts;
    }

    return {};
}

namespace
{
    juce::Font getBodyFont()
    {
        return juce::FontOptions (TextSize::body);
    }

    juce::Font getNameFont()
    {
        return juce::FontOptions (TextSize::body, juce::Font::bold); // Inter's SemiBold (LookAndFeel)
    }

    // Text wrapped to a width, a line every SettingsTint::lineHeight, as VS Code's settings write theirs (1.4 em).
    juce::TextLayout layOutText (const juce::String& text, const juce::Font& font, juce::Colour colour, int width)
    {
        juce::AttributedString string (text);
        string.setFont (font);
        string.setColour (colour);
        string.setLineSpacing ((float) SettingsTint::lineHeight - font.getHeight());
        string.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout layout;
        layout.createLayout (string, (float) juce::jmax (1, width));
        return layout;
    }

    int getLinesHeight (const juce::String& text, const juce::Font& font, int width)
    {
        if (text.isEmpty())
            return 0;

        return layOutText (text, font, {}, width).getNumLines() * SettingsTint::lineHeight;
    }

    void drawLines (juce::Graphics& g, const juce::String& text, const juce::Font& font, juce::Colour colour, juce::Rectangle<int> area)
    {
        if (text.isEmpty())
            return;

        // Each line in the middle of its own line's height.
        const auto leading = ((float) SettingsTint::lineHeight - font.getHeight()) / 2.0f;
        layOutText (text, font, colour, area.getWidth()).draw (g, area.toFloat().translated (0.0f, leading));
    }

    // The items of a list to pick from, made again only where they changed; the one chosen shown without a change message.
    void showItems (juce::ComboBox& box, const juce::StringArray& items, int selectedIndex)
    {
        juce::StringArray shown;

        for (int i = 0; i < box.getNumItems(); ++i)
            shown.add (box.getItemText (i));

        if (shown != items)
        {
            box.clear (juce::dontSendNotification);

            for (int i = 0; i < items.size(); ++i)
                box.addItem (items[i], i + 1);
        }

        box.setSelectedId (juce::isPositiveAndBelow (selectedIndex, items.size()) ? selectedIndex + 1 : 0, juce::dontSendNotification);
    }

    juce::String describeBuffer (int samples, double sampleRate)
    {
        namespace said = words::settingsPanel::buffer;

        if (sampleRate > 0.0)
            return said::timed (samples, units::milliseconds (juce::String (samples * 1000.0 / sampleRate, 1)));

        return said::plain (samples);
    }

    // The words of a search, each to be found.
    juce::StringArray getWords (const juce::String& text)
    {
        auto words = juce::StringArray::fromTokens (text.toLowerCase(), " \t", {});
        words.removeEmptyStrings();
        return words;
    }

    // A control and what it holds in the settings' own colours, as VS Code's settings colour theirs (settings.dropdown*,
    // settings.textInput* and numberInput*, settings.checkboxForeground: every tick box has their fill and edge), set again as the
    // theme changes.
    void takeSettingsColours (juce::Component& component)
    {
        if (auto* box = dynamic_cast<juce::ComboBox*> (&component))
        {
            setThemeColour (*box, juce::ComboBox::backgroundColourId, &Palette::settingsDropdown);
            setThemeColour (*box, juce::ComboBox::outlineColourId, &Palette::settingsDropdownBorder);
        }
        else if (auto* tick = dynamic_cast<juce::ToggleButton*> (&component))
        {
            setThemeColour (*tick, juce::ToggleButton::tickColourId, &Palette::checkboxTick);
        }
        else if (auto* slider = dynamic_cast<juce::Slider*> (&component); slider != nullptr && slider->isBar())
        {
            setThemeColour (*slider, juce::Slider::textBoxBackgroundColourId, &Palette::settingsField);
            setThemeColour (*slider, numberFieldEdgeColourId, &Palette::settingsFieldBorder);
        }
        else if (auto* field = dynamic_cast<juce::TextEditor*> (&component))
        {
            setThemeColour (*field, juce::TextEditor::backgroundColourId, &Palette::settingsField);
            setThemeColour (*field, juce::TextEditor::outlineColourId, &Palette::settingsFieldBorder);
        }

        for (auto* child : component.getChildren())
            takeSettingsColours (*child);
    }

    // The theme's names and commands, in the order of Settings::theme's words.
    const juce::StringArray themeValues = Settings::theme.getWords();
    const juce::StringArray themeNames { juce::String (words::settingsPanel::texts::dark),
                                         juce::String (words::settingsPanel::texts::light),
                                         juce::String (words::settingsPanel::texts::highContrast),
                                         juce::String (words::settingsPanel::texts::followSystem) };
    const juce::StringArray themeCommands { "options.theme.dark", "options.theme.light", "options.theme.highcontrast",
                                            "options.theme.followsystem" };
    static_assert (std::size (Settings::themeWords) == 4, "a name and a command for each of the theme's words");

    // The looks' names and commands, in the order of Settings::look's words.
    const juce::StringArray lookValues = Settings::look.getWords();
    const juce::StringArray lookNames { juce::String (words::settingsPanel::texts::classic),
                                        juce::String (words::settingsPanel::texts::porcelain),
                                        juce::String (words::settingsPanel::texts::slate) };
    const juce::StringArray lookCommands { "options.look.classic", "options.look.porcelain", "options.look.slate" };
    static_assert (std::size (Settings::lookWords) == 3, "a name and a command for each of the look's words");
} // namespace

//==============================================================================
DelayDescription describeDelay (const EngineContext::AudioOutput& output, const DelayCompensation& compensation, bool lowLatency,
                                bool hasAsioDrivers, const juce::String& lowLatencyName)
{
    DelayDescription description;

    if (! output.isOpen)
    {
        description.lines.add (words::settingsPanel::delay::noOutput);
        return description;
    }

    const auto ms = [] (double seconds)
    {
        const auto milliseconds = seconds * 1000.0;
        return juce::String (units::milliseconds (juce::String (milliseconds, milliseconds < 100.0 ? 1 : 0)));
    };

    const auto shortest = output.latencySeconds + (lowLatency ? 0.0 : compensation.seconds);
    auto& lines = description.lines;
    namespace said = words::settingsPanel::delay;
    lines.add (output.isBluetooth ? juce::String (said::noteLaterBluetooth (ms (shortest), ms (shortest + output.bufferSeconds)))
                                  : juce::String (said::noteLater (ms (shortest), ms (shortest + output.bufferSeconds))));
    lines.add (said::buffer (output.bufferSamples, ms (output.bufferSeconds)));
    lines.add (said::output (ms (output.latencySeconds)));

    if (lowLatency)
    {
        lines.add (said::compensationOff (lowLatencyName));
    }
    else if (compensation.seconds > 0.0)
    {
        juce::StringArray late;

        for (const auto& [name, seconds] : compensation.devices)
            if (late.size() < 3)
                late.add (words::shared::lateDevice (name, ms (seconds)));

        // The first three, and how many more there are.
        const auto more = (int) compensation.devices.size() - late.size();
        lines.add (said::compensation (ms (compensation.seconds),
                                       more > 0 ? juce::String (said::lateDevicesCut (more, late[0], late[1], late[2]))
                                                : juce::String (text::joinList (late)),
                                       lowLatencyName));
    }
    else
    {
        lines.add (said::compensationNone);
    }

    if (hasAsioDrivers && ! output.type.equalsIgnoreCase ("ASIO"))
        lines.add (said::asio);

    if (output.isBluetooth)
        description.warning = said::bluetooth (units::milliseconds (units::range (bluetoothDelayLeast, bluetoothDelayMost)));

    return description;
}

struct SettingRow::HoverWatch : public juce::MouseListener
{
    explicit HoverWatch (SettingRow& r)
        : row (r)
    {
    }

    void mouseEnter (const juce::MouseEvent&) override { row.updateHover(); }
    void mouseExit (const juce::MouseEvent&) override { row.updateHover(); }

    SettingRow& row;
};

//==============================================================================
SettingRow::SettingRow (SettingsGroup groupOf, const juce::String& name, const juce::String& text)
    : group (groupOf),
      title (name),
      description (text)
{
    setTitle (title);
    setDescription (description);
    setWantsKeyboardFocus (false);
    hoverWatch = std::make_unique<HoverWatch> (*this);
    addMouseListener (hoverWatch.get(), true);

    // The gear, in the gutter at its left, which shows under the pointer or with the keyboard focus (VS Code's
    // setting-toolbar-container): the keys reach its menu with Shift+F10 instead.
    auto button = std::make_unique<IconButton> (words::settingsPanel::gear (title), Icon::settings);
    setButtonIntent (*button, ButtonIntent::open); // its menu
    button->setQuiet (true);
    button->setWantsKeyboardFocus (false);
    button->setTooltip (words::settingsPanel::tooltips::resetSetting);
    button->onClick = [this] { showMenu(); };
    gear = std::move (button);
    addChildComponent (*gear);
}

SettingRow::~SettingRow()
{
    removeMouseListener (hoverWatch.get());
}

juce::Button& SettingRow::getGearButton() noexcept
{
    return *gear;
}

void SettingRow::setDescriptionText (const juce::String& text)
{
    if (text == description)
        return;

    description = text;
    juce::Component::setDescription (text);
    controlsChanged();
    repaint();
}

void SettingRow::setNote (const juce::String& text)
{
    if (text != note)
    {
        note = text;
        repaint();
    }
}

void SettingRow::setWarning (bool isWarning)
{
    warning = isWarning;
    repaint();
}

juce::ToggleButton& SettingRow::makeSwitch()
{
    auto button = std::make_unique<juce::ToggleButton>();
    auto& made = *button;
    setButtonIntent (made, ButtonIntent::toggle);
    switchRow = true;
    setControl (std::move (button), (int) ButtonTint::tickBoxSize);
    return made;
}

void SettingRow::setControl (std::unique_ptr<juce::Component> newControl, int width)
{
    control = std::move (newControl);
    controlWidth = width;
    takeSettingsColours (*control);
    addAndMakeVisible (*control);
    controlsChanged();
}

void SettingRow::controlsChanged()
{
    if (control != nullptr)
    {
        control->setTitle (title);
        control->setDescription (description);
    }
}

void SettingRow::update()
{
    if (refresh != nullptr)
        refresh();

    if (isModified != nullptr && isModified() != shownModified)
        repaint();
}

void SettingRow::setAvailable (bool isAvailable)
{
    available = isAvailable;
}

bool SettingRow::matches (const juce::StringArray& words) const
{
    const auto text = (title + " " + description + " " + getGroupName (group)).toLowerCase();

    for (const auto& word : words)
        if (! text.contains (word))
            return false;

    return true;
}

void SettingRow::setLeftInset (int inset)
{
    if (inset != leftInset)
    {
        leftInset = inset;
        resized();
        repaint();
    }
}

juce::Rectangle<int> SettingRow::getContents() const
{
    return getLocalBounds().withTrimmedLeft (leftInset).withTrimmedRight (SettingsTint::rowInset);
}

int SettingRow::getTextHeight (const juce::String& text, int width) const
{
    return getLinesHeight (text, getBodyFont(), width);
}

juce::Rectangle<int> SettingRow::getDescriptionArea() const
{
    auto area = getContents().reduced (SettingsTint::padSide, 0);
    area.setY (SettingsTint::padTop + SettingsTint::lineHeight + SettingsTint::titleGap);

    if (switchRow)
        area.removeFromLeft ((int) ButtonTint::tickBoxSize + SettingsTint::tickGap);

    area.setHeight (getTextHeight (description, area.getWidth()));
    return area;
}

int SettingRow::getHeightForWidth (int width) const
{
    const auto textWidth = width - leftInset - SettingsTint::rowInset - 2 * SettingsTint::padSide;
    auto height = SettingsTint::padTop + SettingsTint::lineHeight + SettingsTint::titleGap;

    if (switchRow)
    {
        const auto beside = textWidth - (int) ButtonTint::tickBoxSize - SettingsTint::tickGap;
        height += juce::jmax (SettingsTint::lineHeight, getTextHeight (description, beside));
    }
    else
    {
        height += getTextHeight (description, textWidth);

        if (control != nullptr)
            height += SettingsTint::valueGap + (control->getHeight() > 0 ? control->getHeight() : SettingsTint::controlHeight);
    }

    if (note.isNotEmpty())
        height += Space::xs + getTextHeight (note, textWidth);

    return height + (switchRow ? SettingsTint::switchPadBottom : SettingsTint::padBottom);
}

void SettingRow::resized()
{
    const auto contents = getContents();
    gear->setBounds (contents.getX() - SettingsTint::gearSize, SettingsTint::gearTop, SettingsTint::gearSize, SettingsTint::gearSize);

    if (control == nullptr)
        return;

    const auto text = getDescriptionArea();

    if (switchRow)
    {
        const auto box = (int) ButtonTint::tickBoxSize;
        control->setBounds (contents.getX() + SettingsTint::padSide, text.getY() + (SettingsTint::lineHeight - box) / 2, box, box);
        return;
    }

    const auto height = control->getHeight() > 0 ? control->getHeight() : SettingsTint::controlHeight;
    const auto width = juce::jmin (controlWidth, contents.getWidth() - 2 * SettingsTint::padSide);
    control->setBounds (contents.getX() + SettingsTint::padSide, text.getBottom() + SettingsTint::valueGap, width, height);
}

void SettingRow::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto contents = getContents();

    // The row focused last washed, and outlined while the keyboard focus is in it; another under the pointer washed less
    // (settings.focusedRowBackground, focusedRowBorder, rowHoverBackground).
    if (focusedRow)
    {
        g.setColour (p.hover.withMultipliedAlpha (SettingsTint::focusWash));
        g.fillRect (contents);
    }
    else if (hovered)
    {
        g.setColour (p.hover.withMultipliedAlpha (SettingsTint::hoverWash));
        g.fillRect (contents);
    }

    if (focusedRow && focused)
    {
        g.setColour (p.focus);
        g.drawRect (contents, 1);
    }

    // Changed from its default: the line at its left.
    shownModified = isModified != nullptr && isModified();

    if (shownModified)
    {
        const auto bottom = switchRow ? SettingsTint::switchModifiedBottom : SettingsTint::modifiedBottom;
        g.setColour (p.modified);
        g.fillRect (contents.getX() + SettingsTint::modifiedLeft, contents.getY() + SettingsTint::modifiedTop, SettingsTint::modifiedWidth,
                    contents.getHeight() - SettingsTint::modifiedTop - bottom);
    }

    // "Audio: Driver", both semibold in the heading colour, the group fainter (setting-item-category); all of it fainter
    // still while the row is disabled.
    const auto inner = contents.reduced (SettingsTint::padSide, 0);
    const auto enabledAlpha = isEnabled() ? 1.0f : SettingsTint::disabledAlpha;
    juce::AttributedString name;
    name.setJustification (juce::Justification::centredLeft);
    name.setWordWrap (juce::AttributedString::none);
    name.append (juce::String (words::settingsPanel::rowGroup (getGroupName (group))) + " ", getNameFont(),
                 p.heading.withMultipliedAlpha (SettingsTint::groupAlpha * enabledAlpha));
    name.append (title, getNameFont(), p.heading.withMultipliedAlpha (enabledAlpha));
    name.draw (g, inner.withY (SettingsTint::padTop).withHeight (SettingsTint::lineHeight).toFloat());

    const auto text = getDescriptionArea();
    drawLines (g, description, getBodyFont(),
               (warning ? p.warning : p.text.withMultipliedAlpha (SettingsTint::descriptionAlpha)).withMultipliedAlpha (enabledAlpha),
               text);

    if (note.isNotEmpty())
    {
        const auto top = (control != nullptr && ! switchRow ? control->getBottom() : text.getBottom()) + Space::xs;
        drawLines (g, note, getBodyFont(), p.warning, inner.withY (top).withHeight (getTextHeight (note, inner.getWidth())));
    }
}

void SettingRow::enablementChanged()
{
    repaint(); // its words greyed, or not
}

void SettingRow::updateHover()
{
    const auto over = isMouseOver (true);

    if (over != hovered)
    {
        hovered = over;
        gear->setVisible (reset != nullptr && isHighlighted());
        repaint();
    }
}

void SettingRow::focusOfChildComponentChanged (FocusChangeType)
{
    const auto has = hasKeyboardFocus (true);

    if (has != focused)
    {
        focused = has;
        repaint();

        if (focused && onFocused != nullptr)
            onFocused (*this);
    }
}

void SettingRow::setFocusedRow (bool isFocused)
{
    if (isFocused != focusedRow)
    {
        focusedRow = isFocused;
        gear->setVisible (reset != nullptr && isHighlighted());
        repaint();
    }
}

juce::PopupMenu SettingRow::getMenu()
{
    juce::PopupMenu menu;

    if (reset == nullptr)
        return menu;

    // What it puts back shows in the row at once, as its own control's change does.
    juce::PopupMenu::Item item (words::settingsPanel::texts::resetSetting);
    item.isEnabled = isEnabled() && (isModified == nullptr || isModified());
    item.action = [safeThis = juce::Component::SafePointer<SettingRow> (this)]
    {
        if (safeThis != nullptr && safeThis->reset != nullptr)
            safeThis->reset();

        if (safeThis != nullptr)
            safeThis->update();
    };
    menu.addItem (std::move (item));
    return menu;
}

void SettingRow::showMenu()
{
    auto menu = getMenu();

    if (menu.getNumItems() == 0)
        return;

    ++menusShown;

    // From the gear, under it, as a menu a button drops; from a right-click or the keys, at the pointer or the row.
    if (gear->isMouseButtonDown() || gear->isMouseOver())
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (gear.get()));
    else
        menu.showMenuAsync (getContextMenuOptions (*this));
}

void SettingRow::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() && (e.eventComponent == this || e.eventComponent == gear.get()))
        showMenu();
}

void SettingRow::mouseUp (const juce::MouseEvent& e)
{
    // A switch's sentence switches it, as VS Code's does.
    if (e.eventComponent != this || e.mods.isPopupMenu() || ! switchRow || e.mouseWasDraggedSinceMouseDown())
        return;

    if (auto* button = dynamic_cast<juce::Button*> (control.get());
        button != nullptr && button->isEnabled() && getDescriptionArea().expanded (0, Space::xs).contains (e.getPosition()))
        button->setToggleState (! button->getToggleState(), juce::sendNotificationSync);
}

bool SettingRow::keyPressed (const juce::KeyPress& key)
{
    // Shift+F9, as VS Code's settings; Shift+F10, Windows' own key for a context menu.
    if ((key == juce::KeyPress (juce::KeyPress::F9Key, juce::ModifierKeys::shiftModifier, 0)
         || key == juce::KeyPress (juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0))
        && reset != nullptr)
    {
        showMenu();
        return true;
    }

    return false;
}

std::unique_ptr<juce::AccessibilityHandler> SettingRow::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::group);
}

//==============================================================================
// A group's title in the list (settings-group-title-label): big and semibold, in the middle of its row's first line (the
// row's line, 1.4 em of the body text, as VS Code's group titles keep it), 42 px tall.
class SettingsPanel::GroupTitle : public juce::Component
{
public:
    explicit GroupTitle (SettingsGroup group)
    {
        setTitle (getGroupName (group));
        setInterceptsMouseClicks (false, false);
    }

    static int getTitleHeight() { return 2 * SettingsTint::groupTitlePadding + SettingsTint::groupTitleLine; }

    void setLeftInset (int inset)
    {
        if (std::exchange (leftInset, inset) != inset)
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto middle = (float) SettingsTint::groupTitlePadding + (float) SettingsTint::lineHeight / 2.0f;
        const auto area = getLocalBounds().toFloat().withTrimmedLeft ((float) (leftInset + SettingsTint::groupTitleLeft));
        g.setColour (getPalette (*this).heading);
        g.setFont (juce::FontOptions (SettingsTint::groupTitleSize, juce::Font::bold));
        g.drawText (getTitle(), area.withY (middle - SettingsTint::groupTitleSize / 2.0f).withHeight (SettingsTint::groupTitleSize),
                    juce::Justification::centredLeft, true);
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::staticText);
    }

private:
    int leftInset = SettingsTint::rowInset;
};

//==============================================================================
// The table of contents (VS Code's settings-toc): an entry for each group with settings, which scrolls the list to it, the one
// in view marked; while searching, each with how many it has left; and Shortcuts at its foot, apart. Each entry is a button,
// which Tab reaches; Up and Down go from one to the next.
class SettingsPanel::Contents : public juce::Component
{
    struct Entry;

public:
    explicit Contents (SettingsPanel& owner)
        : panel (owner)
    {
        setTitle (words::settingsPanel::titles::tableOfContents);
        setFocusContainerType (FocusContainerType::none);
    }

    void setEntries (const std::vector<SettingsGroup>& listed)
    {
        entries.clear();

        for (const auto group : listed)
            add (group);

        add (shortcuts);
        resized();
    }

    void show (SettingsGroup group, bool listed, int count)
    {
        if (auto* entry = find (group))
        {
            entry->setVisible (listed);
            entry->count = count;
            entry->repaint();
        }
    }

    void mark (std::optional<SettingsGroup> group)
    {
        if (group == marked)
            return;

        marked = group;

        for (auto* entry : entries)
        {
            entry->setToggleState (entry->group == marked, juce::dontSendNotification);
            entry->repaint();
        }
    }

    std::optional<SettingsGroup> getMarked() const { return marked; }

    Entry* find (SettingsGroup group) const
    {
        for (auto* entry : entries)
            if (entry->group == group)
                return entry;

        return nullptr;
    }

    int getCount (SettingsGroup group) const
    {
        for (auto* entry : entries)
            if (entry->group == group)
                return entry->count;

        return 0;
    }

    void resized() override
    {
        auto y = 0;

        for (auto* entry : entries)
        {
            if (entry->group == shortcuts)
                y += 2 * SettingsTint::tocSeparator + 1; // the line above it

            if (entry->isVisible() || entry->group == shortcuts)
            {
                entry->setBounds (0, y, getWidth(), SettingsTint::tocRowHeight);
                y += SettingsTint::tocRowHeight;
            }
        }
    }

    void paint (juce::Graphics& g) override
    {
        if (auto* last = find (shortcuts))
        {
            g.setColour (getPalette (*this).border);
            g.fillRect (0, last->getY() - SettingsTint::tocSeparator - 1, getWidth() - Space::xs, 1); // as wide as the entries' outlines
        }
    }

private:
    struct Entry : public juce::Button
    {
        Entry (SettingsGroup groupOf, SettingsPanel& p)
            : juce::Button (getGroupName (groupOf)),
              group (groupOf),
              panel (p)
        {
            setButtonIntent (*this, ButtonIntent::pick); // it shows its group
            setTitle (getName());
            setDescription (group == SettingsPanel::shortcuts ? juce::String (words::settingsPanel::contents::shortcuts)
                                                              : juce::String (words::settingsPanel::contents::group (getName())));
            onClick = [this] { panel.showGroup (group); };
        }

        void paintButton (juce::Graphics& g, bool isHighlighted, bool) override
        {
            // VS Code's: the entry in view semibold in the heading colour; the others in the text colour at 90 %, the heading
            // colour at 70 % under the pointer; the keyboard focus outlined.
            const auto& p = getPalette (*this);
            const auto isMarked = getToggleState();
            auto area = getLocalBounds().withTrimmedLeft (Space::s).withTrimmedRight (Space::xs);
            const auto font = isMarked ? juce::Font (juce::FontOptions (TextSize::body, juce::Font::bold)) : getBodyFont();
            g.setFont (font);
            g.setColour (isMarked        ? p.heading
                         : isHighlighted ? p.heading.withMultipliedAlpha (SettingsTint::tocHoverAlpha)
                                         : p.text.withMultipliedAlpha (SettingsTint::tocOtherAlpha));
            const auto countText = count > 0 ? " (" + juce::String (count) + ")" : juce::String();
            const auto countWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (getBodyFont(), countText));
            const auto name = area.withTrimmedRight (countWidth);
            g.drawText (getName(), name, juce::Justification::centredLeft, true);

            if (countText.isNotEmpty())
            {
                const auto nameWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, getName()));
                g.setFont (getBodyFont());
                g.setColour (p.text.withMultipliedAlpha (SettingsTint::tocCountAlpha));
                g.drawText (countText, area.withTrimmedLeft (juce::jmin (nameWidth, name.getWidth())), juce::Justification::centredLeft,
                            false);
            }

            if (hasKeyboardFocus (false))
            {
                g.setColour (p.focus);
                g.drawRect (getLocalBounds().withTrimmedRight (Space::xs), 1);
            }
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key != juce::KeyPress::upKey && key != juce::KeyPress::downKey)
                return juce::Button::keyPressed (key);

            if (auto* owner = dynamic_cast<Contents*> (getParentComponent()))
                owner->moveFocus (this, key == juce::KeyPress::downKey ? 1 : -1);

            return true;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        const SettingsGroup group;
        SettingsPanel& panel;
        int count = 0;
    };

    SettingsPanel& panel;
    juce::OwnedArray<Entry> entries;
    std::optional<SettingsGroup> marked;

    void add (SettingsGroup group)
    {
        auto* entry = entries.add (std::make_unique<Entry> (group, panel));
        entry->setClickingTogglesState (false);
        addAndMakeVisible (entry);
    }

    void moveFocus (Entry* from, int step)
    {
        auto index = entries.indexOf (from);

        for (index += step; juce::isPositiveAndBelow (index, entries.size()); index += step)
        {
            if (entries[index]->isVisible())
            {
                entries[index]->grabKeyboardFocus();
                return;
            }
        }
    }
};

//==============================================================================
// The list's scrolling view: as it scrolls, the group in view is marked in the table of contents.
class SettingsPanel::ListView : public juce::Viewport
{
public:
    explicit ListView (SettingsPanel& owner)
        : panel (owner)
    {
        setTitle (words::settingsPanel::titles::settings);
        setScrollBarsShown (true, false);
    }

    void visibleAreaChanged (const juce::Rectangle<int>&) override { panel.markGroupInView(); }

private:
    SettingsPanel& panel;
};

//==============================================================================
// A device's channels, two by two, a tick box for each pair, under each other.
namespace
{
    class ChannelPairs : public juce::Component
    {
    public:
        std::function<void (int pair, bool on)> onSwitch;

        void show (const juce::StringArray& pairs, const juce::Array<bool>& on)
        {
            if (pairs != names)
            {
                names = pairs;
                buttons.clear();

                for (int i = 0; i < names.size(); ++i)
                {
                    auto* button = buttons.add (std::make_unique<juce::ToggleButton> (names[i]));
                    setButtonIntent (*button, ButtonIntent::toggle);
                    button->setTitle (names[i]);
                    takeSettingsColours (*button);
                    button->onClick = [this, i, button]
                    {
                        if (onSwitch != nullptr)
                            onSwitch (i, button->getToggleState());
                    };
                    addAndMakeVisible (button);
                }

                setSize (getWidth(), juce::jmax (1, names.size()) * ListRow::height);
            }

            for (int i = 0; i < buttons.size(); ++i)
                buttons[i]->setToggleState (on[i], juce::dontSendNotification);
        }

        juce::ToggleButton* getButton (int pair) const { return buttons[pair]; }

        void resized() override
        {
            for (int i = 0; i < buttons.size(); ++i)
                buttons[i]->setBounds (0, i * ListRow::height, getWidth(), ListRow::height);
        }

    private:
        juce::StringArray names;
        juce::OwnedArray<juce::ToggleButton> buttons;
    };
} // namespace

// The Audio group's rows and their controls, shown from what the engine context says of the device.
struct SettingsPanel::AudioRows
{
    SettingRow *driver = nullptr, *output = nullptr, *input = nullptr, *outputChannels = nullptr, *inputChannels = nullptr;
    SettingRow *sampleRate = nullptr, *bufferSize = nullptr, *delay = nullptr, *bluetooth = nullptr, *testSound = nullptr;
    SettingRow* controlPanel = nullptr;
    juce::ComboBox *driverBox = nullptr, *outputBox = nullptr, *inputBox = nullptr, *rateBox = nullptr, *bufferBox = nullptr;
    ChannelPairs *outputPairs = nullptr, *inputPairs = nullptr;
    EngineContext::AudioChoices shown;
};

//==============================================================================
// Clear and Filter as VS Code's action bar takes the keys (actionbar.ts): Left and Right go from the one focused to the other
// (going round; one that is off is never landed on), Space presses as Enter does.
struct SettingsPanel::SearchButtonKeys : public juce::KeyListener
{
    explicit SearchButtonKeys (SettingsPanel& owner)
        : panel (owner)
    {
    }

    bool keyPressed (const juce::KeyPress& key, juce::Component* origin) override
    {
        auto* from = dynamic_cast<juce::Button*> (origin);

        if (from == nullptr)
            return false;

        if (key == juce::KeyPress::spaceKey)
        {
            from->triggerClick();
            return true;
        }

        if (key != juce::KeyPress::leftKey && key != juce::KeyPress::rightKey)
            return false;

        auto& other = from == &panel.clearButton ? static_cast<juce::Button&> (panel.filterButton) : panel.clearButton;

        if (other.isEnabled())
        {
            other.setWantsKeyboardFocus (true);
            other.grabKeyboardFocus();
            from->setWantsKeyboardFocus (false);
        }

        return true;
    }

    SettingsPanel& panel;
};

//==============================================================================
SettingsPanel::SettingsPanel (EngineContext& e, CommandBridge& c, ComputerKeyboard& keyboard, ProjectContext& context, Settings& s,
                              Actions a)
    : engine (e),
      commands (c),
      computerKeyboard (keyboard),
      projectContext (context),
      settings (s),
      actions (std::move (a)),
      clearButton (words::settingsPanel::search::clear, Icon::clearSearch),
      filterButton (words::settingsPanel::search::filter, Icon::filter),
      contentsButton (words::settingsPanel::search::contents, Icon::menu),
      sash (words::settingsPanel::search::sash, true)
{
    setTitle (words::settingsPanel::titles::settings);
    setOpaque (true); // it paints the editor's background, so that a repaint here paints nothing behind it (ModalCard.h)
    const auto& p = getPalette (*this);

    // The search, as VS Code's, in the settings' field colours: its count at its right end while it searches, then Clear and
    // Filter.
    searchField.setTitle (words::settingsPanel::titles::searchSettings);
    searchField.setDescription (words::settingsPanel::descriptions::showsOnlyTheSettings);
    searchField.setTextToShowWhenEmpty (words::settingsPanel::placeholders::searchSettings, p.textMuted);
    searchField.setFont (getBodyFont());
    searchField.setIndents (Space::s - 2, (SettingsTint::searchHeight - (int) TextSize::body) / 2 - 1);
    takeSettingsColours (searchField);
    searchField.onTextChange = [this] { search (searchField.getText()); };

    // Escape clears a search and keeps the keys here, and with none does nothing: it never closes the settings, as in VS Code,
    // where the search's Escape outranks the modal's.
    searchField.onEscapeKey = [this]
    {
        if (! searchField.isEmpty())
            search ({});
    };
    addAndMakeVisible (searchField);

    countLabel.setFont (juce::FontOptions (SettingsTint::countTextSize));
    countLabel.setBorderSize ({});
    countLabel.setJustificationType (juce::Justification::centredRight);
    countLabel.setInterceptsMouseClicks (false, false);
    setThemeColour (countLabel, juce::Label::textColourId, &Palette::textMuted);
    addAndMakeVisible (countLabel);

    // Clear and Filter: a press leaves the keys in the field, as VS Code's do; by the keys, one Tab stop after the field
    // (resetSearchStop(), SearchButtonKeys).
    searchButtonKeys = std::make_unique<SearchButtonKeys> (*this);

    for (auto* button : { &clearButton, &filterButton })
    {
        button->setToolbarStyle (true);
        button->setMouseClickGrabsKeyboardFocus (false);
        button->setTooltip (button->getTitle());
        button->addKeyListener (searchButtonKeys.get());
        addAndMakeVisible (*button);

        // The keys gone from both: the next Tab into them lands on Clear again, or on Filter while Clear is off.
        button->onFocusLost = [this]
        {
            if (! clearButton.hasKeyboardFocus (false) && ! filterButton.hasKeyboardFocus (false))
                resetSearchStop();
        };
    }

    setButtonIntent (clearButton, ButtonIntent::act);
    clearButton.setEnabled (false);
    resetSearchStop();
    clearButton.onClick = [this]
    {
        search ({});
        searchField.grabKeyboardFocus();
    };
    setButtonIntent (filterButton, ButtonIntent::open);
    filterButton.onClick = [this] { getFilterMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&filterButton)); };

    // Contents, in the narrow layout (resized()), first in Tab's order.
    setButtonIntent (contentsButton, ButtonIntent::toggle);
    contentsButton.setToolbarStyle (true);
    contentsButton.setTooltip (contentsButton.getTitle());
    contentsButton.setDescription (words::settingsPanel::descriptions::listsTheGroupsOf);
    contentsButton.setExplicitFocusOrder (1);
    contentsButton.onClick = [this] { getContentsMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&contentsButton)); };
    addChildComponent (contentsButton);

    // The sash between the table of contents and the list, at the width the settings keep.
    if (const auto kept = settings.get (Settings::settingsContentsWidth); std::isfinite (kept))
        contentsWidth = juce::jmax (SettingsTint::tocMinimumWidth, juce::roundToInt (kept));

    sash.onDragStart = [this] { widthAtDragStart = shownContentsWidth; };
    sash.onDrag = [this] (int distance) { setContentsWidth (widthAtDragStart + distance); };
    sash.onDragEnd = [this] { settings.set (Settings::settingsContentsWidth, (double) contentsWidth); };
    sash.onDoubleClick = [this]
    {
        setContentsWidth (SettingsTint::tocWidth);
        settings.set (Settings::settingsContentsWidth, (double) contentsWidth);
    };

    noResults.setText (words::settingsPanel::labels::noSettingsFound, juce::dontSendNotification);
    noResults.setFont (getBodyFont());
    noResults.setBorderSize ({});
    setThemeColour (noResults, juce::Label::textColourId, &Palette::text);
    addChildComponent (noResults);

    contents = std::make_unique<Contents> (*this);
    addAndMakeVisible (*contents);
    listView = std::make_unique<ListView> (*this);
    list = std::make_unique<juce::Component>();
    list->setTitle (words::settingsPanel::titles::settingsList);
    listView->setViewedComponent (list.get(), false);
    addAndMakeVisible (*listView);

    shortcutPage = std::make_unique<ShortcutSettings> (commands, computerKeyboard, actions.chooseKeymap);
    addChildComponent (*shortcutPage);
    addAndMakeVisible (sash);

    addAudioRows();
    addMidiRows();
    addPreferenceRows();
    addPrivacyRows();
    addModelRows();
    addAssistantRows();
    addAiControlRows();

    // The groups that have rows, in their order.
    for (const auto* group : { &audio, &midi, &recording, &appearance, &help, &editing, &files, &versions, &startup, &updates, &privacy,
                               &models, &assistant, &aiControl })
    {
        if (std::any_of (rows.begin(), rows.end(), [group] (const auto& row) { return row->group == *group; }))
        {
            groups.push_back (*group);
            list->addAndMakeVisible (titles.add (std::make_unique<GroupTitle> (*group)));
        }
    }

    contents->setEntries (groups);

    for (auto& row : rows)
    {
        row->onFocused = [this] (SettingRow& focused) { rowFocused (focused); };
        list->addAndMakeVisible (*row);
    }

    settings.addListener (this);
    engine.addChangeListener (this);
    projectContext.addListener (this);
    engine.lookForAudioDevices(); // those plugged in since, where nothing told of them
    refreshAll();
    watch = std::make_unique<TickedLook> (*this, looksPerSecond, [this] { pollWhatTellsNoOne(); });
}

SettingsPanel::~SettingsPanel()
{
    for (auto* button : { &clearButton, &filterButton })
        button->removeKeyListener (searchButtonKeys.get());

    watch = nullptr;
    aiControlWatch = nullptr;
    chatSetupWatch = nullptr;
    modelWatch = nullptr;
    projectContext.removeListener (this);
    engine.removeChangeListener (this);
    settings.removeListener (this);
}

juce::Viewport& SettingsPanel::getList() noexcept
{
    return *listView;
}

juce::Component& SettingsPanel::getContents() noexcept
{
    return *contents;
}

SettingRow& SettingsPanel::addRow (Group group, const juce::String& title, const juce::String& description)
{
    rows.push_back (std::make_unique<SettingRow> (group, title, description));
    return *rows.back();
}

void SettingsPanel::addSwitch (Group group, const juce::String& commandID, const BoolSetting& setting)
{
    // The command runs, so that the row and the menus show the same.
    const auto* command = commands.getRegistry().find (commandID);

    if (command == nullptr)
        return;

    const auto defaultValue = setting.defaultValue;
    auto& row = addRow (group, command->name, command->description);
    auto& button = row.makeSwitch();
    const auto isOn = [this, commandID]
    {
        const auto* found = commands.getRegistry().find (commandID);
        return found != nullptr && found->isTicked != nullptr && found->isTicked();
    };
    const auto setOn = [this, commandID, isOn, &row] (bool on)
    {
        if (isOn() != on)
            commands.invoke (commandID);

        row.update(); // what the click made shows now; what else it changed, at the next turn
        refreshSoon();
    };

    button.onClick = [&button, setOn] { setOn (button.getToggleState()); };
    row.refresh = [this, commandID, &row, &button, isOn]
    {
        button.setToggleState (isOn(), juce::dontSendNotification);
        row.setEnabled (isCommandEnabled (commandID));
    };
    row.isModified = [isOn, defaultValue] { return isOn() != defaultValue; };
    row.reset = [setOn, defaultValue] { setOn (defaultValue); };
}

bool SettingsPanel::isCommandEnabled (const juce::String& commandID) const
{
    const auto* command = commands.getRegistry().find (commandID);
    return command != nullptr && CommandRegistry::isEnabled (*command);
}

//==============================================================================
void SettingsPanel::addAudioRows()
{
    audioRows = std::make_unique<AudioRows>();
    auto& a = *audioRows;

    const auto addChoice = [this] (const juce::String& title, const juce::String& description, juce::ComboBox*& box)
    {
        auto& row = addRow (audio, title, description);
        auto made = std::make_unique<juce::ComboBox>();
        box = made.get();
        row.setControl (std::move (made), SettingsTint::choiceWidth);
        return &row;
    };

    // Each choice opens the device so; where it doesn't open, its row says why and the lists show what plays again.
    const auto choose = [this] (SettingRow* row, std::function<juce::String()> change)
    {
        const auto error = change();

        for (auto* each : { audioRows->driver, audioRows->output, audioRows->input, audioRows->outputChannels, audioRows->inputChannels,
                            audioRows->sampleRate, audioRows->bufferSize })
            each->setNote (each == row ? error : juce::String());

        updateAudio();
        layOutList();
    };

#if JUCE_LINUX || JUCE_BSD
    const auto reaches = words::settingsPanel::texts::howPhaziteReachesOnLinux;
#else
    const auto reaches = words::settingsPanel::texts::howPhaziteReachesThe;
#endif

    a.driver = addChoice (words::settingsPanel::texts::driver, reaches, a.driverBox);
    a.driverBox->onChange = [this, choose]
    { choose (audioRows->driver, [this] { return engine.chooseAudioDriver (audioRows->driverBox->getText()); }); };

    a.output = addChoice (words::settingsPanel::texts::outputDevice, words::settingsPanel::texts::wherePhazitePlays, a.outputBox);
    a.outputBox->onChange = [this, choose]
    { choose (audioRows->output, [this] { return engine.chooseAudioOutput (audioRows->outputBox->getText()); }); };

    a.input = addChoice (words::settingsPanel::texts::inputDevice, words::settingsPanel::texts::whereAudioTracksRecord, a.inputBox);
    a.inputBox->onChange = [this, choose]
    {
        const auto index = audioRows->inputBox->getSelectedItemIndex();
        const auto device = index > 0 ? audioRows->inputBox->getText() : juce::String();
        choose (audioRows->input, [this, device] { return engine.chooseAudioInput (device); });
    };

    const auto addPairs = [this, choose] (const juce::String& title, const juce::String& description, bool input, ChannelPairs*& pairs)
    {
        auto& row = addRow (audio, title, description);
        auto made = std::make_unique<ChannelPairs>();
        pairs = made.get();
        pairs->onSwitch = [this, choose, input, rowPointer = &row] (int pair, bool on)
        { choose (rowPointer, [this, input, pair, on] { return engine.setChannelPairOn (input, pair, on); }); };
        row.setControl (std::move (made), SettingsTint::choiceWidth);
        return &row;
    };

    a.outputChannels =
        addPairs (words::settingsPanel::texts::outputChannels, words::settingsPanel::texts::theDevicesOutputsPhazite, false, a.outputPairs);
    a.inputChannels =
        addPairs (words::settingsPanel::texts::inputChannels, words::settingsPanel::texts::theDevicesInputsPhazite, true, a.inputPairs);

    a.sampleRate = addChoice (words::settingsPanel::texts::sampleRate, words::settingsPanel::texts::howManySamplesA, a.rateBox);
    a.rateBox->onChange = [this, choose]
    {
        const auto index = audioRows->rateBox->getSelectedItemIndex();

        if (juce::isPositiveAndBelow (index, audioRows->shown.sampleRates.size()))
            choose (audioRows->sampleRate, [this, rate = audioRows->shown.sampleRates[index]] { return engine.chooseSampleRate (rate); });
    };

    a.bufferSize = addChoice (words::settingsPanel::texts::bufferSize, words::settingsPanel::texts::howManySamplesThe, a.bufferBox);
    a.bufferBox->onChange = [this, choose]
    {
        const auto index = audioRows->bufferBox->getSelectedItemIndex();

        if (juce::isPositiveAndBelow (index, audioRows->shown.bufferSizes.size()))
            choose (audioRows->bufferSize, [this, size = audioRows->shown.bufferSizes[index]] { return engine.chooseBufferSize (size); });
    };

    // What the choices mean for delay (describeDelay()), under them, and the Bluetooth warning.
    a.delay = &addRow (audio, words::settingsPanel::rows::delay, {});
    a.bluetooth = &addRow (audio, words::settingsPanel::rows::bluetoothOutput, {});
    a.bluetooth->setWarning (true);

    a.testSound = &addRow (audio, words::settingsPanel::rows::testSound, words::settingsPanel::rows::playsAShortTone);
    auto test = std::make_unique<juce::TextButton> (words::settingsPanel::texts::testSound);
    setButtonIntent (*test, ButtonIntent::act);
    test->changeWidthToFitText (SettingsTint::controlHeight);
    const auto testWidth = test->getWidth();
    test->onClick = [this] { engine.playTestSound(); };
    a.testSound->setControl (std::move (test), testWidth);

    a.controlPanel = &addRow (audio, words::settingsPanel::rows::driverControlPanel, words::settingsPanel::rows::theDriversOwnSettings);
    auto panelButton = std::make_unique<juce::TextButton> (words::settingsPanel::texts::controlPanel);
    setButtonIntent (*panelButton, ButtonIntent::open);
    panelButton->changeWidthToFitText (SettingsTint::controlHeight);
    const auto panelWidth = panelButton->getWidth();
    panelButton->onClick = [this]
    {
        // The driver's window is modal and the system's: Phazite's windows take no input until it closes, as JUCE's device
        // settings keep them.
        juce::Component blocker;
        blocker.setOpaque (true);
        blocker.addToDesktop (0);
        blocker.enterModalState();
        engine.showDriverControlPanel();
        blocker.exitModalState();
        getTopLevelComponent()->toFront (true);
        updateAudio();
    };
    a.controlPanel->setControl (std::move (panelButton), panelWidth);

    // Render Ahead, as its command switches it.
    addSwitch (audio, "options.renderAhead", Settings::renderAhead);
}

void SettingsPanel::updateAudio()
{
    auto& a = *audioRows;
    const auto choices = engine.getAudioChoices();
    a.shown = choices;

    showItems (*a.driverBox, choices.drivers, choices.drivers.indexOf (choices.driver));

    // The output that plays: none while none does, so that picking any opens it, the one chosen before too.
    showItems (*a.outputBox, choices.outputs, choices.isOpen ? choices.outputs.indexOf (choices.output) : -1);

    if (! choices.isOpen)
        a.outputBox->setText (juce::String (buttons::none), juce::dontSendNotification);

    a.output->setAvailable (! choices.drivers.isEmpty());
    a.driver->setAvailable (! choices.drivers.isEmpty());

    juce::StringArray inputs { juce::String (buttons::none) };
    inputs.addArray (choices.inputs);
    showItems (*a.inputBox, inputs, choices.input.isEmpty() ? 0 : inputs.indexOf (choices.input));
    a.input->setAvailable (choices.inputsApart && ! choices.inputs.isEmpty());

    a.outputPairs->show (choices.outputPairs, choices.outputPairsOn);
    a.inputPairs->show (choices.inputPairs, choices.inputPairsOn);
    a.outputChannels->setAvailable (choices.isOpen && ! choices.outputPairs.isEmpty());
    a.inputChannels->setAvailable (choices.isOpen && ! choices.inputPairs.isEmpty());

    juce::StringArray rates, sizes;

    for (const auto rate : choices.sampleRates)
        rates.add (units::hertz (juce::String (juce::roundToInt (rate))));

    for (const auto size : choices.bufferSizes)
        sizes.add (describeBuffer (size, choices.sampleRate));

    showItems (*a.rateBox, rates, choices.sampleRates.indexOf (choices.sampleRate));
    showItems (*a.bufferBox, sizes, choices.bufferSizes.indexOf (choices.bufferSize));
    a.sampleRate->setAvailable (choices.isOpen);
    a.bufferSize->setAvailable (choices.isOpen);
    a.testSound->setAvailable (choices.isOpen);
    a.controlPanel->setAvailable (choices.isOpen && choices.hasControlPanel);
    updateDelay();
}

bool SettingsPanel::updateDelay()
{
    ++reads;
    polledDelay = projectContext.hasProject() ? getEngineDelaySeconds (projectContext) : 0.0;
    polledLowLatency = engine.isLowLatency();
    shownCompensation = getDelayCompensation (projectContext);

    auto& a = *audioRows;
    const auto description = describeDelay (engine.getAudioOutput(), shownCompensation, polledLowLatency, engine.hasAsioDrivers(),
                                            getCommandName (commands, "transport.lowLatency"));
    const auto lines = description.lines.joinIntoString ("\n");
    const auto changed = lines != a.delay->getDescriptionText() || description.warning != a.bluetooth->getDescriptionText();
    a.delay->setDescriptionText (lines);
    a.bluetooth->setDescriptionText (description.warning);
    a.bluetooth->setAvailable (description.warning.isNotEmpty());
    return changed;
}

juce::String SettingsPanel::getDelayText() const
{
    return audioRows->delay->getDescriptionText();
}

juce::String SettingsPanel::getWarning() const
{
    return audioRows->bluetooth->isAvailable() ? audioRows->bluetooth->getDescriptionText() : juce::String();
}

//==============================================================================
void SettingsPanel::addMidiRows()
{
    // The MIDI inputs' rows come and go with them (updateMidi()), before these.
    auto& none = addRow (midi, words::settingsPanel::rows::midiInputs, words::settingsPanel::rows::noMidiDevicesFound);
    none.setAvailable (false);
    noMidiRow = &none;

    addKeyboardSwitch();

    auto& routing = addRow (midi, words::settingsPanel::rows::liveMidi, {});
    liveMidiRow = &routing;
    routing.refresh = [this, &routing]
    {
        ++reads;
        shownLiveTrack = getLiveMidiTrack (projectContext);
        routing.setDescriptionText (describeLiveMidi (shownLiveTrack));
    };
}

void SettingsPanel::addKeyboardSwitch()
{
    const auto commandID = juce::String ("input.computerKeyboard");

    if (commands.getRegistry().find (commandID) == nullptr)
        return;

    auto& row = addRow (midi, words::settingsPanel::rows::computerKeyboard, {});
    auto& button = row.makeSwitch();
    keysRow = &row;

    // As addSwitch()'s: the command runs, and the row shows what it ticks.
    const auto isOn = [this, commandID]
    {
        const auto* command = commands.getRegistry().find (commandID);
        return command != nullptr && command->isTicked != nullptr && command->isTicked();
    };
    const auto setOn = [this, commandID, isOn, &row] (bool on)
    {
        if (isOn() != on)
            commands.invoke (commandID);

        row.update();
        refreshSoon();
    };

    button.onClick = [&button, setOn] { setOn (button.getToggleState()); };
    row.refresh = [this, commandID, &button, &row, isOn]
    {
        ++reads;
        button.setToggleState (isOn(), juce::dontSendNotification);
        row.setEnabled (isCommandEnabled (commandID));

        // The keys as the layout in use types them: a switch of layouts tells no one (pollWhatTellsNoOne()).
        polledLayout = computerKeyboard.getLayout().getFingerprint();
        row.setDescriptionText (words::settingsPanel::keyboard (computerKeyboard.getWhiteKeysText(), computerKeyboard.getBlackKeysText(),
                                                                computerKeyboard.getOctaveKeysText(),
                                                                computerKeyboard.getVelocityKeysText()));
    };
    row.isModified = [isOn] { return isOn() != Settings::computerKeyboard.defaultValue; };
    row.reset = [setOn] { setOn (Settings::computerKeyboard.defaultValue); };
}

juce::String SettingsPanel::describeLiveMidi (TrackID live) const
{
    if (const auto track = getChannel (projectContext, live))
        return words::settingsPanel::liveMidi::toTrack (track->name);

    return words::settingsPanel::liveMidi::noTrack;
}

void SettingsPanel::updateMidi()
{
    const auto inputs = engine.getMidiInputs();
    juce::StringArray ids;

    for (const auto& input : inputs)
        ids.add (input.id + "\n" + input.name);

    // Made again only when the inputs connected change.
    if (ids != shownMidiInputs)
    {
        shownMidiInputs = ids;
        const auto isInputRow = [] (const std::unique_ptr<SettingRow>& row)
        { return row->group == midi && row->getProperties().contains ("midiInput"); };

        // A switch of theirs that has the keyboard focus gives it away first, while the rows are all in place: given away as
        // its row is deleted in the middle of the erase, the focus's change reaches the panel while the rows are being moved.
        for (const auto& row : rows)
            if (auto* focused = juce::Component::getCurrentlyFocusedComponent(); isInputRow (row) && row->isParentOf (focused))
                focused->giveAwayKeyboardFocus();

        std::erase_if (rows, isInputRow);

        // Before the computer keyboard's row, in the inputs' order.
        auto at = std::find_if (rows.begin(), rows.end(), [] (const auto& row) { return row->group == midi; });

        for (const auto& input : inputs)
        {
            auto row = std::make_unique<SettingRow> (midi, input.name, words::settingsPanel::texts::playsIntoTheTrack);
            row->getProperties().set ("midiInput", true);
            auto& button = row->makeSwitch();
            const auto id = input.id;
            button.onClick = [this, id, &button] { engine.setMidiInputOn (id, button.getToggleState()); };

            const auto isOn = [this, id]
            {
                for (const auto& each : engine.getMidiInputs())
                    if (each.id == id)
                        return each.isOn;

                return false;
            };

            row->refresh = [&button, isOn] { button.setToggleState (isOn(), juce::dontSendNotification); };
            row->isModified = [isOn] { return ! isOn(); }; // every MIDI input plays, until it is switched off
            row->reset = [this, id] { engine.setMidiInputOn (id, true); };
            row->onFocused = [this] (SettingRow& focused) { rowFocused (focused); };
            list->addAndMakeVisible (*row);
            at = std::next (rows.insert (at, std::move (row)));
        }
    }

    if (noMidiRow != nullptr)
        noMidiRow->setAvailable (inputs.empty());
}

//==============================================================================
void SettingsPanel::addPreferenceRows()
{
    // Recording: the options the transport's record menu switches, and the inputs' correction.
    addSwitch (recording, "transport.overdub", Settings::recordOverdub);
    addSwitch (recording, "transport.quantizeRecordings", Settings::recordQuantize);
    addSwitch (recording, "transport.countIn", Settings::recordCountIn);
    addSwitch (recording, "transport.preRoll", Settings::recordPreRoll);

    {
        auto& row = addRow (recording, words::settingsPanel::rows::recordingCorrection,
                            words::settingsPanel::rows::movesWhatTheAudio (units::milliseconds (0)));
        constexpr auto range = Settings::recordingCorrection.range;
        auto field = std::make_unique<NumberField> (words::settingsPanel::texts::recordingCorrection, range.least, range.greatest, 0.1,
                                                    Settings::recordingCorrection.defaultValue);
        field->wheelNeedsFocus = true;
        auto& made = *field;
        made.textFromValueFunction = [] (double milliseconds)
        { return juce::String (units::milliseconds (juce::String (milliseconds, 1))); };
        made.valueFromTextFunction = [] (const juce::String& text) { return text.retainCharacters ("-0123456789.").getDoubleValue(); };
        made.updateText();
        made.onValueChange = [this, &made] { engine.setRecordingCorrection (made.getValue()); };
        row.refresh = [this, &made]
        {
            if (! made.isMouseButtonDown (true))
                made.setValue (engine.getRecordingCorrection(), juce::dontSendNotification);
        };
        row.isModified = [this]
        { return ! juce::exactlyEqual (engine.getRecordingCorrection(), Settings::recordingCorrection.defaultValue); };
        row.reset = [this] { engine.setRecordingCorrection (Settings::recordingCorrection.defaultValue); };
        row.setControl (std::move (field), SettingsTint::numberWidth);
    }

    // Appearance: the look and the mode (the theme), as their commands set them, and the interface's size. The look's row is
    // disabled while the mode is high contrast, which always draws the Classic way, and its description says so: a row that
    // vanished would leave no word of why the choice had gone.
    if (commands.getRegistry().find (lookCommands[0]) != nullptr)
    {
        auto& row = addRow (appearance, words::settingsPanel::rows::look, words::settingsPanel::rows::whatTheWindowsSurfaces);
        auto box = std::make_unique<juce::ComboBox>();
        auto& made = *box;
        made.addItemList (lookNames, 1);
        made.onChange = [this, &made, &row]
        {
            const auto index = made.getSelectedItemIndex();

            if (juce::isPositiveAndBelow (index, lookCommands.size()))
                commands.invoke (lookCommands[index]);

            row.update();
            refreshSoon();
        };
        row.refresh = [this, &made, &row]
        {
            const auto choosable = isCommandEnabled (lookCommands[0]);
            made.setSelectedItemIndex (juce::jmax (0, lookValues.indexOf (settings.get (Settings::look))), juce::dontSendNotification);
            row.setEnabled (choosable);
            row.setDescriptionText (choosable ? juce::String (words::settingsPanel::rows::whatTheWindowsSurfaces)
                                              : juce::String (words::settingsPanel::rows::highContrastDrawsClassic));
        };
        row.isModified = [this] { return settings.get (Settings::look) != Settings::look.defaultValue; };
        row.reset = [this]
        {
            commands.invoke (lookCommands[lookValues.indexOf (Settings::look.defaultValue)]);
            refreshSoon();
        };
        row.setControl (std::move (box), SettingsTint::choiceWidth);
    }

    if (commands.getRegistry().find (themeCommands[0]) != nullptr)
    {
        auto& row = addRow (appearance, words::settingsPanel::rows::theme, words::settingsPanel::rows::darkOrLightHigh);
        auto box = std::make_unique<juce::ComboBox>();
        auto& made = *box;
        made.addItemList (themeNames, 1);
        made.onChange = [this, &made, &row]
        {
            const auto index = made.getSelectedItemIndex();

            if (juce::isPositiveAndBelow (index, themeCommands.size()))
                commands.invoke (themeCommands[index]);

            row.update();
            refreshSoon();
        };
        row.refresh = [this, &made]
        { made.setSelectedItemIndex (juce::jmax (0, themeValues.indexOf (settings.get (Settings::theme))), juce::dontSendNotification); };
        row.isModified = [this] { return settings.get (Settings::theme) != Settings::theme.defaultValue; };
        row.reset = [this]
        {
            commands.invoke (themeCommands[themeValues.indexOf (Settings::theme.defaultValue)]);
            refreshSoon();
        };
        row.setControl (std::move (box), SettingsTint::choiceWidth);
    }

    if (actions.setInterfaceScale != nullptr)
    {
        const auto sizes = menuWords::menuPath (menuWords::menus::view, menuWords::submenus::interfaceSize);
        auto& row =
            addRow (appearance, words::settingsPanel::rows::interfaceSize,
                    words::settingsPanel::rows::makesEverythingInPhazites (getCommandName (commands, "view.interfaceLarger"),
                                                                           getCommandName (commands, "view.interfaceSmaller"), sizes));
        auto box = std::make_unique<juce::ComboBox>();
        auto& made = *box;

        for (size_t i = 0; i < interfaceScales.size(); ++i)
            made.addItem (units::percent (juce::roundToInt (interfaceScales[i] * 100.0f)), (int) i + 1);

        const auto nearest = [] (double scale)
        {
            size_t best = 0;

            for (size_t i = 1; i < interfaceScales.size(); ++i)
                if (std::abs (interfaceScales[i] - scale) < std::abs (interfaceScales[best] - scale))
                    best = i;

            return best;
        };

        made.onChange = [this, &made]
        {
            const auto index = made.getSelectedItemIndex();

            if (juce::isPositiveAndBelow (index, (int) interfaceScales.size()))
                actions.setInterfaceScale (interfaceScales[(size_t) index]);
        };
        row.refresh = [this, &made, nearest]
        { made.setSelectedItemIndex ((int) nearest (settings.get (Settings::interfaceScale)), juce::dontSendNotification); };
        row.isModified = [this, nearest]
        { return nearest (settings.get (Settings::interfaceScale)) != nearest (Settings::interfaceScale.defaultValue); };
        row.reset = [this] { actions.setInterfaceScale ((float) Settings::interfaceScale.defaultValue); };
        row.setControl (std::move (box), SettingsTint::choiceWidth);
    }

    addSwitch (appearance, "options.systemTitleBars", Settings::systemTitleBars); // on Linux, where there is that command

    // Help, editing, files and versions: what the View, File and Help menus switch.
    addSwitch (help, "view.hoverHelp", Settings::hoverHelp);
    addSwitch (help, "help.guide", Settings::guide);
    addSwitch (editing, "view.scrollContinuously", Settings::scrollContinuously);
    addSwitch (editing, "view.listenerNotes", Settings::showListenerNotes);

    {
        constexpr auto range = Settings::undoSteps.range;
        auto& row = addRow (editing, words::settingsPanel::rows::undoSteps,
                            words::settingsPanel::undoSteps (withThousands (roundToWhole<juce::int64> (range.least)),
                                                             withThousands (roundToWhole<juce::int64> (range.greatest))));
        auto field = std::make_unique<NumberField> (words::settingsPanel::texts::undoSteps, range.least, range.greatest, 10.0,
                                                    Settings::undoSteps.defaultValue);
        field->wheelNeedsFocus = true;
        auto& made = *field;
        made.textFromValueFunction = [] (double steps) { return juce::String (juce::roundToInt (steps)); };
        made.valueFromTextFunction = [] (const juce::String& text) { return text.retainCharacters ("0123456789").getDoubleValue(); };
        made.updateText();
        made.onValueChange = [this, &made] { settings.set (Settings::undoSteps, (double) juce::roundToInt (made.getValue())); };
        row.refresh = [this, &made]
        {
            if (! made.isMouseButtonDown (true))
                made.setValue (settings.get (Settings::undoSteps), juce::dontSendNotification);
        };
        row.isModified = [this]
        { return juce::roundToInt (settings.get (Settings::undoSteps)) != juce::roundToInt (Settings::undoSteps.defaultValue); };
        row.reset = [this] { settings.set (Settings::undoSteps, Settings::undoSteps.defaultValue); };
        row.setControl (std::move (field), SettingsTint::numberWidth);
    }

    addSwitch (files, "project.autoSave", Settings::autoSave);
    addSwitch (versions, "version.bounceEach", Settings::versionBounce);
    addSwitch (versions, "version.showAutomatic", Settings::versionShowAutomatic);
    addSwitch (startup, "options.startupSound", Settings::startupSound);
    addSwitch (updates, "options.updateCheck", Settings::updateCheck);
}

void SettingsPanel::addPrivacyRows()
{
    addSwitch (privacy, "options.usageNumbers", Settings::sendUsageNumbers);

    if (const auto* sent = commands.getRegistry().find ("options.sentUsageNumbers"))
    {
        auto button = std::make_unique<juce::TextButton> (words::settingsPanel::texts::show);
        setButtonIntent (*button, ButtonIntent::open);
        button->changeWidthToFitText (SettingsTint::controlHeight);
        const auto width = button->getWidth();
        button->onClick = [this] { commands.invoke ("options.sentUsageNumbers"); };
        addRow (privacy, words::settingsPanel::rows::usageNumbersSent, sent->description).setControl (std::move (button), width);
    }
}

//==============================================================================
struct SettingsPanel::ChatSetupWatch final : public ChatSetup::Listener
{
    ChatSetupWatch (ChatSetup& s, std::function<void()> told)
        : setup (s),
          changed (std::move (told))
    {
        setup.addListener (this);
    }

    ~ChatSetupWatch() override { setup.removeListener (this); }

    void chatSetupChanged() override { changed(); }

    ChatSetup& setup;
    const std::function<void()> changed;
    SettingRow* modelRow = nullptr;
    bool hasAsked = false; // for the models, as their row came into view
};

void SettingsPanel::addAssistantRows()
{
    if (actions.chatSetup == nullptr)
        return;

    namespace said = words::settingsPanel::assistant;
    auto& setup = *actions.chatSetup;

    // Whose model answers, and then what that one needs: another server's address, a key, the model.
    auto& providerRow = addRow (assistant, said::provider, said::providerAbout);
    auto& addressRow = addRow (assistant, said::address, said::addressAbout);
    auto& keyRow = addRow (assistant, said::key, {});
    auto& modelRow = addRow (assistant, said::model, {});
    auto& leavesRow = addRow (assistant, said::leaves, {});

    {
        auto box = std::make_unique<juce::ComboBox>();
        auto& made = *box;
        addChatProviders (made);
        made.onChange = [&setup, &made] { setup.setProvider (getChatProvider (made)); };
        providerRow.refresh = [&setup, &made] { showChatProvider (made, setup.getProvider()); };
        providerRow.isModified = [&setup] { return setup.getProvider() != ChatProvider::none; };
        providerRow.reset = [&setup] { setup.setProvider (ChatProvider::none); };
        providerRow.setControl (std::move (box), SettingsTint::choiceWidth);
    }

    // The address, taken on Return, as the keys leave it and as a key is saved: each new one asks another server.
    std::function<void()> takeAddress;

    {
        auto field = std::make_unique<juce::TextEditor>();
        auto& made = *field;
        made.setFont (getBodyFont());
        made.setSize (SettingsTint::choiceWidth, SettingsTint::controlHeight);
        takeAddress = [this, &setup, &made, &addressRow, &keyRow]
        {
            const auto isInUse = setup.getProvider() != ChatProvider::other || made.getText().trim() == setup.getAddress();

            if (isInUse && addressRow.getNote().isEmpty())
                return;

            // The one in use typed again after one that wasn't taken: why that one wasn't is said no more.
            addressRow.setNote (isInUse ? juce::String() : setup.setAddress (made.getText()));
            keyRow.setNote ({});
            refreshSoon();
        };
        made.onReturnKey = takeAddress;
        made.onFocusLost = takeAddress;
        addressRow.refresh = [&setup, &made, &addressRow]
        {
            addressRow.setAvailable (setup.getProvider() == ChatProvider::other);
            made.setTextToShowWhenEmpty (said::addressExample, getPalette (made).textMuted);

            // One that wasn't taken stays, to be put right, with why under it.
            if (! made.hasKeyboardFocus (true) && addressRow.getNote().isEmpty())
                made.setText (setup.getAddress(), juce::dontSendNotification);
        };
        addressRow.setControl (std::move (field), SettingsTint::choiceWidth);
    }

    {
        auto control = std::make_unique<ApiKeyControl>();
        auto& made = *control;
        made.onKeep = [&setup, &addressRow, takeAddress] (const juce::String& key)
        {
            // For the server whose address shows, and no other: one typed and not taken yet is taken now, which a key typed
            // before it wasn't for, and one that isn't taken leaves the server before it in use, which gets no key meanwhile.
            const auto server = identifyChatServer (setup);
            takeAddress();
            const auto isForShown = addressRow.getNote().isEmpty() && identifyChatServer (setup) == server;
            return isForShown || key.isEmpty() ? setup.setKey (key) : addressRow.getNote();
        };
        made.onKept = [this, &keyRow] (const juce::String& whyNot)
        {
            keyRow.setNote (whyNot);
            refreshSoon();
        };
        made.onGetKey = [&setup] { juce::URL (getFacts (setup.getProvider()).keyPage).launchInDefaultBrowser(); };
        keyRow.refresh = [&setup, &made, &keyRow]
        {
            const auto& facts = getFacts (setup.getProvider());
            keyRow.setAvailable (facts.takesKey && setup.getAddress().isNotEmpty());
            keyRow.setDescriptionText (describeChatKey (setup));
            made.show (identifyChatServer (setup), setup.hasKey(), juce::String (facts.keyPage).isNotEmpty());
        };
        const auto width = made.getWidth();
        keyRow.setControl (std::move (control), width);
    }

    {
        auto control = std::make_unique<ChatModelControl> (setup);
        auto& made = *control;
        modelRow.refresh = [&setup, &made, &modelRow]
        {
            const auto name = setup.getServerName();
            const auto canType = setup.getProvider() == ChatProvider::other;
            modelRow.setAvailable (setup.canAskForModels());
            modelRow.setDescriptionText (canType ? juce::String (said::modelAboutTyped (name)) : juce::String (said::modelAbout (name)));
            modelRow.setNote (setup.getProblem());
            made.show();
        };
        const auto width = made.getWidth();
        modelRow.setControl (std::move (control), width);
    }

    leavesRow.refresh = [&setup, &leavesRow]
    {
        leavesRow.setAvailable (setup.getProvider() != ChatProvider::none);
        leavesRow.setDescriptionText (describeWhatLeaves (setup));
    };

    // As another server is chosen, by hand or by the row's Reset, a key typed for the one before is gone at once, never to be
    // saved for this one, and so is why an address or a key wasn't taken.
    const auto follow = [this, &setup, &addressRow, &keyRow, server = identifyChatServer (setup)]() mutable
    {
        if (auto now = identifyChatServer (setup); now != server)
        {
            server = std::move (now);
            addressRow.setNote ({});
            keyRow.setNote ({});
        }

        keyRow.update();
        refreshSoon();
    };

    chatSetupWatch = std::make_unique<ChatSetupWatch> (setup, follow);
    chatSetupWatch->modelRow = &modelRow;
}

// The models asked for once as their row comes into view, as a server may have been started, or have another model, since they
// were listed; never as the settings open at something else, since a provider on the web would be reached for nothing.
void SettingsPanel::askForModelsInView()
{
    if (chatSetupWatch == nullptr || chatSetupWatch->hasAsked || onShortcuts || ! chatSetupWatch->modelRow->isVisible()
        || ! chatSetupWatch->modelRow->getBounds().intersects (listView->getViewArea()))
        return;

    chatSetupWatch->hasAsked = true;
    chatSetupWatch->setup.askForModels();
}

//==============================================================================
// AI Control's Copy Setup and New Token, side by side in its row.
namespace
{
    // AI Control's port: its value taken (each new port moves the server and makes a new token) on Return, as the keys leave
    // it, or as a value is typed or set whole (a screen reader's), never at each step of a drag, the wheel or the arrow keys.
    class PortField final : public NumberField
    {
    public:
        using NumberField::NumberField;

        std::function<void()> onTake;

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::returnKey)
            {
                take();
                return true;
            }

            const juce::ScopedValueSetter<bool> steps (stepping, true);
            return NumberField::keyPressed (key);
        }

        void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
        {
            const juce::ScopedValueSetter<bool> steps (stepping, true);
            NumberField::mouseWheelMove (event, wheel);
        }

        void focusLost (FocusChangeType cause) override
        {
            NumberField::focusLost (cause);
            take();
        }

        void valueChanged() override
        {
            NumberField::valueChanged();

            if (! stepping && ! isMouseButtonDown (true))
                take();
        }

    private:
        bool stepping = false; // a key or the wheel steps it now

        void take()
        {
            if (onTake != nullptr)
                onTake();
        }
    };

    class AiControlButtons final : public juce::Component
    {
    public:
        AiControlButtons()
        {
            for (auto* button : { &copySetup, &newToken })
            {
                setButtonIntent (*button, ButtonIntent::act);
                addAndMakeVisible (*button);
            }

            setSize (getWidthOf (copySetup) + Space::s + getWidthOf (newToken), SettingsTint::controlHeight);
        }

        // Each as wide as its name, each time anew, as a layout too narrow for them cuts them.
        void resized() override
        {
            auto area = getLocalBounds();
            copySetup.setBounds (area.removeFromLeft (getWidthOf (copySetup)));
            area.removeFromLeft (Space::s);
            newToken.setBounds (area.removeFromLeft (getWidthOf (newToken)));
        }

        static int getWidthOf (juce::TextButton& button) { return button.getBestWidthForHeight (SettingsTint::controlHeight); }

        juce::TextButton copySetup { words::settingsPanel::texts::copySetup }, newToken { words::settingsPanel::texts::newToken };
    };

    class ModelButtons final : public juce::Component
    {
    public:
        ModelButtons()
        {
            setButtonIntent (show, ButtonIntent::open);
            setButtonIntent (remove, ButtonIntent::act);

            for (auto* button : { &show, &remove })
                addAndMakeVisible (*button);

            setSize (getWidthOf (show) + Space::s + getWidthOf (remove), SettingsTint::controlHeight);
        }

        // Named for what the model's window is opened for: to download it, or, once it is there, to read about it. The longer
        // name comes first, which the row makes room for.
        void setInstalled (bool isInstalled)
        {
            show.setButtonText (isInstalled ? words::settingsPanel::texts::show : words::settingsPanel::texts::downloadModel);
            resized();
        }

        // Each as wide as its name, each time anew, as a layout too narrow for them cuts them.
        void resized() override
        {
            auto area = getLocalBounds();
            show.setBounds (area.removeFromLeft (getWidthOf (show)));
            area.removeFromLeft (Space::s);
            remove.setBounds (area.removeFromLeft (getWidthOf (remove)));
        }

        static int getWidthOf (juce::TextButton& button) { return button.getBestWidthForHeight (SettingsTint::controlHeight); }

        juce::TextButton show { words::settingsPanel::texts::downloadModel }, remove { words::settingsPanel::texts::removeModel };
    };

    juce::String describeModel (const StoredModel& model)
    {
        return words::settingsPanel::model (model.getInfo().about, describeModelState (model));
    }

    // How AI Control stands, then what its buttons do.
    juce::String describeAiControl (const AiControl& control)
    {
        const auto standing = [&control]() -> juce::String
        {
            switch (control.getState())
            {
                case AiControl::State::off:
                    return words::settingsPanel::aiOff;
                case AiControl::State::listening:
                    return words::settingsPanel::aiListening (control.getAddress());
                case AiControl::State::failed:
                    return words::settingsPanel::aiNotListening (control.getWhyNot());
            }

            return {};
        }();

        return standing + " " + juce::String (words::settingsPanel::aiButtons);
    }
} // namespace

struct SettingsPanel::AiControlWatch final : public AiControl::Listener
{
    AiControlWatch (AiControl& c, std::function<void()> told)
        : control (c),
          changed (std::move (told))
    {
        control.addListener (this);
    }

    ~AiControlWatch() override { control.removeListener (this); }

    void aiControlChanged() override { changed(); }

    AiControl& control;
    const std::function<void()> changed;
};

struct SettingsPanel::ModelWatch final : private juce::ChangeListener
{
    ModelWatch (ModelStore& m, std::function<void()> told)
        : store (m),
          changed (std::move (told))
    {
        for (int i = 0; i < store.size(); ++i)
            store[i].addChangeListener (this);
    }

    ~ModelWatch() override
    {
        for (int i = 0; i < store.size(); ++i)
            store[i].removeChangeListener (this);
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { changed(); }

    ModelStore& store;
    const std::function<void()> changed;
};

void SettingsPanel::addModelRows()
{
    if (actions.models == nullptr || actions.showModel == nullptr)
        return;

    auto& store = *actions.models;

    for (int i = 0; i < store.size(); ++i)
    {
        auto& model = store[i];
        auto& row = addRow (models, model.getInfo().name, describeModel (model));
        auto made = std::make_unique<ModelButtons>();
        auto& shown = *made;
        shown.show.onClick = [this, id = model.getInfo().id] { actions.showModel (id); };
        shown.remove.onClick = [&model] { model.remove(); };
        row.refresh = [&model, &row, &shown]
        {
            row.setDescriptionText (describeModel (model));
            row.setWarning (model.getState() == StoredModel::State::failed);
            shown.setInstalled (model.isInstalled());
            shown.remove.setEnabled (model.getState() != StoredModel::State::downloading && model.isInstalled());
        };
        const auto width = shown.getWidth();
        row.setControl (std::move (made), width);
    }

    modelWatch = std::make_unique<ModelWatch> (store, [this] { refreshSoon(); });
}

void SettingsPanel::addAiControlRows()
{
    // Its switch, as its command switches it; none of its rows without that command.
    if (commands.getRegistry().find ("options.aiControl") == nullptr)
        return;

    addSwitch (aiControl, "options.aiControl", Settings::aiControl);

    // The tools it offers, by the setting's words.
    {
        auto& row = addRow (aiControl, words::settingsPanel::rows::aiTools, words::settingsPanel::rows::smallForLocalModels);
        auto box = std::make_unique<juce::ComboBox>();
        auto& made = *box;
        made.addItemList (juce::StringArray { juce::String (words::settingsPanel::texts::smallTools),
                                              juce::String (words::settingsPanel::texts::fullTools) },
                          1);
        const auto toolWords = Settings::aiControlTools.getWords();
        made.onChange = [this, &made, toolWords]
        {
            if (const auto index = made.getSelectedItemIndex(); juce::isPositiveAndBelow (index, toolWords.size()))
                settings.set (Settings::aiControlTools, toolWords[index]);
        };
        row.refresh = [this, &made, toolWords]
        {
            made.setSelectedItemIndex (juce::jmax (0, toolWords.indexOf (settings.get (Settings::aiControlTools))),
                                       juce::dontSendNotification);
        };
        row.isModified = [this] { return settings.get (Settings::aiControlTools) != Settings::aiControlTools.defaultValue; };
        row.reset = [this] { settings.set (Settings::aiControlTools, Settings::aiControlTools.defaultValue); };
        row.setControl (std::move (box), SettingsTint::choiceWidth);
    }

    // The port, taken on Return or as the keys leave it rather than at each step, each of which would move the server.
    {
        constexpr auto range = Settings::aiControlPort.range;
        auto& row = addRow (aiControl, words::settingsPanel::rows::aiPort,
                            words::settingsPanel::aiPort (juce::roundToInt (range.least), juce::roundToInt (range.greatest)));
        auto field = std::make_unique<PortField> (words::settingsPanel::texts::aiPort, range.least, range.greatest, 1.0,
                                                  Settings::aiControlPort.defaultValue);
        field->wheelNeedsFocus = true;
        auto& made = *field;
        made.textFromValueFunction = [] (double port) { return juce::String (juce::roundToInt (port)); };
        made.valueFromTextFunction = [] (const juce::String& text) { return text.retainCharacters ("0123456789").getDoubleValue(); };
        made.updateText();
        const auto keep = [this, &made] { settings.set (Settings::aiControlPort, (double) juce::roundToInt (made.getValue())); };
        made.onTake = keep;
        row.refresh = [this, &made]
        {
            if (! made.isMouseButtonDown (true) && ! made.hasKeyboardFocus (true))
                made.setValue (settings.get (Settings::aiControlPort), juce::dontSendNotification);
        };
        row.isModified = [this]
        { return juce::roundToInt (settings.get (Settings::aiControlPort)) != juce::roundToInt (Settings::aiControlPort.defaultValue); };
        row.reset = [this] { settings.set (Settings::aiControlPort, Settings::aiControlPort.defaultValue); };
        row.setControl (std::move (field), SettingsTint::numberWidth);
    }

    // How it stands, with Copy Setup (what an AI app's settings take to reach it) and New Token.
    auto* control = actions.aiControl;

    if (control == nullptr)
        return;

    auto& row = addRow (aiControl, words::settingsPanel::rows::aiConnection, describeAiControl (*control));
    auto buttons = std::make_unique<AiControlButtons>();
    auto& made = *buttons;
    made.copySetup.onClick = [control] { juce::SystemClipboard::copyTextToClipboard (control->getClientSetup()); };
    made.newToken.onClick = [this, control]
    {
        control->makeNewToken();
        refreshSoon();
    };
    row.refresh = [control, &row, &made]
    {
        row.setDescriptionText (describeAiControl (*control));
        row.setWarning (control->getState() == AiControl::State::failed);
        made.copySetup.setEnabled (control->getToken().isNotEmpty());
    };
    const auto width = made.getWidth();
    row.setControl (std::move (buttons), width);
    aiControlWatch = std::make_unique<AiControlWatch> (*control, [this] { refreshSoon(); });
}

//==============================================================================
void SettingsPanel::refreshAll()
{
    cancelPendingUpdate(); // read now: what marked it meanwhile is read with the rest
    ++reads;
    updateAudio();
    updateMidi();

    for (auto& row : rows)
    {
        row->update();
    }

    layOutList();
}

void SettingsPanel::refreshSoon()
{
    triggerAsyncUpdate();
}

void SettingsPanel::handleAsyncUpdate()
{
    refreshAll();
}

void SettingsPanel::settingChanged (const juce::String&)
{
    refreshSoon();
}

void SettingsPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refreshSoon();
}

void SettingsPanel::projectChanged()
{
    refreshSoon();
}

void SettingsPanel::songChanged (const SongChanges& changes)
{
    // The delay names the devices that look ahead, on their tracks; live MIDI, its track.
    if (! (changes.devices || changes.tracks))
        return;

    const auto before = liveMidiRow->getDescriptionText();
    liveMidiRow->update();

    if (updateDelay() || liveMidiRow->getDescriptionText() != before)
        layOutList();
}

namespace
{
    // Whether two lists of delays say the same: the whole, and each device's name and delay.
    bool isSameDelay (const DelayCompensation& a, const DelayCompensation& b)
    {
        if (! juce::exactlyEqual (a.seconds, b.seconds) || a.devices.size() != b.devices.size())
            return false;

        for (size_t i = 0; i < a.devices.size(); ++i)
            if (a.devices[i].first != b.devices[i].first || ! juce::exactlyEqual (a.devices[i].second, b.devices[i].second))
                return false;

        return true;
    }
} // namespace

void SettingsPanel::pollWhatTellsNoOne()
{
    // A few times a second, what tells no one:
    // - the delay the engine waits for, which changes without the song (a plug-in that reports its latency late), and Low
    //   Latency's switch, told by the device's change only where it changes the buffer (none smaller, or none open);
    // - each device's delay, which a plug-in changes as it plays, telling only the song's playback session (a new plan),
    //   at every third look, at least once a second, unless the delay was worked out at this look anyway: the whole list
    //   worked out;
    // - the layout in use, which the system tells no window JUCE makes as it is switched (WM_INPUTLANGCHANGE on Windows,
    //   which neither JUCE nor the computer keyboard hears);
    // - the track live MIDI plays, which the song's playback session moves to as the selection changes, telling no one (its
    //   name, a change of the song's, is told: songChanged()).
    // Each row read again, and the list laid out, only once what it shows changed.
    auto changed = false;
    ++looks.delays;
    const auto devicesDue = ++looksSinceDeviceDelays >= looksBetweenDeviceDelays;

    if (engine.isLowLatency() != polledLowLatency
        || ! juce::exactlyEqual (polledDelay, projectContext.hasProject() ? getEngineDelaySeconds (projectContext) : 0.0))
    {
        changed = updateDelay();
    }
    else if (devicesDue)
    {
        ++looks.deviceDelays;

        if (! isSameDelay (getDelayCompensation (projectContext), shownCompensation))
            changed = updateDelay();
    }

    if (devicesDue)
        looksSinceDeviceDelays = 0;

    if (keysRow != nullptr)
    {
        ++looks.layouts;

        if (computerKeyboard.getLayout().getFingerprint() != polledLayout)
        {
            keysRow->update();
            changed = true;
        }
    }

    ++looks.liveTracks;

    if (getLiveMidiTrack (projectContext) != shownLiveTrack)
    {
        liveMidiRow->update();
        changed = true;
    }

    if (changed)
        layOutList();
}

void SettingsPanel::search (const juce::String& text)
{
    if (searchField.getText() != text)
        searchField.setText (text, false);

    // The filter VS Code's Filter puts in its search, and the words.
    searchWords = getWords (text);
    searching = ! searchWords.isEmpty();
    modifiedOnly = searchWords.contains (modifiedFilter);
    searchWords.removeString (modifiedFilter);
    clearButton.setEnabled (text.isNotEmpty());

    if (! clearButton.hasKeyboardFocus (false) && ! filterButton.hasKeyboardFocus (false))
        resetSearchStop();

    if (onShortcuts)
    {
        onShortcuts = false;
        shortcutPage->setVisible (false);
        listView->setVisible (true);
    }

    layOutList();
    listView->setViewPosition (0, 0);
    markGroupInView();
}

void SettingsPanel::showGroup (Group group)
{
    onShortcuts = group == shortcuts;
    shortcutPage->setVisible (onShortcuts);
    listView->setVisible (! onShortcuts);

    if (onShortcuts)
    {
        noResults.setVisible (false);
        contents->mark (shortcuts);
        return;
    }

    // A group the search hides: the search goes.
    if (getGroupTop (group) < 0 && searching)
        search ({});

    layOutList();
    clickedGroup = group;
    listView->setViewPosition (0, juce::jmax (0, getGroupTop (group)));
    markGroupInView();
}

std::vector<SettingsGroup> SettingsPanel::getListedGroups() const
{
    std::vector<Group> listed;

    for (size_t i = 0; i < groups.size(); ++i)
        if (titles[(int) i]->isVisible())
            listed.push_back (groups[i]);

    return listed;
}

int SettingsPanel::getCount (Group group) const
{
    return contents->getCount (group);
}

std::optional<SettingsGroup> SettingsPanel::getMarkedGroup() const
{
    return contents->getMarked();
}

juce::Rectangle<int> SettingsPanel::getContentsEntry (Group group) const
{
    if (auto* entry = contents->find (group); entry != nullptr && entry->isVisible())
        return getLocalArea (entry, entry->getLocalBounds());

    return {};
}

int SettingsPanel::getGroupTop (std::optional<Group> group) const
{
    const auto at = std::find (groups.begin(), groups.end(), group.value_or (shortcuts));
    const auto index = (int) std::distance (groups.begin(), at);
    return group.has_value() && at != groups.end() && titles[index]->isVisible() ? titles[index]->getY() : -1;
}

SettingRow* SettingsPanel::findRow (const juce::String& title) const
{
    for (const auto& row : rows)
        if (row->title == title)
            return row.get();

    return nullptr;
}

juce::Array<SettingRow*> SettingsPanel::getShownRows() const
{
    juce::Array<SettingRow*> shown;

    for (const auto& row : rows)
        if (row->isVisible())
            shown.add (row.get());

    return shown;
}

bool SettingsPanel::showsNoResults() const
{
    return noResults.isVisible();
}

void SettingsPanel::layOutList()
{
    const auto width = juce::jmax (0, listView->getWidth() - listView->getScrollBarThickness());
    const auto leftInset = isNarrow() ? SettingsTint::narrowRowInset : SettingsTint::rowInset;
    auto y = 0;
    auto found = 0;

    for (int i = 0; i < (int) groups.size(); ++i)
    {
        auto count = 0;
        auto top = y + GroupTitle::getTitleHeight();
        titles[i]->setLeftInset (leftInset);

        for (auto& row : rows)
        {
            if (row->group != groups[(size_t) i])
                continue;

            const auto shown = row->isAvailable() && row->matches (searchWords) && (! modifiedOnly || row->isModifiedNow());
            row->setVisible (shown);

            if (! shown)
                continue;

            row->setLeftInset (leftInset);
            const auto height = row->getHeightForWidth (width);
            row->setBounds (0, top, width, height);
            top += height;
            ++count;
        }

        titles[i]->setVisible (count > 0);
        contents->show (groups[(size_t) i], count > 0, searching ? count : 0);

        if (count > 0)
        {
            titles[i]->setBounds (0, y, width, GroupTitle::getTitleHeight());
            y = top;
        }

        found += count;
    }

    list->setSize (width, y);
    contents->resized();

    const auto none = searching && found == 0;
    noResults.setVisible (none && ! onShortcuts);
    countLabel.setText (! searching  ? juce::String()
                        : found == 0 ? juce::String (words::settingsPanel::found::none)
                                     : juce::String (words::settingsPanel::found::some (found)),
                        juce::dontSendNotification);
    placeSearchEnd();
    markGroupInView();
}

juce::String SettingsPanel::getCountText() const
{
    return countLabel.getText();
}

void SettingsPanel::placeSearchEnd()
{
    // Inside the field's right end, as VS Code's search-container-widgets: Filter, Clear before it, and the count before
    // them, raised as its badge's padding raises it; the text typed stops before them.
    const auto field = searchField.getBounds();
    const auto size = SettingsTint::searchButtonSize, inset = SettingsTint::searchButtonInset;
    filterButton.setBounds (field.getRight() - inset - size, field.getY() + inset, size, size);
    clearButton.setBounds (filterButton.getX() - size, field.getY() + inset, size, size);

    const auto text = countLabel.getText();
    const auto textWidth = text.isEmpty() ? 0 : (int) std::ceil (juce::GlyphArrangement::getStringWidth (countLabel.getFont(), text));
    const auto countRight = clearButton.getX() - SettingsTint::countGap;
    countLabel.setBounds (countRight - textWidth, field.getY(), textWidth, field.getHeight() - SettingsTint::countRaise);
    searchField.setBorder ({ 0, 0, 0, field.getRight() - (text.isEmpty() ? clearButton.getX() : countLabel.getX()) });
}

juce::PopupMenu SettingsPanel::getFilterMenu()
{
    // As VS Code's Filter's menu, of which Phazite has the one filter that means something here.
    juce::PopupMenu menu;
    juce::PopupMenu::Item item (words::settingsPanel::texts::modified);
    item.action = [safeThis = juce::Component::SafePointer<SettingsPanel> (this)]
    {
        if (safeThis != nullptr)
            safeThis->addFilter (modifiedFilter);
    };
    menu.addItem (std::move (item));
    return menu;
}

juce::PopupMenu SettingsPanel::getContentsMenu()
{
    // What the table of contents lists, the one shown ticked; Phazite's own, as VS Code hides its table of contents when narrow.
    juce::PopupMenu menu;
    const auto marked = getMarkedGroup();
    const auto addEntry = [this, &menu, &marked] (Group group, const juce::String& text)
    {
        juce::PopupMenu::Item item (text);
        item.isTicked = group == marked;
        item.action = [safeThis = juce::Component::SafePointer<SettingsPanel> (this), group]
        {
            if (safeThis != nullptr)
                safeThis->showGroup (group);
        };
        menu.addItem (std::move (item));
    };

    for (const auto& group : getListedGroups())
    {
        const auto count = getCount (group);
        const auto name = getGroupName (group);
        addEntry (group, count > 0 ? juce::String (words::settingsPanel::contentsMenu::counted (name, count)) : name);
    }

    menu.addSeparator();
    addEntry (shortcuts, getGroupName (shortcuts));
    return menu;
}

void SettingsPanel::resetSearchStop()
{
    clearButton.setWantsKeyboardFocus (clearButton.isEnabled());
    filterButton.setWantsKeyboardFocus (! clearButton.isEnabled());
}

std::unique_ptr<juce::ComponentTraverser> SettingsPanel::createKeyboardFocusTraverser()
{
    // The order the card's (ModalCard.h), but the keys go to the search as the settings open, not to Contents before it.
    struct SearchFirst : public juce::KeyboardFocusTraverser
    {
        explicit SearchFirst (SettingsPanel& owner)
            : panel (owner)
        {
        }

        juce::Component* getDefaultComponent (juce::Component* parent) override
        {
            if (parent == &panel && panel.searchField.isShowing())
                return &panel.searchField;

            if (auto* outer = panel.getParentComponent())
                if (auto traverser = outer->createKeyboardFocusTraverser())
                    return traverser->getDefaultComponent (parent);

            return juce::KeyboardFocusTraverser::getDefaultComponent (parent);
        }

        SettingsPanel& panel;
    };

    return std::make_unique<SearchFirst> (*this);
}

void SettingsPanel::addFilter (const juce::String& filter)
{
    // Into the search, once, after what is typed there; the keys back in the field.
    if (! getWords (searchField.getText()).contains (filter))
        search ((searchField.getText().trimEnd() + " " + filter).trimStart());

    searchField.grabKeyboardFocus();
    searchField.moveCaretToEnd();
}

void SettingsPanel::setContentsWidth (int width)
{
    contentsWidth = juce::jlimit (SettingsTint::tocMinimumWidth,
                                  juce::jmax (SettingsTint::tocMinimumWidth, getWidth() - SettingsTint::listMinimumWidth), width);
    resized();
}

void SettingsPanel::rowFocused (SettingRow& row)
{
    // The row focused last, washed until another is (VS Code's list's focused row).
    if (auto* before = focusedRow.getComponent(); before != nullptr && before != &row)
        before->setFocusedRow (false);

    focusedRow = &row;
    row.setFocusedRow (true);
    scrollRowIntoView (row);
}

void SettingsPanel::markGroupInView()
{
    if (contents == nullptr || listView == nullptr)
        return;

    if (onShortcuts)
    {
        contents->mark (shortcuts);
        return;
    }

    const auto top = listView->getViewPositionY();
    const auto atEnd = top >= list->getHeight() - listView->getViewHeight() - 1;
    std::optional<Group> inView;

    for (int i = 0; i < (int) groups.size(); ++i)
        if (titles[i]->isVisible() && (! inView.has_value() || titles[i]->getY() <= top + 1))
            inView = groups[(size_t) i];

    // The last group clicked, while the list, at its end, can't bring its title to the top.
    if (! atEnd || getGroupTop (clickedGroup) < 0)
        clickedGroup = {};

    contents->mark (clickedGroup.has_value() ? clickedGroup : inView);
    askForModelsInView();
}

void SettingsPanel::scrollRowIntoView (SettingRow& row)
{
    const auto top = listView->getViewPositionY();
    const auto height = listView->getViewHeight();

    if (row.getY() < top)
        listView->setViewPosition (0, row.getY());
    else if (row.getBottom() > top + height)
        listView->setViewPosition (0, juce::jmin (row.getY(), row.getBottom() - height));
}

void SettingsPanel::paint (juce::Graphics& g)
{
    // On the editor's background, as the card's body and VS Code's Settings editor: a line under the search
    // (settings.headerBorder), and the sash's between the table of contents and the list (settings.sashBorder).
    const auto& p = getPalette (*this);
    g.fillAll (p.background);
    g.setColour (p.panelBorder);
    g.fillRect (SettingsTint::sideInset, searchField.getBottom() + SettingsTint::lineGap, getWidth() - 2 * SettingsTint::sideInset, 1);

    if (! isNarrow())
        g.fillRect (shownContentsWidth, listView->getY(), 1, listView->getHeight());
}

void SettingsPanel::resized()
{
    const auto width = getWidth();

    // The table of contents at the width kept, as far as the list keeps its least; none where both don't fit at their least
    // (VS Code's narrow-width), the rows' contents further in then, and Contents at the search's left in its place.
    const auto narrow = width < SettingsTint::tocWidth + SettingsTint::listMinimumWidth;
    auto search = juce::Rectangle<int> (SettingsTint::sideInset, SettingsTint::headerTop, width - 2 * SettingsTint::sideInset,
                                        SettingsTint::searchHeight);
    contentsButton.setVisible (narrow);

    if (narrow)
    {
        const auto size = SettingsTint::searchButtonSize;
        contentsButton.setBounds (search.getX(), search.getCentreY() - size / 2, size, size);
        search.removeFromLeft (size + Space::xs);
    }

    searchField.setBounds (search);

    const auto line = searchField.getBottom() + SettingsTint::lineGap;
    const auto body = line + 1 + SettingsTint::bodyTop;
    const auto bodyHeight = juce::jmax (0, getHeight() - body);
    noResults.setBounds (SettingsTint::sideInset, line + 1 + SettingsTint::noResultsTop, width - 2 * SettingsTint::sideInset,
                         SettingsTint::lineHeight);
    shownContentsWidth = narrow ? 0 : juce::jlimit (SettingsTint::tocMinimumWidth, width - SettingsTint::listMinimumWidth, contentsWidth);
    contents->setVisible (! narrow);
    contents->setBounds (SettingsTint::sideInset, body, juce::jmax (0, shownContentsWidth - SettingsTint::sideInset), bodyHeight);
    sash.setVisible (! narrow);

    if (! narrow)
        sash.place ({ shownContentsWidth, body, 1, bodyHeight });

    const auto right = juce::Rectangle<int> (shownContentsWidth, body, width - shownContentsWidth, bodyHeight);
    listView->setBounds (right);
    shortcutPage->setBounds (right);
    layOutList();
    repaint();
}

//==============================================================================
ShortcutSettings::ShortcutSettings (CommandBridge& commands, const ComputerKeyboard& computerKeyboard,
                                    std::function<void (const juce::String&)> chooseKeymap)
    : editor (commands, computerKeyboard)
{
    setTitle (words::settingsPanel::titles::shortcuts);
    keymapLabel.setText (words::settingsPanel::labels::keymap, juce::dontSendNotification);
    keymapLabel.setFont (getNameFont());
    keymapLabel.setBorderSize ({});
    setThemeColour (keymapLabel, juce::Label::textColourId, &Palette::heading);

    const auto keymaps = Keymap::getBuiltIn();

    for (int i = 0; i < keymaps.size(); ++i)
        keymapBox.addItem (keymaps[i].name, i + 1);

    keymapBox.setTitle (words::settingsPanel::titles::keymap);
    keymapBox.setDescription (words::settingsPanel::descriptions::whichAppsShortcutsTo);
    keymapBox.setText (commands.getKeymap().name, juce::dontSendNotification);
    keymapBox.setTooltip (words::settingsPanel::descriptions::whichAppsShortcutsTo);
    keymapBox.onChange = [this, choose = std::move (chooseKeymap)]
    {
        if (choose != nullptr)
            choose (keymapBox.getText());
    };

    addAndMakeVisible (keymapLabel);
    addAndMakeVisible (keymapBox);
    addAndMakeVisible (editor);
}

void ShortcutSettings::resized()
{
    // In the settings' list's place, its sides where the rows' contents are.
    auto area =
        getLocalBounds().withTrimmedLeft (SettingsTint::rowInset).withTrimmedRight (SettingsTint::sideInset).withTrimmedBottom (Space::l);
    auto top = area.removeFromTop (SettingsTint::controlHeight);
    keymapLabel.setBounds (top.removeFromLeft (ShortcutsTint::keymapLabelWidth));
    keymapBox.setBounds (top.withWidth (juce::jmin (top.getWidth(), ShortcutsTint::keymapBoxWidth)));
    area.removeFromTop (Space::m);
    editor.setBounds (area);
}
} // namespace phazite::ui
