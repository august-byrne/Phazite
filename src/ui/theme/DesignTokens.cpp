// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DesignTokens.h"

#include <array>

namespace phazite::ui
{
namespace
{
    juce::Colour pick (const ThemeColourValues& values, ThemeName theme)
    {
        switch (theme)
        {
            case ThemeName::light:
                return juce::Colour (values.light);
            case ThemeName::highContrast:
                return juce::Colour (values.highContrast);
            case ThemeName::porcelainDark:
                return juce::Colour (values.porcelainDark);
            case ThemeName::porcelainLight:
                return juce::Colour (values.porcelainLight);
            case ThemeName::slateDark:
                return juce::Colour (values.slateDark);
            case ThemeName::slateLight:
                return juce::Colour (values.slateLight);
            case ThemeName::dark:
            default:
                return juce::Colour (values.dark);
        }
    }

    // The colours replaceThemeColours() put in place of each theme's own, by ThemeName.
    std::array<std::optional<ThemeColours>, std::size (everyTheme)>& getReplacedColours()
    {
        static std::array<std::optional<ThemeColours>, std::size (everyTheme)> replaced;
        return replaced;
    }

    const ThemeColours* findReplacedColours (ThemeName theme)
    {
        const auto& replaced = getReplacedColours()[(size_t) theme];
        return replaced.has_value() ? &*replaced : nullptr;
    }
} // namespace

Palette getPalette (ThemeName theme)
{
    if (const auto* replaced = findReplacedColours (theme))
        return replaced->palette;

    Palette palette;

    for (const auto& token : paletteTokens)
        palette.*(token.role) = pick (token.values, theme);

    return palette;
}

std::optional<juce::Colour> getFamilyColour (DeviceFamily family, ThemeName theme)
{
    if (const auto* replaced = findReplacedColours (theme))
    {
        for (const auto& [replacedFamily, colour] : replaced->families)
            if (replacedFamily == family)
                return colour;

        return std::nullopt;
    }

    for (const auto& token : familyTokens)
        if (token.family == family)
            return pick (token.values, theme);

    return std::nullopt; // an instrument, which keeps the accent
}

juce::Colour getChangeColour (ChangeKind kind, ThemeName theme)
{
    if (const auto* replaced = findReplacedColours (theme))
    {
        for (const auto& [replacedKind, colour] : replaced->changes)
            if (replacedKind == kind)
                return colour;
    }

    for (const auto& token : changeTokens)
        if (token.kind == kind)
            return pick (token.values, theme);

    jassertfalse; // every kind has a colour in the theme files
    return {};
}

juce::Colour getTrackHue (TrackColourKey key, ThemeName theme)
{
    if (const auto* replaced = findReplacedColours (theme))
    {
        for (const auto& [replacedKey, colour] : replaced->tracks)
            if (replacedKey == key)
                return colour;
    }

    for (const auto& token : trackTokens)
        if (token.key == key)
            return pick (token.values, theme);

    jassertfalse; // every key has a hue in the theme files
    return getExchangeColour (key);
}

void replaceThemeColours (ThemeName theme, std::optional<ThemeColours> colours)
{
    JUCE_ASSERT_MESSAGE_THREAD
    getReplacedColours()[(size_t) theme] = std::move (colours);
}
} // namespace phazite::ui
