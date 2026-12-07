// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ThemeFile.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace phazite::ui
{
namespace
{
    const juce::StringArray groupNames { "palette", "family", "change" };

    // Where each line of a text starts (the index of its first character), read once, so that a token's line is found by a
    // binary search rather than by counting from the start for each.
    class Lines
    {
    public:
        explicit Lines (const juce::String& text)
        {
            auto index = 0;

            for (auto character = text.getCharPointer(); ! character.isEmpty(); ++index)
                if (character.getAndAdvance() == '\n')
                    starts.push_back (index + 1);
        }

        // The line (1 for the first) the character at index is on.
        int lineOf (int index) const { return (int) (std::upper_bound (starts.begin(), starts.end(), index) - starts.begin()) + 1; }

    private:
        std::vector<int> starts; // of every line but the first
    };

    // What juce::JSON reads that JSON doesn't have: a string in single quotes, a comma before a closing brace or bracket, a
    // comment. Another reader of the format may refuse them. Read after juce::JSON took the text, so only these are left to find.
    std::optional<ThemeFileMistake> findWhatOnlyJuceReads (const juce::String& text)
    {
        auto line = 1;
        auto inString = false;
        auto escaped = false;
        juce::juce_wchar lastMark = 0; // the last character outside a string that isn't white space

        for (auto pointer = text.getCharPointer(); ! pointer.isEmpty();)
        {
            const auto character = pointer.getAndAdvance();

            if (character == '\n')
                ++line;

            if (inString)
            {
                if (escaped)
                    escaped = false;
                else if (character == '\\')
                    escaped = true;
                else if (character == '"')
                    inString = false;

                continue;
            }

            if (character == '\'')
                return ThemeFileMistake { line, "it isn't JSON: a string is in double quotes (\"), not single ones." };

            if (character == '/')
                return ThemeFileMistake { line, "it isn't JSON: JSON has no comments; say it in a $description." };

            if ((character == '}' || character == ']') && lastMark == ',')
                return ThemeFileMistake { line, "it isn't JSON: no comma after the last member of an object or a list." };

            if (character == '"')
                inString = true;

            if (! juce::CharacterFunctions::isWhitespace (character))
                lastMark = character;
        }

        return std::nullopt;
    }

    bool isNumber (const juce::var& value)
    {
        return value.isDouble() || value.isInt() || value.isInt64();
    }

    bool isFraction (const juce::var& value)
    {
        if (! isNumber (value))
            return false;

        const auto number = (double) value;
        return number >= 0.0 && number <= 1.0;
    }

    // A component from 0 to 1 as a byte, rounded as the build rounds it (half up).
    juce::uint8 toByte (const juce::var& value)
    {
        return (juce::uint8) juce::jlimit (0, 255, (int) std::floor ((double) value * 255.0 + 0.5 + 1.0e-7));
    }

    struct Token
    {
        juce::var value;
        int line = 0;
    };

    class Reader
    {
    public:
        explicit Reader (const juce::String& fileText)
            : text (fileText),
              lines (fileText)
        {
        }

        ThemeFileReading read()
        {
            if ((juce::int64) text.getNumBytesAsUTF8() > maxThemeFileBytes)
                return failed (0, "it is longer than a theme's file is (1 MiB): is it the right file?");

            juce::var file;
            const auto parsed = juce::JSON::parse (text, file);

            if (parsed.failed())
                return failed (0, "it isn't JSON: " + parsed.getErrorMessage());

            if (const auto notStrict = findWhatOnlyJuceReads (text))
                return failed (notStrict->line, notStrict->message);

            const auto* top = file.getDynamicObject();

            if (top == nullptr)
                return failed (0, "a token file is a JSON object of groups and tokens.");

            const auto fileType = top->getProperty ("$type").toString();

            for (const auto& member : top->getProperties())
            {
                const auto name = member.name.toString();

                if (name.startsWith ("$"))
                    continue;

                if (! groupNames.contains (name))
                    return failed (findLine (name, {}),
                                   name + ": a theme's file holds the groups palette, family and change, and nothing else.");

                if (! readGroup (name, member.value, fileType))
                    return { std::nullopt, mistake };
            }

            for (const auto& group : groupNames)
                for (const auto& name : getNames (group))
                    if (tokens.find (group + "." + name) == tokens.end())
                        return failed (findLine (group, {}), group + "." + name + ": it is missing: every theme has every colour.");

            ThemeColours colours;

            for (const auto& token : paletteTokens)
            {
                const auto colour = resolve ("palette." + juce::String (token.name));

                if (! colour.has_value())
                    return { std::nullopt, mistake };

                colours.palette.*(token.role) = *colour;
            }

            for (const auto& token : familyTokens)
            {
                const auto colour = resolve ("family." + juce::String (token.name));

                if (! colour.has_value())
                    return { std::nullopt, mistake };

                colours.families.emplace_back (token.family, *colour);
            }

            for (const auto& token : changeTokens)
            {
                const auto colour = resolve ("change." + juce::String (token.name));

                if (! colour.has_value())
                    return { std::nullopt, mistake };

                colours.changes.emplace_back (token.kind, *colour);
            }

            return { std::move (colours), std::nullopt };
        }

    private:
        const juce::String& text;
        const Lines lines;
        std::map<juce::String, Token> tokens; // by "group.name"
        std::optional<ThemeFileMistake> mistake;

        // The line (1 for the first) of the name's key after its group's key in the text, or 0 where neither is found.
        int findLine (const juce::String& group, const juce::String& name) const
        {
            auto at = text.indexOf ("\"" + group + "\"");

            if (at < 0)
                return 0;

            if (name.isNotEmpty())
            {
                const auto nameAt = text.indexOf (at, "\"" + name + "\"");

                if (nameAt >= 0)
                    at = nameAt;
            }

            return lines.lineOf (at);
        }

        ThemeFileReading failed (int line, const juce::String& message)
        {
            fail (line, message);
            return { std::nullopt, mistake };
        }

        void fail (int line, const juce::String& message)
        {
            if (! mistake.has_value())
                mistake = ThemeFileMistake { line, message };
        }

        static juce::StringArray getNames (const juce::String& group)
        {
            juce::StringArray names;

            if (group == "palette")
                for (const auto& token : paletteTokens)
                    names.add (token.name);
            else if (group == "family")
                for (const auto& token : familyTokens)
                    names.add (token.name);
            else
                for (const auto& token : changeTokens)
                    names.add (token.name);

            return names;
        }

        bool readGroup (const juce::String& group, const juce::var& value, const juce::String& fileType)
        {
            const auto* object = value.getDynamicObject();

            if (object == nullptr)
            {
                fail (findLine (group, {}), group + ": a group is an object of tokens.");
                return false;
            }

            const auto groupType = object->hasProperty ("$type") ? object->getProperty ("$type").toString() : fileType;
            const auto names = getNames (group);

            for (const auto& member : object->getProperties())
            {
                const auto name = member.name.toString();

                if (name.startsWith ("$"))
                    continue;

                const auto path = group + "." + name;
                const auto line = findLine (group, name);

                if (! names.contains (name))
                {
                    fail (line, path + ": Phazite has no such colour; its names are in the theme files it was built with.");
                    return false;
                }

                const auto* token = member.value.getDynamicObject();

                if (token == nullptr || ! token->hasProperty ("$value"))
                {
                    fail (line, path + ": a token is an object with its $value: { \"$value\": ... }.");
                    return false;
                }

                for (const auto& inner : token->getProperties())
                {
                    if (! inner.name.toString().startsWith ("$"))
                    {
                        fail (line, path + ": a token holds nothing but its own $ properties, and " + inner.name.toString()
                                        + " is in it: put it beside the token, in its group.");
                        return false;
                    }
                }

                const auto type = token->hasProperty ("$type") ? token->getProperty ("$type").toString() : groupType;

                if (type.isEmpty())
                {
                    fail (line, path + ": it has no $type, and no group around it gives one.");
                    return false;
                }

                if (type != "color")
                {
                    fail (line, path + ": its $type is " + type + ": a theme's tokens are colours (color).");
                    return false;
                }

                tokens[path] = Token { token->getProperty ("$value"), line };
            }

            return true;
        }

        // The colour the token named path comes to, through its aliases.
        std::optional<juce::Colour> resolve (const juce::String& path)
        {
            std::set<juce::String> seen;
            auto current = path;

            for (;;)
            {
                const auto& token = tokens.at (current);
                const auto& value = token.value;

                if (! value.isString())
                    return readColour (current, token);

                const auto aliased = value.toString();

                if (! aliased.startsWith ("{") || ! aliased.endsWith ("}"))
                {
                    fail (token.line, current + ": a colour's $value is an object, or an alias of another colour: \"{palette.text}\".");
                    return std::nullopt;
                }

                seen.insert (current);
                const auto target = aliased.substring (1, aliased.length() - 1);

                if (tokens.find (target) == tokens.end())
                {
                    fail (token.line, current + ": its alias, " + aliased + ", names no colour in this file.");
                    return std::nullopt;
                }

                if (seen.count (target) > 0)
                {
                    fail (token.line, current + ": its alias, " + aliased + ", goes round to itself.");
                    return std::nullopt;
                }

                current = target;
            }
        }

        std::optional<juce::Colour> readColour (const juce::String& path, const Token& token)
        {
            const auto& value = token.value;
            const auto shape =
                path
                + ": a colour's $value is an object: { \"colorSpace\": \"srgb\", \"components\": [r, g, b], \"alpha\": a, \"hex\": \"#rrggbb\" }.";

            if (value.getDynamicObject() == nullptr)
            {
                fail (token.line, shape);
                return std::nullopt;
            }

            if (value["colorSpace"].toString() != "srgb")
            {
                fail (token.line, path + ": its colorSpace is srgb: Phazite draws in sRGB.");
                return std::nullopt;
            }

            const auto* components = value["components"].getArray();

            if (components == nullptr || components->size() != 3)
            {
                fail (token.line, shape);
                return std::nullopt;
            }

            for (const auto& component : *components)
            {
                if (! isFraction (component))
                {
                    fail (token.line, path + ": a colour's components are numbers from 0 to 1.");
                    return std::nullopt;
                }
            }

            juce::uint8 alpha = 255;

            if (value.hasProperty ("alpha"))
            {
                if (! isFraction (value["alpha"]))
                {
                    fail (token.line, path + ": a colour's alpha is a number from 0 (clear) to 1 (opaque).");
                    return std::nullopt;
                }

                alpha = toByte (value["alpha"]);
            }

            const auto colour = juce::Colour (toByte (components->getReference (0)), toByte (components->getReference (1)),
                                              toByte (components->getReference (2)), alpha);

            if (value.hasProperty ("hex"))
            {
                const auto hex = value["hex"].toString().toLowerCase();
                const auto given = "#" + colour.toDisplayString (false).toLowerCase();

                if (hex != given)
                {
                    fail (token.line, path + ": its hex, " + hex + ", isn't the colour its components give, " + given
                                          + ": change both, or leave hex out.");
                    return std::nullopt;
                }
            }

            return colour;
        }
    };
} // namespace

ThemeFileReading readThemeFile (const juce::String& text)
{
    return Reader (text).read();
}

juce::String getThemeFileName (ThemeName theme)
{
    switch (theme)
    {
        case ThemeName::light:
            return "light.tokens.json";
        case ThemeName::highContrast:
            return "high-contrast.tokens.json";
        case ThemeName::dark:
        default:
            return "dark.tokens.json";
    }
}
} // namespace phazite::ui
