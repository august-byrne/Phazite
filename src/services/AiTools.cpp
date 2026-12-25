// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AiTools.h"

#include <cmath>
#include <cstdint>

namespace phazite
{
namespace
{
    bool isSmall (juce::juce_wchar c)
    {
        return c >= 'a' && c <= 'z';
    }

    bool isCapital (juce::juce_wchar c)
    {
        return c >= 'A' && c <= 'Z';
    }

    bool isDigit (juce::juce_wchar c)
    {
        return c >= '0' && c <= '9';
    }

    // A bound as JSON Schema writes it: a whole number where the parameter is one and the bound is whole, else a number.
    CommandValue makeBound (double bound, bool whole)
    {
        constexpr auto largest = 9.0e18; // within std::int64_t

        if (whole && std::abs (bound) < largest && juce::exactlyEqual (bound, std::floor (bound)))
            return CommandValue ((std::int64_t) bound);

        return CommandValue (bound);
    }

    CommandValue makeSchema (const CommandParameter&);

    // not user text in the block below: JSON Schema's keywords and types

    CommandValue makeObjectSchema (const std::vector<CommandParameter>& parts)
    {
        auto properties = CommandValue::makeRecord();
        auto required = CommandValue::makeList();

        for (const auto& part : parts)
        {
            properties.set (part.name, makeSchema (part));

            if (part.required)
                required.add (part.name);
        }

        auto schema = CommandValue::makeRecord();
        schema.set ("type", "object");
        schema.set ("properties", std::move (properties));

        if (required.size() > 0)
            schema.set ("required", std::move (required));

        schema.set ("additionalProperties", false);
        return schema;
    }

    CommandValue makeSchema (const CommandParameter& parameter)
    {
        using Kind = CommandValue::Kind;
        auto schema = CommandValue::makeRecord();

        const auto setBounds = [&schema, &parameter] (bool whole)
        {
            if (parameter.minimum.has_value())
                schema.set ("minimum", makeBound (*parameter.minimum, whole));

            if (parameter.maximum.has_value())
                schema.set ("maximum", makeBound (*parameter.maximum, whole));
        };

        switch (parameter.kind)
        {
            case Kind::boolean:
                schema.set ("type", "boolean");
                break;

            case Kind::integer:
                schema.set ("type", "integer");
                setBounds (true);
                break;

            case Kind::number:
                schema.set ("type", "number");
                setBounds (false);
                break;

            case Kind::text:
            {
                schema.set ("type", "string");

                if (! parameter.choices.isEmpty())
                {
                    auto choices = CommandValue::makeList();

                    for (const auto& choice : parameter.choices)
                        choices.add (choice);

                    schema.set ("enum", std::move (choices));
                }

                break;
            }

            case Kind::list:
                schema.set ("type", "array");

                if (! parameter.parts.empty())
                    schema.set ("items", makeSchema (parameter.parts.front()));

                break;

            case Kind::record:
                schema = makeObjectSchema (parameter.parts);
                break;

            case Kind::none:
                jassertfalse; // a parameter is of a kind
                break;
        }

        if (parameter.description.isNotEmpty())
            schema.set ("description", parameter.description);

        return schema;
    }
} // namespace

juce::String makeAiToolName (const juce::String& commandID)
{
    juce::String name;
    auto afterBreak = true; // at the start, or after a '_'

    for (int i = 0; i < commandID.length(); ++i)
    {
        const auto c = commandID[i];

        if (isCapital (c))
        {
            const auto before = i > 0 ? commandID[i - 1] : 0;
            const auto after = commandID[i + 1];
            const auto startsWord = isSmall (before) || isDigit (before) || (isCapital (before) && isSmall (after));

            if (startsWord && ! afterBreak)
                name << '_';

            name << (juce::juce_wchar) (c - 'A' + 'a');
            afterBreak = false;
        }
        else if (isSmall (c) || isDigit (c))
        {
            name << c;
            afterBreak = false;
        }
        else if (! afterBreak)
        {
            name << '_';
            afterBreak = true;
        }
    }

    return name.trimCharactersAtEnd ("_");
}

CommandValue makeInputSchema (const std::vector<CommandParameter>& parameters)
{
    return makeObjectSchema (parameters);
}

CommandValue AiTool::toJson() const
{
    // not user text in the block below: the Model Context Protocol's names
    auto annotations = CommandValue::makeRecord();
    annotations.set ("readOnlyHint", readsOnly);
    annotations.set ("openWorldHint", false);

    auto tool = CommandValue::makeRecord();
    tool.set ("name", name);
    tool.set ("title", title);
    tool.set ("description", description);
    tool.set ("inputSchema", inputSchema);
    tool.set ("annotations", std::move (annotations));
    return tool;
}

std::vector<AiTool> makeAiTools (const CommandRegistry& registry, AiToolSet set, juce::StringArray* problems)
{
    std::vector<AiTool> tools;
    juce::StringArray names;

    for (int i = 0; i < registry.getNumCommands(); ++i)
    {
        const auto* command = registry.getCommand (i);

        if (command == nullptr || command->assistant == AssistantTools::none
            || (set == AiToolSet::small && command->assistant != AssistantTools::small))
            continue;

        const auto name = makeAiToolName (command->id);

        if (name.isEmpty() || name.length() > maxAiToolName || names.contains (name))
        {
            if (problems != nullptr)
                problems->add (command->id);
            else
                jassertfalse; // two commands' ids that make one tool's name, or one too long: change the later id

            continue;
        }

        names.add (name);
        tools.push_back ({ .name = name,
                           .commandID = command->id,
                           .title = command->name,
                           .description = command->description,
                           .inputSchema = makeInputSchema (command->parameters),
                           .readsOnly = command->readsOnly });
    }

    return tools;
}

const AiTool* findAiTool (const std::vector<AiTool>& tools, const juce::String& name)
{
    for (const auto& tool : tools)
        if (tool.name == name)
            return &tool;

    return nullptr;
}
} // namespace phazite
