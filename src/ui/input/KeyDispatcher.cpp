// SPDX-License-Identifier: AGPL-3.0-or-later
#include "KeyDispatcher.h"
#include "HeldKeys.h"
#include "ui/components/WheelBurst.h"

#include <algorithm>

namespace phazite::ui
{
KeyDispatcher::KeyDispatcher (CommandBridge& bridge, const KeyboardLayout& keyboardLayout, const InputGate* givenGate)
    : commands (bridge),
      layout (keyboardLayout),
      gate (givenGate)
{
    keepHeldKeysDown(); // or a key held on a busy computer would run its command again and again
}

std::vector<KeyDispatcher::Match> KeyDispatcher::findMatches (const juce::KeyPress& pressed) const
{
    // JUCE gives a key's code as the layout types it, without Shift on Windows and with it on Linux, and AltGr as Alt (JUCE
    // workarounds W47 and W48, docs/juce-workarounds.md). Each command's keys are looked at first: whether it is enabled
    // is asked only of the commands found (findCommand()).
    if (isTypedWithAltGr (pressed, layout))
        return {};

    const auto& registry = commands.getRegistry();
    const auto key = getShortcutKey (pressed, layout);
    const auto digit = getDigitRowKey (pressed, layout);
    const auto modifiers = pressed.getModifiers();
    const auto typed = pressed.getTextCharacter();
    const auto canMatchTyped = typed > ' ' && ! modifiers.isCtrlDown() && ! modifiers.isCommandDown() && ! modifiers.isAltDown();
    std::vector<Match> found;

    for (const auto way : { Way::asItIs, Way::asDigit, Way::byCharacter })
    {
        if ((way == Way::asDigit && digit == key) || (way == Way::byCharacter && ! canMatchTyped))
            continue;

        for (int i = 0; i < registry.getNumCommands(); ++i)
        {
            const auto* command = registry.getCommand (i);

            for (const auto& shortcut : commands.getKeyPresses (command->id))
            {
                if (way == Way::asItIs ? shortcut == key : way == Way::asDigit ? shortcut == digit : getTypedCharacter (shortcut) == typed)
                {
                    found.push_back ({ command, shortcut, way });
                    break;
                }
            }
        }

        if (! found.empty())
            break;
    }

    return found;
}

const Command* KeyDispatcher::findCommand (const juce::KeyPress& key, bool enabledOnly) const
{
    // The way that finds shortcuts decides among every command, so that a key whose command can't run now does nothing,
    // rather than run what it means another way.
    const Command* best = nullptr;

    for (const auto& match : findMatches (key))
        if ((best == nullptr || match.command->keyPriority > best->keyPriority)
            && (! enabledOnly || CommandRegistry::isEnabled (*match.command)))
            best = match.command;

    return best;
}

const Command* KeyDispatcher::findCommandForKey (const juce::KeyPress& key) const
{
    return findCommand (key, true);
}

bool KeyDispatcher::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    if (const auto* command = findCommandForKey (key))
        return runForKey (*command, key);

    return false;
}

bool KeyDispatcher::runsOverPlugins (const juce::KeyPress& key) const
{
    const auto* command = findCommandForKey (key);
    return command != nullptr && command->overPlugins;
}

std::vector<juce::KeyPress> KeyDispatcher::getKeysOverPlugins() const
{
    std::vector<juce::KeyPress> keys;
    const auto& registry = commands.getRegistry();

    for (int i = 0; i < registry.getNumCommands(); ++i)
        if (const auto& command = *registry.getCommand (i); command.overPlugins)
            for (const auto& key : commands.getKeyPresses (command.id))
                keys.push_back (key);

    return keys;
}

bool KeyDispatcher::keyPressedOverPlugin (const juce::KeyPress& key)
{
    if (const auto* command = findCommandForKey (key); command != nullptr && command->overPlugins)
        return runForKey (*command, key);

    return false;
}

bool KeyDispatcher::runForKey (const Command& command, const juce::KeyPress& key)
{
    // A command the gate keeps: the key is used up (what the mouse does goes on as it began; the card or the hold keep the
    // window as it is).
    if (gate != nullptr ? ! gate->allows (command) : ! InputGate::allowedByTheMouse (command))
        return true;

    // A burst of the wheel still open is a step of its own, which Undo then takes back whole.
    WheelBurst::endAll();

    // A held key repeats. Only commands that take a step run again; for the others the repeat is used up.
    const auto held = std::find_if (heldKeys.begin(), heldKeys.end(),
                                    [&key, &command] (const auto& entry) { return entry.first == key && entry.second == command.id; });

    if (held != heldKeys.end())
    {
        const juce::ScopedValueSetter<bool> again (repeating, true);
        return command.repeatsWhileHeld ? commands.invoke (command.id) : true;
    }

    heldKeys.emplace_back (key, command.id);
    return commands.invoke (command.id);
}

bool KeyDispatcher::keyStateChanged (bool, juce::Component*)
{
    releaseHeldKeys ([] (const juce::KeyPress& key) { return ! juce::KeyPress::isKeyCurrentlyDown (key.getKeyCode()); });
    return false; // the other key listeners hear about it too
}

void KeyDispatcher::releaseHeldKeys()
{
    releaseHeldKeys ([] (const juce::KeyPress&) { return true; });
}

void KeyDispatcher::releaseHeldKeys (const std::function<bool (const juce::KeyPress&)>& isReleased)
{
    // The commands hear about it after the list is up to date, in case they press keys of their own.
    juce::StringArray released;

    for (auto it = heldKeys.begin(); it != heldKeys.end();)
    {
        if (isReleased (it->first))
        {
            released.add (it->second);
            it = heldKeys.erase (it);
        }
        else
        {
            ++it;
        }
    }

    for (const auto& id : released)
        if (const auto* command = commands.getRegistry().find (id); command != nullptr && command->keyReleased != nullptr)
            command->keyReleased();
}

bool KeyDispatcher::invokeWithoutShift (const juce::KeyPress& key)
{
    const auto modifiers = key.getModifiers();

    if (! modifiers.isShiftDown() || modifiers.isCommandDown() || modifiers.isCtrlDown() || modifiers.isAltDown())
        return false;

    if (findShortcutOf (key) != nullptr)
        return false; // Shift and the key have a command of their own

    if (const auto* command = findCommandForKey (juce::KeyPress (key.getKeyCode())))
        return runForKey (*command, key);

    return false;
}
} // namespace phazite::ui
