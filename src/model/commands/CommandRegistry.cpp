// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CommandRegistry.h"
#include "internal/Undo.h"
#include "model/base/MainThread.h"
#include "model/base/internal/SongHistory.h"

#include <PhaziteText/model-commands.h>
#include <algorithm>
#include <charconv>
#include <optional>
#include <system_error>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::commands;

CommandRegistry::~CommandRegistry()
{
    jassert (listeners.isEmpty()); // a ui::CommandBridge must go before the registry it shows
}

bool CommandRegistry::add (Command command)
{
    if (command.id.isEmpty() || command.name.isEmpty() || (command.perform == nullptr && command.performWith == nullptr)
        || indexByID.contains (command.id))
    {
        jassertfalse; // every command needs a unique id, a name and an action
        return false;
    }

    if (command.readsOnly && command.undoTarget != nullptr)
    {
        jassertfalse; // a command that only reads changes no project, so it has no undo step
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
    macro.description = words::commands::macro::description (text::joinList (commandIDs));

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

bool CommandRegistry::invoke (const juce::String& id, std::function<void()> didntRun)
{
    jassert (isMainThread());

    // One without perform runs only with arguments (invoke() below).
    if (const auto* command = find (id); command == nullptr || command->perform == nullptr || refuseNow (id).has_value())
        return false;

    if (readsPluginStatesNow (*find (id)) && pluginStatesGate != nullptr)
    {
        waitForPluginStates (
            [this, id, didntRun]
            {
                if (! run (id, nullptr).ok && didntRun != nullptr)
                    didntRun();
            },
            didntRun);
        return true;
    }

    return run (id, nullptr).ok;
}

void CommandRegistry::invoke (const juce::String& id, const CommandValue& arguments, std::function<void (CommandResult)> done,
                              std::function<void()> aboutToRun)
{
    jassert (isMainThread());
    jassert (done != nullptr);

    if (auto refused = refuseNow (id))
    {
        done (std::move (*refused));
        return;
    }

    const auto& command = *find (id);

    if (auto checked = checkArguments (command, arguments); ! checked.ok)
    {
        done (std::move (checked));
        return;
    }

    if (isInEdit (command))
    {
        done (CommandResult::busyNow (words::invoke::inEdit));
        return;
    }

    if (readsPluginStatesNow (command) && pluginStatesGate != nullptr)
    {
        waitForPluginStates ([this, id, arguments, done, aboutToRun] { done (run (id, &arguments, aboutToRun)); },
                             [done, name = getCurrentName (command)] { done (CommandResult::failure (words::invoke::cancelled (name))); });
        return;
    }

    done (run (id, &arguments, aboutToRun));
}

CommandResult CommandRegistry::invokeNow (const juce::String& id, const CommandValue& arguments)
{
    // Refused as invoke() refuses it first; then, where it would wait for the plug-ins' states, a failure instead.
    if (auto refused = refuseNow (id))
        return std::move (*refused);

    if (const auto& command = *find (id); readsPluginStatesNow (command) && pluginStatesGate != nullptr)
        return CommandResult::failure (words::invoke::wouldWait (getCurrentName (command)));

    std::optional<CommandResult> result;
    invoke (id, arguments, [&result] (CommandResult given) { result = std::move (given); });
    jassert (result.has_value()); // invoke() gives its result at once where it doesn't wait
    return result.value_or (CommandResult::failure (words::invoke::wouldWait (id)));
}

std::optional<CommandResult> CommandRegistry::refuseNow (const juce::String& id) const
{
    const auto* command = find (id);

    if (command == nullptr)
        return CommandResult::failure (words::invoke::unknown (id));

    if (! isEnabled (*command))
        return CommandResult::failure (words::invoke::notNow (getCurrentName (*command)));

    // While a command waits for the plug-ins' states, or the project for work of its own (a branch's song read), none that
    // changes a project runs in between: what it reads is what the song is as it runs.
    if ((waitingForStates || (busyCheck != nullptr && busyCheck())) && (readsPluginStatesNow (*command) || command->undoTarget != nullptr))
        return CommandResult::busyNow (words::invoke::busy (getCurrentName (*command)));

    return std::nullopt;
}

void CommandRegistry::waitForPluginStates (std::function<void()> then, std::function<void()> cancelled)
{
    waitingForStates = true;
    pluginStatesGate (
        [this, then = std::move (then), cancelled = std::move (cancelled), kept = std::weak_ptr<bool> (alive)] (bool shouldRun)
        {
            if (kept.expired())
                return;

            waitingForStates = false;

            if (shouldRun)
                then();
            else if (cancelled != nullptr)
                cancelled();
        });
}

CommandResult CommandRegistry::run (const juce::String& id, const CommandValue* arguments, const std::function<void()>& aboutToRun)
{
    const auto* command = find (id);

    if (command == nullptr)
        return CommandResult::failure (words::invoke::unknown (id));

    if (! isEnabled (*command) || (arguments == nullptr && command->perform == nullptr))
        return CommandResult::failure (words::invoke::notNow (getCurrentName (*command)));

    // Asked again for a run with arguments: an edit may have begun while it waited for the plug-ins' states.
    if (arguments != nullptr && isInEdit (*command))
        return CommandResult::busyNow (words::invoke::inEdit);

    const auto perform = [command, arguments]
    {
        if (arguments != nullptr && command->performWith != nullptr)
            return command->performWith (*arguments);

        command->perform();
        return CommandResult::success();
    };

    if (aboutToRun != nullptr)
        aboutToRun();

    CommandResult result;

    if (auto* history = command->undoTarget != nullptr ? command->undoTarget() : nullptr)
    {
        const UndoStep step (*history, getCurrentName (*command)); // e.g. "Delete 2 Tracks"
        result = perform();
    }
    else
    {
        result = perform();
    }

    // A run its performWith refused (an ID that names nothing) didn't run as far as anyone following commands is concerned.
    if (result.ok)
        listeners.call ([command] (Listener& l) { l.commandInvoked (*command); });

    return result;
}

void CommandRegistry::runWithoutUndoStep (const Command& command)
{
    if (isEnabled (command) && command.perform != nullptr)
        command.perform();
}

bool CommandRegistry::isInEdit (const Command& command)
{
    return ! command.readsOnly && ! command.leavesSong && isAnyEditInProgress();
}

bool CommandRegistry::isForPeople (const Command& command)
{
    return command.perform != nullptr && ! command.readsOnly;
}

//==============================================================================
namespace
{
    juce::String describeKind (CommandValue::Kind kind)
    {
        switch (kind)
        {
            case CommandValue::Kind::boolean:
                return words::kinds::boolean;
            case CommandValue::Kind::integer:
                return words::kinds::integer;
            case CommandValue::Kind::number:
                return words::kinds::number;
            case CommandValue::Kind::text:
                return words::kinds::text;
            case CommandValue::Kind::list:
                return words::kinds::list;
            case CommandValue::Kind::record:
            case CommandValue::Kind::none:
                break;
        }

        return words::kinds::record;
    }

    // A least or a greatest as JSON writes it: 20, 0.5, -100.
    juce::String describeLimit (double limit)
    {
        char buffer[32];
        const auto [end, problem] = std::to_chars (buffer, buffer + sizeof (buffer), limit);
        jassert (problem == std::errc());
        return juce::String (buffer, (size_t) (end - buffer));
    }

    juce::String joinPath (const juce::String& path, const juce::String& name)
    {
        return path.isEmpty() ? name : path + "." + name;
    }

    CommandResult checkRecord (const std::vector<CommandParameter>&, const CommandValue& record, const juce::String& path);

    CommandResult checkValue (const CommandParameter& parameter, const CommandValue& value, const juce::String& path)
    {
        const auto wrongKind = [&] { return CommandResult::failure (words::arguments::wrongKind (path, describeKind (parameter.kind))); };

        const auto checkRange = [&] (double number)
        {
            if (parameter.minimum.has_value() && number < *parameter.minimum)
                return CommandResult::failure (words::arguments::belowLeast (path, describeLimit (*parameter.minimum)));

            if (parameter.maximum.has_value() && number > *parameter.maximum)
                return CommandResult::failure (words::arguments::aboveGreatest (path, describeLimit (*parameter.maximum)));

            return CommandResult::success();
        };

        switch (parameter.kind)
        {
            case CommandValue::Kind::boolean:
                return value.asBoolean().has_value() ? CommandResult::success() : wrongKind();

            case CommandValue::Kind::integer:
            {
                const auto whole = value.asInteger();
                return whole.has_value() ? checkRange ((double) *whole) : wrongKind();
            }

            case CommandValue::Kind::number:
            {
                const auto number = value.asNumber();
                return number.has_value() ? checkRange (*number) : wrongKind();
            }

            case CommandValue::Kind::text:
            {
                const auto given = value.asText();

                if (! given.has_value())
                    return wrongKind();

                if (! parameter.choices.isEmpty() && ! parameter.choices.contains (*given))
                    return CommandResult::failure (words::arguments::notAChoice (path, text::joinList (parameter.choices)));

                return CommandResult::success();
            }

            case CommandValue::Kind::list:
            {
                if (! value.isList())
                    return wrongKind();

                if (! parameter.parts.empty())
                    for (int i = 0; i < value.size(); ++i)
                        if (auto item = checkValue (parameter.parts.front(), value[i], path + "[" + juce::String (i) + "]"); ! item.ok)
                            return item;

                return CommandResult::success();
            }

            case CommandValue::Kind::record:
                return value.isRecord() ? checkRecord (parameter.parts, value, path) : wrongKind();

            case CommandValue::Kind::none:
                break;
        }

        jassertfalse; // a parameter has a kind
        return wrongKind();
    }

    // A record's members by their parameters: each named by one (a member that is none is one left out), each of its kind,
    // every required one there.
    CommandResult checkRecord (const std::vector<CommandParameter>& parameters, const CommandValue& record, const juce::String& path)
    {
        for (int i = 0; i < record.size(); ++i)
        {
            const auto name = record.getName (i);
            const auto found = std::find_if (parameters.begin(), parameters.end(), [&name] (const auto& p) { return p.name == name; });

            if (found == parameters.end())
            {
                if (parameters.empty())
                    return CommandResult::failure (words::arguments::takesNone (joinPath (path, name)));

                juce::StringArray known;

                for (const auto& parameter : parameters)
                    known.add (joinPath (path, parameter.name));

                return CommandResult::failure (words::arguments::unknown (joinPath (path, name), text::joinList (known)));
            }

            if (! record[i].isNone())
                if (auto checked = checkValue (*found, record[i], joinPath (path, name)); ! checked.ok)
                    return checked;
        }

        for (const auto& parameter : parameters)
            if (const auto* given = record.find (parameter.name); parameter.required && (given == nullptr || given->isNone()))
                return CommandResult::failure (words::arguments::missing (joinPath (path, parameter.name)));

        return CommandResult::success();
    }
} // namespace

CommandResult CommandRegistry::checkArguments (const Command& command, const CommandValue& arguments)
{
    if (arguments.isNone())
        return checkRecord (command.parameters, CommandValue::makeRecord(), {});

    if (! arguments.isRecord())
        return CommandResult::failure (words::arguments::notRecord);

    return checkRecord (command.parameters, arguments, {});
}

juce::Array<const Command*> CommandRegistry::search (const juce::String& query, int maxResults) const
{
    std::vector<std::pair<int, const Command*>> matches;

    for (const auto& command : commands)
    {
        if (! isForPeople (*command))
            continue;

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
