// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CommandRegistry.h"
#include "internal/Undo.h"
#include "model/base/internal/SongHistory.h"

#include <PhaziteText/model-commands.h>
#include <algorithm>

namespace phazite
{
namespace words = ::phazite::text::model::commands;

CommandRegistry::~CommandRegistry()
{
    jassert (listeners.isEmpty()); // a ui::CommandBridge must go before the registry it shows
}

bool CommandRegistry::add (Command command)
{
    if (command.id.isEmpty() || command.name.isEmpty() || command.perform == nullptr || indexByID.contains (command.id))
    {
        jassertfalse; // every command needs a unique id, a name and an action
        return false;
    }

    indexByID[command.id] = commands.size();
    commands.push_back (std::make_unique<Command> (std::move (command)));

    const auto& added = *commands.back();
    listeners.call ([&added] (Listener& listener) { listener.commandAdded (added); });
    return true;
}

bool CommandRegistry::addMacro (const juce::String& id, const juce::String& name, const juce::StringArray& commandIDs, juce::String* whyNot)
{
    // One undo step for all it runs: not a command whose step comes later, once its work in the background is done.
    for (const auto& commandID : commandIDs)
    {
        if (const auto* command = find (commandID); command != nullptr && command->changesLater)
        {
            if (whyNot != nullptr)
                *whyNot = words::commands::macro::changesLater (command->name);

            return false;
        }
    }

    Command macro;
    macro.id = id;
    macro.name = name;
    macro.category = words::categories::macros;
    macro.description = words::commands::macro::description (commandIDs.joinIntoString (", "));

    macro.perform = [this, commandIDs]
    {
        for (const auto& commandID : commandIDs)
            if (auto* command = find (commandID); command != nullptr && ! command->changesLater) // added since: see above
                runWithoutUndoStep (*command);
    };

    // The macro is one undo step, in the project its first project-changing command uses.
    macro.undoTarget = [this, commandIDs]() -> SongHistory*
    {
        for (const auto& commandID : commandIDs)
            if (auto* command = find (commandID); command != nullptr && command->undoTarget != nullptr)
                return command->undoTarget();

        return nullptr;
    };

    // The plug-ins' states got first, once, before it starts, if a step of it reads them.
    macro.readsPluginStates = [this, commandIDs]
    {
        for (const auto& commandID : commandIDs)
            if (auto* command = find (commandID); command != nullptr && readsPluginStatesNow (*command))
                return true;

        return false;
    };

    return add (std::move (macro));
}

bool CommandRegistry::readsPluginStatesNow (const Command& command)
{
    return command.needsPluginStates || (command.readsPluginStates != nullptr && command.readsPluginStates());
}

const Command* CommandRegistry::find (const juce::String& id) const
{
    const auto found = indexByID.find (id);
    return found != indexByID.end() ? commands[found->second].get() : nullptr;
}

juce::Array<const Command*> CommandRegistry::getAll() const
{
    juce::Array<const Command*> all;

    for (const auto& command : commands)
        all.add (command.get());

    return all;
}

const Command* CommandRegistry::getCommand (int index) const
{
    return juce::isPositiveAndBelow (index, getNumCommands()) ? commands[(size_t) index].get() : nullptr;
}

int CommandRegistry::indexOf (const juce::String& id) const
{
    const auto found = indexByID.find (id);
    return found != indexByID.end() ? (int) found->second : -1;
}

bool CommandRegistry::isEnabled (const Command& command)
{
    return command.isEnabled == nullptr || command.isEnabled();
}

bool CommandRegistry::invoke (const juce::String& id)
{
    const auto* command = find (id);

    if (command == nullptr || ! isEnabled (*command))
        return false;

    // While a command waits for the plug-ins' states, or the project for work of its own (a branch's song read), none that
    // changes a project runs in between: what it reads is what the song is as it runs.
    const auto reads = readsPluginStatesNow (*command);

    if ((waitingForStates || (busyCheck != nullptr && busyCheck())) && (reads || command->undoTarget != nullptr))
        return false;

    if (reads && pluginStatesGate != nullptr)
    {
        waitingForStates = true;
        pluginStatesGate (
            [this, id, kept = std::weak_ptr<bool> (alive)] (bool shouldRun)
            {
                if (kept.expired())
                    return;

                waitingForStates = false;

                if (shouldRun)
                    run (id);
            });

        return true;
    }

    return run (id);
}

bool CommandRegistry::run (const juce::String& id)
{
    const auto* command = find (id);

    if (command == nullptr || ! isEnabled (*command))
        return false;

    if (auto* history = command->undoTarget != nullptr ? command->undoTarget() : nullptr)
    {
        const UndoStep step (*history, getCurrentName (*command)); // e.g. "Delete 2 Tracks"
        command->perform();
    }
    else
    {
        command->perform();
    }

    listeners.call ([command] (Listener& l) { l.commandInvoked (*command); });
    return true;
}

void CommandRegistry::runWithoutUndoStep (const Command& command)
{
    if (isEnabled (command))
        command.perform();
}

juce::Array<const Command*> CommandRegistry::search (const juce::String& query, int maxResults) const
{
    std::vector<std::pair<int, const Command*>> matches;

    for (const auto& command : commands)
    {
        auto score = getMatchScore (query, command->name) * 2; // the name counts most
        score = std::max (score, getMatchScore (query, command->category + " " + command->name));

        for (const auto& synonym : command->synonyms)
            score = std::max (score, getMatchScore (query, synonym));

        if (score > 0)
            matches.emplace_back (score, command.get());
    }

    std::stable_sort (matches.begin(), matches.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });

    juce::Array<const Command*> results;

    for (const auto& match : matches)
        if (results.size() < maxResults)
            results.add (match.second);

    return results;
}

void CommandRegistry::addListener (Listener* listener)
{
    listeners.add (listener);
}

void CommandRegistry::removeListener (Listener* listener)
{
    listeners.remove (listener);
}

//==============================================================================
juce::String getCurrentName (const Command& command)
{
    if (command.currentName != nullptr)
        if (const auto name = command.currentName(); name.isNotEmpty())
            return name;

    return command.name;
}

juce::StringArray splitSynonyms (std::string_view synonyms)
{
    juce::StringArray split;
    split.addTokens (juce::String::fromUTF8 (synonyms.data(), (int) synonyms.size()), ",", {});
    split.trim();
    split.removeEmptyStrings();
    return split;
}

//==============================================================================
int getMatchScore (const juce::String& query, const juce::String& text)
{
    const auto q = query.trim().toLowerCase();
    const auto t = text.toLowerCase();

    if (q.isEmpty())
        return 1;

    int score = 0, run = 0, ti = 0;

    for (int qi = 0; qi < q.length(); ++qi)
    {
        const auto qc = q[qi];

        if (qc == ' ') // a space in the query only separates words
        {
            run = 0;
            continue;
        }

        bool found = false;

        while (ti < t.length())
        {
            const auto tc = t[ti];
            const bool startsWord = ti == 0 || ! juce::CharacterFunctions::isLetterOrDigit (t[ti - 1]);
            ++ti;

            if (tc == qc)
            {
                score += 1 + (startsWord ? 6 : 0) + 3 * run;
                ++run;
                found = true;
                break;
            }

            run = 0;
        }

        if (! found)
            return 0;
    }

    if (t.startsWith (q))
        score += 10;

    return score;
}
} // namespace phazite
