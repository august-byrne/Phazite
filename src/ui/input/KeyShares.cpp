// SPDX-License-Identifier: AGPL-3.0-or-later
#include "KeyShares.h"
#include "CommandUI.h"

#include <PhaziteText/ui-input.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::input;

juce::Array<const Command*> findOthersWithKey (const CommandBridge& commands, const juce::String& commandID, const juce::KeyPress& key)
{
    juce::Array<const Command*> others;
    const auto& registry = commands.getRegistry();

    for (int i = 0; i < registry.getNumCommands(); ++i)
        if (const auto* command = registry.getCommand (i); command->id != commandID && commands.getKeyPresses (command->id).contains (key))
            others.add (command);

    return others;
}

juce::StringArray describeKeyShare (const CommandBridge& commands, const KeyDispatcher& keys, const ComputerKeyboard& keyboard,
                                    const juce::String& commandID, const juce::KeyPress& pressed)
{
    juce::StringArray lines;
    const auto& registry = commands.getRegistry();
    const auto* command = registry.find (commandID);

    if (command == nullptr || ! pressed.isValid())
        return lines;

    // The key as the command would keep it, and the commands that would share it then: those that have it as a shortcut
    // keeps it, as KeyDispatcher matches a key first.
    const auto key = getShortcutKey (pressed, keys.getLayout());
    const auto others = findOthersWithKey (commands, commandID, key);

    // A key no other command has as such can run one another way now (as the digit of its place, or by the character it
    // types): given to this command, it runs this one first, and those lose it.
    if (others.isEmpty())
    {
        juce::StringArray losing;
        auto asDigit = false; // how the last of them runs: as the digit of its place, or by the character the key types
        juce::String digitKey;

        for (const auto& match : keys.findMatches (pressed))
        {
            if (match.command == command)
                continue;

            losing.add (match.command->name);
            asDigit = match.way == KeyDispatcher::Way::asDigit;
            digitKey = asDigit ? formatKey (match.shortcut.getTextDescription()) : juce::String();
        }

        if (! losing.isEmpty())
        {
            const auto losers = losing.joinIntoString (", ");

            if (asDigit)
                lines.add (words::keyShares::shares::losesAsDigit (losing.size(), losers, digitKey, command->name));
            else
                lines.add (words::keyShares::shares::losesByCharacter (
                    losing.size(), losers, juce::String::charToString (pressed.getTextCharacter()), command->name));
        }
    }

    if (! others.isEmpty())
    {
        juce::StringArray names;

        for (const auto* other : others)
            names.add (other->name);

        lines.add (words::keyShares::shares::others (others.size(), names.joinIntoString (", ")));

        // Which runs, as KeyDispatcher::findCommandForKey() picks one: the enabled command of the highest priority, and of
        // those with the same, the one registered first.
        for (const auto* other : others)
        {
            if (other->keyPriority != command->keyPriority)
            {
                const auto* first = other->keyPriority > command->keyPriority ? other : command;
                const auto* second = first == other ? command : other;
                lines.add (words::keyShares::shares::bothKeep (first->name, second->name));
            }
            else
            {
                const auto otherFirst = registry.indexOf (other->id) < registry.indexOf (commandID);
                const auto* first = otherFirst ? other : command;
                const auto* second = otherFirst ? command : other;
                lines.add (words::keyShares::shares::neitherFirst (first->name, second->name));
            }
        }
    }

    // While the computer keyboard plays notes, it takes its letters; Shift and a letter run the letter's command then,
    // unless Shift and the letter have a command of their own (KeyDispatcher::invokeWithoutShift()).
    const auto modifiers = key.getModifiers();
    const auto keyText = formatKey (key.getTextDescription());
    const auto onlyShift = modifiers.isShiftDown() && ! modifiers.isCtrlDown() && ! modifiers.isCommandDown() && ! modifiers.isAltDown();
    const juce::KeyPress plain (key.getKeyCode());
    const juce::KeyPress shifted (key.getKeyCode(), juce::ModifierKeys::shiftModifier, 0);

    if (keyboard.usesKey (key))
    {
        const auto shiftedText = formatKey (shifted.getTextDescription());

        if (const auto* own = keys.findShortcutOf (shifted); own != nullptr && own != command)
            lines.add (words::keyShares::shares::playsNoteShiftedRuns (keyText, shiftedText, own->name, command->name));
        else
            lines.add (words::keyShares::shares::playsNoteShiftedRunsLetter (keyText, shiftedText));
    }
    else if (onlyShift && keyboard.usesKey (plain))
    {
        if (const auto* letters = keys.findShortcutOf (plain); letters != nullptr && letters != command)
            lines.add (words::keyShares::shares::runsNotLetter (keyText, command->name, letters->name));
    }

    return lines;
}
} // namespace phazite::ui
