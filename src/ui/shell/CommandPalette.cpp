// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CommandPalette.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

namespace
{
    constexpr int rowHeight = ListRow::height; // as VS Code's quick input's
    constexpr int numVisibleRows = 14;
} // namespace

CommandPalette::CommandPalette (CommandBridge& bridge)
    : commands (bridge),
      list (words::commandPalette::texts::commands, this)
{
    setTitle (words::commandPalette::titles::commandPalette);

    searchField.setTitle (words::commandPalette::titles::searchCommands);
    searchField.setTextToShowWhenEmpty (words::commandPalette::placeholders::typeACommandE, getPalette (*this).textMuted);
    searchField.setFont (juce::FontOptions (TextSize::body)); // as VS Code's quick input
    searchField.addListener (this);
    searchField.setWantsKeyboardFocus (true);
    searchField.onNavigationKey = [this] (const juce::KeyPress& key) { return moveSelection (key); };

    list.setRowHeight (rowHeight);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);

    addAndMakeVisible (searchField);
    addAndMakeVisible (list);

    updateResults();
    setSize (Popup::pickerWidth, controlHeight + Space::s + rowHeight * numVisibleRows + Space::s * 2);
}

void CommandPalette::show (CommandBridge& bridge, juce::Component& anchor)
{
    auto* topLevel = anchor.getTopLevelComponent();

    // One search at a time: shown already, it takes the keys again, what was typed selected to type over. One that was
    // dismissed is hidden before it is deleted, and is none.
    for (auto* child : topLevel->getChildren())
        if (const auto* open = dynamic_cast<juce::CallOutBox*> (child); open != nullptr && open->isVisible())
            for (auto* content : open->getChildren())
                if (auto* shown = dynamic_cast<CommandPalette*> (content))
                {
                    shown->searchField.grabKeyboardFocus();
                    shown->searchField.selectAll();
                    return;
                }

    auto palette = std::make_unique<CommandPalette> (bridge);
    auto* searchField = &palette->searchField;

    auto& box =
        juce::CallOutBox::launchAsynchronously (std::move (palette), topLevel->getLocalArea (&anchor, anchor.getLocalBounds()), topLevel);
    box.setArrowSize (0.0f); // a list that hangs from what opened it, as VS Code's quick input, without an arrow

    if (findWindowForPopups (anchor) != nullptr)
        FrostedGlass::putBehind (box, FrostedGlass::Shape::outlined, false); // on frosted glass, as VS Code's quick input

    // Type straight away, once the call-out is on screen.
    juce::MessageManager::callAsync (
        [field = juce::Component::SafePointer<juce::TextEditor> (searchField)]
        {
            if (field != nullptr)
                field->grabKeyboardFocus();
        });
}

void CommandPalette::resized()
{
    auto area = getLocalBounds().reduced (Space::s);
    searchField.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);
    list.setBounds (area);
}

bool CommandPalette::moveSelection (const juce::KeyPress& key)
{
    // The search field keeps the focus; the arrow keys move through the list.
    const auto row = list.getSelectedRow();

    if (key == juce::KeyPress::downKey)
    {
        list.selectRow (juce::jmin (row + 1, results.size() - 1));
        return true;
    }

    if (key == juce::KeyPress::upKey)
    {
        list.selectRow (juce::jmax (row - 1, 0));
        return true;
    }

    return false;
}

void CommandPalette::updateResults()
{
    results = commands.getRegistry().search (searchField.getText(), 50);
    list.updateContent();
    list.selectRow (0);
    list.repaint();
}

void CommandPalette::runSelected()
{
    const auto row = list.getSelectedRow();

    if (! juce::isPositiveAndBelow (row, results.size()))
        return;

    // Closing deletes this palette, so take what is needed first, then run the command once the
    // palette has gone (focus and keyboard then go back to the window).
    const auto id = results[row]->id;
    auto& bridge = commands;
    close();
    juce::MessageManager::callAsync ([&bridge, id] { bridge.invoke (id); });
}

void CommandPalette::close()
{
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

void CommandPalette::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, results.size()))
        return;

    const auto& p = getPalette (*this);
    const auto* command = results[row];
    const bool enabled = command->isEnabled == nullptr || command->isEnabled();

    auto area = juce::Rectangle<int> (width, height);

    if (selected)
    {
        g.setColour (p.accent);
        g.fillRoundedRectangle (area.toFloat().reduced (1.0f), cornerRadius);
    }

    const auto textColour = selected ? p.textOnAccent : p.text;
    const auto mutedColour = selected ? p.textOnAccent : p.textMuted;
    area.reduce (Space::s, 0);

    // The shortcut on the right, its keys each in a box as VS Code's, then the name, then the category in what's left.
    const auto shortcuts = commands.getShortcutDescriptions (command->id);

    if (! shortcuts.isEmpty())
    {
        const auto taken = drawKeyCaps (g, p, shortcuts[0], area.toFloat(), textColour);
        area.removeFromRight (juce::roundToInt (taken) + Space::s);
    }

    g.setColour (enabled ? textColour : textColour.withAlpha (0.5f));
    g.setFont (juce::FontOptions (TextSize::body));
    const auto name = getCurrentName (*command); // e.g. "Undo Change Volume"
    const auto nameWidth =
        juce::jmin (area.getWidth(), juce::roundToInt (juce::TextLayout::getStringWidth (g.getCurrentFont(), name)) + Space::m);
    g.drawText (name, area.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);

    g.setColour (mutedColour);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (command->category, area, juce::Justification::centredLeft, true);
}

void CommandPalette::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    list.selectRow (row);
    runSelected();
}

juce::String CommandPalette::getNameForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, results.size()))
        return {};

    const auto* command = results[row];
    const auto shortcuts = commands.getShortcutDescriptions (command->id);
    return getCurrentName (*command) + (shortcuts.isEmpty() ? juce::String() : ", " + shortcuts[0]);
}
} // namespace phazite::ui
