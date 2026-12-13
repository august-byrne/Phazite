// SPDX-License-Identifier: AGPL-3.0-or-later
// The theme files read at run time (ui/theme/ThemeFile.h), as the gallery reads them while a designer edits them: each file
// in resources/design reads into the colours Phazite was built with, each mistake is refused with its line, and what is
// read replaces a theme's colours (replaceThemeColours()) until they are put back.
#include "GoldenFiles.h"
#include "TestHelpers.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/ThemeFile.h"

#include <iterator>
#include <map>
#include <optional>

using namespace phazite::test;
using namespace phazite::ui;

namespace
{
juce::File getTokensFolder()
{
    return getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("resources").getChildFile ("design");
}

juce::String writeColour (juce::Colour colour)
{
    const auto component = [] (juce::uint8 byte) { return juce::String (byte / 255.0, 6); };

    return "{ \"colorSpace\": \"srgb\", \"components\": [" + component (colour.getRed()) + ", " + component (colour.getGreen()) + ", "
           + component (colour.getBlue()) + "], \"alpha\": " + component (colour.getAlpha()) + ", \"hex\": \"#"
           + colour.toDisplayString (false).toLowerCase() + "\" }";
}

// A theme's file with the dark theme's colours, a token to a line, but those given in values (by "group.name": the JSON
// of the token's $value, or "" to leave the token out), and extra lines at the end of the palette's group.
juce::String writeThemeText (const std::map<juce::String, juce::String>& values = {}, const juce::String& extraPaletteLines = {})
{
    const auto dark = getPalette (ThemeName::dark);
    juce::StringArray lines { "{", "    \"$description\": \"A test's theme.\"," };

    const auto group = [&] (const juce::String& name, const juce::StringArray& tokenLines, bool last)
    {
        lines.add ("    \"" + name + "\": {");
        lines.add ("        \"$type\": \"color\",");

        for (int i = 0; i < tokenLines.size(); ++i)
            lines.add ("        " + tokenLines[i] + (i + 1 < tokenLines.size() ? "," : ""));

        lines.add (last ? "    }" : "    },");
    };

    const auto token = [&] (juce::StringArray& into, const juce::String& path, const juce::String& name, juce::Colour colour)
    {
        const auto given = values.find (path);

        if (given == values.end())
            into.add ("\"" + name + "\": { \"$value\": " + writeColour (colour) + " }");
        else if (given->second.isNotEmpty())
            into.add ("\"" + name + "\": { \"$value\": " + given->second + " }");
    };

    juce::StringArray palette, families, changes, tracks;

    for (const auto& entry : paletteTokens)
        token (palette, "palette." + juce::String (entry.name), entry.name, dark.*(entry.role));

    if (extraPaletteLines.isNotEmpty())
        palette.add (extraPaletteLines);

    for (const auto& entry : familyTokens)
        token (families, "family." + juce::String (entry.name), entry.name, juce::Colour (entry.values.dark));

    for (const auto& entry : changeTokens)
        token (changes, "change." + juce::String (entry.name), entry.name, juce::Colour (entry.values.dark));

    for (const auto& entry : trackTokens)
        token (tracks, "track." + juce::String (entry.name), entry.name, juce::Colour (entry.values.dark));

    group ("palette", palette, false);
    group ("family", families, false);
    group ("change", changes, false);
    group ("track", tracks, true);
    lines.add ("}");
    return lines.joinIntoString ("\n");
}

// The line (1 for the first) the text holds the key "name" on, after the key "group".
int lineOf (const juce::String& text, const juce::String& group, const juce::String& name)
{
    const auto lines = juce::StringArray::fromLines (text);
    auto inGroup = false;

    for (int i = 0; i < lines.size(); ++i)
    {
        if (lines[i].contains ("\"" + group + "\""))
            inGroup = true;

        if (inGroup && lines[i].contains ("\"" + name + "\""))
            return i + 1;
    }

    return -1;
}

// Puts back the colours Phazite was built with as it goes, whatever a test replaced.
struct BuiltColoursBack
{
    ~BuiltColoursBack()
    {
        for (const auto theme : everyTheme)
            replaceThemeColours (theme, std::nullopt);
    }
};

// The mistake reading the text gives, after checking that there is one and no colours.
ThemeFileMistake readMistake (const juce::String& text)
{
    const auto reading = readThemeFile (text);
    REQUIRE_FALSE (reading.colours.has_value());
    REQUIRE (reading.mistake.has_value());
    return *reading.mistake;
}
} // namespace

TEST_CASE ("Each theme's token file reads into the colours Phazite was built with")
{
    for (const auto theme : everyTheme)
    {
        const auto file = getTokensFolder().getChildFile (getThemeFileName (theme));
        CAPTURE (file.getFullPathName());
        REQUIRE (file.existsAsFile());

        const auto reading = readThemeFile (file.loadFileAsString());
        CAPTURE (reading.mistake.has_value() ? reading.mistake->message : juce::String());
        REQUIRE (reading.colours.has_value());

        const auto built = getPalette (theme);

        for (const auto& token : paletteTokens)
        {
            CAPTURE (token.name);
            CHECK (reading.colours->palette.*(token.role) == built.*(token.role));
        }

        REQUIRE (reading.colours->families.size() == std::size (familyTokens));

        for (const auto& [family, colour] : reading.colours->families)
            CHECK (std::optional<juce::Colour> (colour) == getFamilyColour (family, theme));

        REQUIRE (reading.colours->changes.size() == std::size (changeTokens));

        for (const auto& [kind, colour] : reading.colours->changes)
            CHECK (colour == getChangeColour (kind, theme));

        REQUIRE (reading.colours->tracks.size() == std::size (trackTokens));

        for (const auto& [key, colour] : reading.colours->tracks)
            CHECK (colour == getTrackHue (key, theme));
    }
}

TEST_CASE ("A theme's token file that begins with a UTF-8 byte order mark reads as one without, as the build reads it")
{
    TemporaryFolder temporary;
    const auto text = getTokensFolder().getChildFile (getThemeFileName (ThemeName::light)).loadFileAsString();
    juce::MemoryBlock bytes;
    bytes.append ("\xef\xbb\xbf", 3);
    bytes.append (text.toRawUTF8(), text.getNumBytesAsUTF8());
    const auto file = temporary.folder.getChildFile ("light.tokens.json");
    REQUIRE (file.replaceWithData (bytes.getData(), bytes.getSize()));

    // As the gallery reads it (ThemeWatcher): the mark is passed over (the build's generator test checks the build does too).
    const auto reading = readThemeFile (file.loadFileAsString());
    REQUIRE (reading.colours.has_value());
    CHECK (reading.colours->palette.text == getPalette (ThemeName::light).text);
}

TEST_CASE ("A theme's token file reads its colours, translucent ones and aliases across its groups included")
{
    const auto dark = getPalette (ThemeName::dark);
    const auto reading =
        readThemeFile (writeThemeText ({ { "palette.accent", R"({ "colorSpace": "srgb", "components": [1, 0.5, 0], "alpha": 0.5 })" },
                                         { "palette.focus", R"("{palette.accent}")" },
                                         { "change.added", R"("{palette.focus}")" } }));
    REQUIRE (reading.colours.has_value());
    CHECK_FALSE (reading.mistake.has_value());

    const auto orange = juce::Colour ((juce::uint8) 255, (juce::uint8) 128, (juce::uint8) 0, (juce::uint8) 128);
    CHECK (reading.colours->palette.accent == orange);
    CHECK (reading.colours->palette.focus == orange);
    CHECK (reading.colours->palette.text == dark.text);

    for (const auto& [kind, colour] : reading.colours->changes)
        CHECK (colour == (kind == ChangeKind::added ? orange : getChangeColour (kind, ThemeName::dark)));
}

TEST_CASE ("A theme's token file with a mistake is refused, saying what is wrong and on which line")
{
    SUBCASE ("Not JSON")
    {
        const auto mistake = readMistake (writeThemeText().replace ("\"$type\": \"color\",", "\"$type\" \"color\","));
        CHECK (mistake.message.startsWith ("it isn't JSON"));
    }

    SUBCASE ("Not a JSON object")
    {
        CHECK (readMistake ("[1, 2]").message.contains ("object"));
    }

    SUBCASE ("JSON that juce::JSON reads and the build doesn't")
    {
        // A string in single quotes.
        const auto quoted = writeThemeText ({ { "palette.accent", "'{palette.text}'" } });
        auto mistake = readMistake (quoted);
        CHECK (mistake.message.startsWith ("it isn't JSON: a string is in double quotes"));
        CHECK (mistake.line == lineOf (quoted, "palette", "accent"));

        // A comma after the palette's last token, before its closing brace.
        const auto plain = writeThemeText();
        const auto withComma = plain.replace ("\n    },\n    \"family\"", ",\n    },\n    \"family\"");
        REQUIRE (withComma != plain);
        mistake = readMistake (withComma);
        CHECK (mistake.message.startsWith ("it isn't JSON: no comma after the last member"));
        CHECK (mistake.line == juce::StringArray::fromLines (withComma).indexOf ("    },") + 1);

        // A comment, refused here or by juce::JSON itself.
        CHECK (readMistake (plain.replace ("\"$description\"", "// a note\n    \"$description\"")).message.startsWith ("it isn't JSON"));
    }

    SUBCASE ("A file longer than a theme's is")
    {
        const auto mistake = readMistake (writeThemeText() + juce::String::repeatedString (" ", (int) maxThemeFileBytes));
        CHECK (mistake.line == 0);
        CHECK (mistake.message.contains ("1 MiB"));
    }

    SUBCASE ("A number JUCE's parser reads wrong, refused before it reads (JUCE workarounds W38 and W74)")
    {
        // A minus sign with no digit after it, and a whole number past the largest of 64 bits.
        for (const auto* alpha : { "-", "12345678901234567890123" })
        {
            CAPTURE (alpha);
            const auto text = writeThemeText (
                { { "palette.accent", R"({ "colorSpace": "srgb", "components": [1, 0.5, 0], "alpha": )" + juce::String (alpha) + " }" } });
            const auto mistake = readMistake (text);
            CHECK (mistake.line == 0);
            CHECK (mistake.message.startsWith ("it can't be read: a minus sign has no digit after it, or a number is too long"));
        }
    }

    SUBCASE ("A group Phazite has no colours in")
    {
        const auto text = writeThemeText().replace ("\"change\": {", "\"shadow\": {");
        const auto mistake = readMistake (text);
        CHECK (mistake.message.startsWith ("shadow:"));
        CHECK (mistake.line == lineOf (text, "shadow", "shadow"));
    }

    SUBCASE ("A colour Phazite has no such name for")
    {
        const auto text = writeThemeText ({}, R"("sparkle": { "$value": "{palette.accent}" })");
        const auto mistake = readMistake (text);
        CHECK (mistake.message.startsWith ("palette.sparkle:"));
        CHECK (mistake.line == lineOf (text, "palette", "sparkle"));
    }

    SUBCASE ("A colour left out")
    {
        const auto mistake = readMistake (writeThemeText ({ { "family.drive", "" } }));
        CHECK (mistake.message.startsWith ("family.drive: it is missing"));
    }

    SUBCASE ("A token of another type")
    {
        // The token's line is "accent": { "$value": <this> }: the type comes after the value.
        const auto text = writeThemeText ({ { "palette.accent", R"({ "value": 2, "unit": "px" }, "$type": "dimension")" } });
        const auto mistake = readMistake (text);
        CHECK (mistake.message.startsWith ("palette.accent: its $type is dimension"));
        CHECK (mistake.line == lineOf (text, "palette", "accent"));
    }

    SUBCASE ("A token with no type")
    {
        const auto text = writeThemeText().replace ("\"$type\": \"color\",", "");
        const auto mistake = readMistake (text);
        CHECK (mistake.message.contains ("it has no $type"));
    }

    SUBCASE ("A token that holds another")
    {
        const auto text =
            writeThemeText ({ { "palette.accent", R"({ "colorSpace": "srgb", "components": [1, 0, 0] }, "inner": { "$value": 1 })" } });
        const auto mistake = readMistake (text);
        CHECK (mistake.message.startsWith ("palette.accent: a token holds nothing but"));
        CHECK (mistake.line == lineOf (text, "palette", "accent"));
    }

    SUBCASE ("Colours that aren't, and aliases that come to none")
    {
        struct BadColour
        {
            const char* value;
            const char* says;
        };

        for (const auto& bad :
             { BadColour { R"({ "colorSpace": "display-p3", "components": [1, 0, 0] })", "colorSpace" },
               BadColour { R"({ "colorSpace": "srgb", "components": [1.5, 0, 0] })", "from 0 to 1" },
               BadColour { R"({ "colorSpace": "srgb", "components": [1, 0] })", "is an object" },
               BadColour { R"({ "colorSpace": "srgb", "components": [1, "0", 0] })", "from 0 to 1" },
               BadColour { R"({ "colorSpace": "srgb", "components": [1, 0, 0], "alpha": 2 })", "alpha" },
               BadColour { R"({ "colorSpace": "srgb", "components": [1, 0, 0], "hex": "#00ff00" })",
                           "isn't the color its components give, #ff0000" },
               BadColour { R"("#ff0000")", "an alias of another color" }, BadColour { R"(12)", "is an object" },
               BadColour { R"("{palette.sparkle}")", "names no color" }, BadColour { R"("{palette.accent}")", "goes round" } })
        {
            CAPTURE (bad.value);
            const auto text = writeThemeText ({ { "palette.accent", bad.value } });
            const auto mistake = readMistake (text);
            CHECK (mistake.message.startsWith ("palette.accent:"));
            CHECK (mistake.message.contains (bad.says));
            CHECK (mistake.line == lineOf (text, "palette", "accent"));
        }
    }

    SUBCASE ("Aliases that go round through others")
    {
        const auto text = writeThemeText ({ { "palette.accent", R"("{palette.focus}")" },
                                            { "palette.focus", R"("{change.added}")" },
                                            { "change.added", R"("{palette.accent}")" } });
        CHECK (readMistake (text).message.contains ("goes round"));
    }
}

TEST_CASE ("A theme's colours read from its file replace those it was built with, and are put back")
{
    const BuiltColoursBack putBack;
    const auto builtDark = getPalette (ThemeName::dark);
    const auto builtLight = getPalette (ThemeName::light);

    auto reading = readThemeFile (writeThemeText ({ { "palette.accent", R"({ "colorSpace": "srgb", "components": [1, 0, 0] })" },
                                                    { "family.drive", R"({ "colorSpace": "srgb", "components": [0, 1, 0] })" },
                                                    { "change.removed", R"({ "colorSpace": "srgb", "components": [0, 0, 1] })" } }));
    REQUIRE (reading.colours.has_value());
    replaceThemeColours (ThemeName::dark, reading.colours);

    CHECK (getPalette (ThemeName::dark).accent == juce::Colours::red);
    CHECK (getPalette (ThemeName::dark).text == builtDark.text);
    CHECK (getFamilyColour (DeviceFamily::drive, ThemeName::dark) == std::optional<juce::Colour> (juce::Colour (0xff00ff00)));
    CHECK (getChangeColour (ChangeKind::removed, ThemeName::dark) == juce::Colour (0xff0000ff));
    CHECK (getPalette (ThemeName::light).accent == builtLight.accent); // only the theme replaced

    // A look takes the replaced colours at its next setTheme(), as the gallery's does.
    LookAndFeel look;
    look.setTheme (ThemeName::dark);
    CHECK (look.getPalette().accent == juce::Colours::red);

    replaceThemeColours (ThemeName::dark, std::nullopt);
    CHECK (getPalette (ThemeName::dark).accent == builtDark.accent);
    CHECK (getChangeColour (ChangeKind::removed, ThemeName::dark) != juce::Colour (0xff0000ff));
    look.setTheme (ThemeName::dark);
    CHECK (look.getPalette().accent == builtDark.accent);
}
