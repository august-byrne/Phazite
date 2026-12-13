// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CommandUI.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-input.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::input;

juce::String withShortcut (const CommandBridge& commands, const juce::String& text, const juce::String& commandID)
{
    // Up to two keys, such as a tool's letter and its digit.
    const auto keys = commands.getShortcutDescriptions (commandID);

    if (keys.isEmpty())
        return text;

    if (keys.size() == 1)
        return words::commandUI::withOneKey (text, showKeyCharacters (keys[0]));

    return words::commandUI::withTwoKeys (text, showKeyCharacters (keys[0]), showKeyCharacters (keys[1]));
}

juce::String formatKey (const juce::String& description)
{
    // JUCE puts " + " between the modifiers and the key, which can be "+" itself ("ctrl + +").
    juce::StringArray parts;
    auto rest = showKeyCharacters (description).trim(); // "#e9" as "É"

    for (; rest.contains (" + "); rest = rest.fromFirstOccurrenceOf (" + ", false, false))
        parts.add (rest.upToFirstOccurrenceOf (" + ", false, false));

    parts.add (rest);
    parts.trim();
    parts.removeEmptyStrings();

    for (auto& part : parts)
    {
        if (part == "spacebar")
            part = words::commandUI::keys::space;
        else if (part.startsWith ("cursor "))
            // not user text: the word JUCE's description puts before an arrow key's name, taken off
            part = part.fromFirstOccurrenceOf ("cursor ", false, false);

        part = part.substring (0, 1).toUpperCase() + part.substring (1);
    }

    return parts.joinIntoString ("+");
}

juce::String getKeyText (const CommandBridge& commands, const juce::String& commandID)
{
    const auto keys = commands.getShortcutDescriptions (commandID);
    return keys.isEmpty() ? juce::String() : formatKey (keys[0]);
}

juce::String getCommandName (const CommandBridge& commands, const juce::String& commandID)
{
    const auto* command = commands.getRegistry().find (commandID);
    return command != nullptr ? getCurrentName (*command) : juce::String();
}

void addCommandItem (juce::PopupMenu& menu, CommandBridge& commands, const juce::String& id)
{
    if (const auto commandID = commands.getCommandID (id); commandID != 0)
        menu.addCommandItem (&commands.getCommandManager(), commandID);
}

void addCommandItems (juce::PopupMenu& menu, CommandBridge& commands, std::initializer_list<const char*> ids)
{
    for (const auto* id : ids)
        addCommandItem (menu, commands, id);
}

void showColourMenu (juce::Component& target, std::optional<TrackColourKey> current, std::function<void (TrackColourKey)> onChosen)
{
    const auto& colours = getTrackColours();
    juce::PopupMenu menu;

    for (size_t i = 0; i < colours.size(); ++i)
    {
        auto swatch = std::make_unique<juce::DrawableRectangle>();
        swatch->setRectangle (juce::Parallelogram<float> (juce::Rectangle<float> (16.0f, 16.0f)));
        swatch->setCornerSize ({ 3.0f, 3.0f });
        swatch->setFill (getTrackHue (colours[i].key, target));

        juce::PopupMenu::Item item (colours[i].name);
        item.itemID = (int) i + 1;
        item.isTicked = colours[i].key == current;
        item.image = std::move (swatch);
        menu.addItem (std::move (item));
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                        [safeTarget = juce::Component::SafePointer<juce::Component> (&target), callback = std::move (onChosen)] (int result)
                        {
                            if (safeTarget != nullptr && result > 0 && result <= (int) getTrackColours().size()) // 0: dismissed
                                callback (getTrackColours()[(size_t) result - 1].key);
                        });
}
} // namespace phazite::ui
