// SPDX-License-Identifier: AGPL-3.0-or-later
// Every design token's value (src/ui/theme/DesignTokens.h, made from resources/design/*.tokens.json), compared with
// golden/design/tokens.txt: each size, spacing, corner, text size, time and alpha with its C++ type, and each theme's
// palette, device families' and changes' colours. A change to a token's value shows here; a change to the files that
// changes none (a description, an order) doesn't.
#include "GoldenFiles.h"
#include "TestHelpers.h"
#include "ui/theme/DesignTokens.h"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <utility>

namespace
{
using namespace phazite::ui;

constexpr const char* aboutTheTokens =
    "# Every design token's value (tests/GoldenDesignTokenTests.cpp), sorted: each token with its C++ type and value, then\n"
    "# each theme's palette, device families' and changes' colours (as juce::Colour takes them, AARRGGBB). A change here is a\n"
    "# change to how Phazite looks: regenerate with PHAZITE_UPDATE_GOLDEN=1 and read the difference.\n";

// The decimal with the fewest digits after its point that reads back as the same value.
template <typename Number>
juce::String toShortest (Number value)
{
    for (int decimals = 0; decimals <= 20; ++decimals)
    {
        char text[64];
        std::snprintf (text, sizeof (text), "%.*f", decimals, (double) value);

        // Compared bit for bit: the same value, not one near it.
        if constexpr (std::is_same_v<Number, float>)
        {
            if (std::bit_cast<juce::uint32> (std::strtof (text, nullptr)) == std::bit_cast<juce::uint32> (value))
                return text;
        }
        else if (std::bit_cast<juce::uint64> (std::strtod (text, nullptr)) == std::bit_cast<juce::uint64> (value))
        {
            return text;
        }
    }

    jassertfalse;
    return {};
}

juce::String describe (int value)
{
    return "int " + juce::String (value);
}
juce::String describe (float value)
{
    return "float " + toShortest (value);
}
juce::String describe (double value)
{
    return "double " + toShortest (value);
}
juce::String describe (juce::uint32 value)
{
    return "uint32 " + juce::String::toHexString (value).paddedLeft ('0', 8);
}

juce::String describeColour (juce::Colour colour)
{
    return juce::String::toHexString (colour.getARGB()).paddedLeft ('0', 8);
}

juce::StringArray describeEveryToken()
{
    juce::StringArray lines;
    const auto visit = [&lines] (const TokenFacts& facts, auto value) { lines.add (juce::String (facts.name) + " " + describe (value)); };
    forEachDesignToken (visit);
    forEachComputedToken (visit);

    const std::pair<ThemeName, const char*> themes[] = { { ThemeName::dark, "dark" },
                                                         { ThemeName::light, "light" },
                                                         { ThemeName::highContrast, "highContrast" },
                                                         { ThemeName::porcelainDark, "porcelainDark" },
                                                         { ThemeName::porcelainLight, "porcelainLight" },
                                                         { ThemeName::slateDark, "slateDark" },
                                                         { ThemeName::slateLight, "slateLight" } };
    static_assert (std::size (themes) == std::size (everyTheme));

    for (const auto& [theme, themeName] : themes)
    {
        const auto palette = getPalette (theme);
        const juce::String prefix = juce::String ("theme ") + themeName + " ";
        const auto colour = [&] (const char* name, juce::Colour value)
        { lines.add (prefix + "palette." + name + " " + describeColour (value)); };

        for (const auto& token : paletteTokens)
            colour (token.name, palette.*(token.role));

        const std::pair<DeviceFamily, const char*> families[] = {
            { DeviceFamily::instrument, "instrument" }, { DeviceFamily::dynamics, "dynamics" }, { DeviceFamily::tone, "tone" },
            { DeviceFamily::drive, "drive" },           { DeviceFamily::space, "space" },       { DeviceFamily::motion, "motion" },
            { DeviceFamily::stereo, "stereo" },         { DeviceFamily::voice, "voice" }
        };

        for (const auto& [family, familyName] : families)
        {
            const auto familyColour = getFamilyColour (family, theme);
            lines.add (prefix + "family." + familyName + " " + (familyColour.has_value() ? describeColour (*familyColour) : "none"));
        }

        const std::pair<ChangeKind, const char*> changes[] = { { ChangeKind::added, "added" },
                                                               { ChangeKind::changed, "changed" },
                                                               { ChangeKind::removed, "removed" } };

        for (const auto& [kind, kindName] : changes)
            lines.add (prefix + "change." + kindName + " " + describeColour (getChangeColour (kind, theme)));

        // By the model's words, which the track group's names are (DesignTokenTests.cpp checks that).
        for (const auto& trackColour : phazite::getTrackColours())
            lines.add (prefix + "track." + trackColour.word + " " + describeColour (getTrackHue (trackColour.key, theme)));
    }

    lines.sort (false);
    return lines;
}

// The names of the tokens src/ui/theme/DesignTokens.h declares itself (worked out from others), as C++ reads them
// ("Shell::transportBarHeight"), read from its text: each inline constexpr's declarators, in the namespace around it.
juce::StringArray readComputedTokenNames()
{
    const auto header =
        phazite::test::getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("src/ui/theme/DesignTokens.h");
    REQUIRE (header.existsAsFile());

    juce::StringArray names;
    juce::String space;

    for (auto line : juce::StringArray::fromLines (header.loadFileAsString()))
    {
        line = line.trim();

        if (line.startsWith ("namespace ") && ! line.contains ("::"))
            space = line.fromFirstOccurrenceOf ("namespace ", false, false).trim() + "::";
        else if (line.startsWith ("} // namespace") && ! line.contains ("::"))
            space.clear();

        if (! line.startsWith ("inline constexpr "))
            continue;

        // After the type, the declarators to the semicolon, split at the commas outside brackets.
        const auto declarators = line.fromFirstOccurrenceOf ("inline constexpr ", false, false)
                                     .fromFirstOccurrenceOf (" ", false, false)
                                     .upToLastOccurrenceOf (";", false, false);
        const auto ended = declarators + ",";
        auto depth = 0;
        juce::String declarator;

        for (auto pointer = ended.getCharPointer(); ! pointer.isEmpty();)
        {
            const auto character = pointer.getAndAdvance();

            if (character == '(' || character == '{' || character == '[')
                ++depth;
            else if (character == ')' || character == '}' || character == ']')
                --depth;

            if (character == ',' && depth == 0)
            {
                names.add (
                    space
                    + declarator.trim().initialSectionContainingOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_"));
                declarator.clear();
            }
            else
            {
                declarator += character;
            }
        }
    }

    return names;
}
} // namespace

// forEachComputedToken() is a list by hand: a token worked out in DesignTokens.h and left out of it would be missing from
// the golden text (and the gallery), so its names are compared with the header's own declarations.
TEST_CASE ("Every token DesignTokens.h works out from others is in forEachComputedToken(), and so in the golden text")
{
    auto declared = readComputedTokenNames();
    juce::StringArray listed;
    forEachComputedToken ([&listed] (const TokenFacts& facts, auto) { listed.add (facts.name); });

    declared.sort (false);
    listed.sort (false);
    CAPTURE (declared.joinIntoString (", "));
    CAPTURE (listed.joinIntoString (", "));
    CHECK (declared.contains ("History::rowText")); // the reading finds a second declarator on a line
    CHECK (declared == listed);
}

TEST_SUITE ("golden")
{
    TEST_CASE ("Golden design tokens: every token's value and type, and every theme's colours, as the window takes them")
    {
        const auto text = juce::String (aboutTheTokens) + describeEveryToken().joinIntoString ("\n") + "\n";
        phazite::test::checkGoldenText ("design/tokens.txt", text, [] (const juce::String& expected, const juce::String& actual)
                                        { return phazite::test::compareLines (expected, actual, 40); });
    }
}
