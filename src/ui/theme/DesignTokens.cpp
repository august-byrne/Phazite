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

namespace
{
    float getLiftShare (Lift lift) noexcept
    {
        return lift == Lift::selected ? 1.0f : LiftTint::shown;
    }
} // namespace

juce::Colour getLiftedSurface (juce::Colour surface, ThemeName theme, Lift lift)
{
    const auto light = isLightTheme (theme);
    return surface.interpolatedWith (light ? juce::Colours::white : getPalette (theme).text,
                                     (light ? LiftTint::light : LiftTint::dark) * getLiftShare (lift));
}

std::optional<juce::Colour> getLiftEdge (ThemeName theme, Lift lift)
{
    return isLightTheme (theme) ? std::optional (getPalette (theme).textMuted.withAlpha (LiftTint::lightEdge * getLiftShare (lift)))
                                : std::nullopt;
}

Palette getLiftedPalette (ThemeName theme, Lift lift)
{
    auto palette = getPalette (theme);

    // The lines go with the surface they are drawn on in the dark, where they are lighter than it; in the light they are
    // darker, and stay so.
    if (! isLightTheme (theme))
    {
        palette.border = getLiftedSurface (palette.border, theme, lift);
        palette.controlBorder = getLiftedSurface (palette.controlBorder, theme, lift);
        palette.textMuted = palette.textMuted.interpolatedWith (palette.text, LiftTint::muted * getLiftShare (lift));
        palette.text = palette.text.interpolatedWith (palette.textBright, getLiftShare (lift));
        palette.danger = palette.danger.interpolatedWith (palette.textBright, LiftTint::danger * getLiftShare (lift));
    }

    palette.surfaceRaised = getLiftedSurface (palette.surfaceRaised, theme, lift);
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
    return toColour (getExchangeColour (key));
}

juce::Colour toColour (RgbColour colour) noexcept
{
    return { colour.red, colour.green, colour.blue };
}

void replaceThemeColours (ThemeName theme, std::optional<ThemeColours> colours)
{
    JUCE_ASSERT_MESSAGE_THREAD
    getReplacedColours()[(size_t) theme] = std::move (colours);
}
} // namespace phazite::ui
