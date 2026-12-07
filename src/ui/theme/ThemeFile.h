// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "DesignTokens.h"

#include <juce_core/juce_core.h>

#include <optional>

namespace phazite::ui
{
// What is wrong in a theme's token file, and the line it is on (1 for the first; 0 where it is the file's as a whole).
struct ThemeFileMistake
{
    int line = 0;
    juce::String message;
};

// A theme's token file read, as resources/design/<theme>.tokens.json holds it: its colours, or the first mistake in it.
struct ThemeFileReading
{
    std::optional<ThemeColours> colours;
    std::optional<ThemeFileMistake> mistake;
};

// Reads a theme's token file (DTCG 2025.10: resources/design/README.md) as the build reads it (cmake/DesignTokens.cmake),
// with the same rules: the groups palette, family and change, each with every one of the names Phazite was built with and
// no other, each a colour in sRGB (its components and alpha from 0 to 1, its hex, if given, the same colour) or an alias
// of another of the file's ("{palette.text}") that comes to one. The gallery reads the theme files with it as they are
// saved, and gives what it reads to replaceThemeColours(); the sizes and everything else in base.tokens.json are compiled
// in. It refuses what juce::JSON reads but the build's JSON doesn't (a string in single quotes, a comma before a closing
// brace or bracket, a comment), and a text longer than maxThemeFileBytes. The build stays the judge (cmake/DesignTokens.cmake
// reads every file whole, base.tokens.json too), as the designer's guide says.
ThemeFileReading readThemeFile (const juce::String& text);

// The longest theme file read (in its UTF-8 bytes): the three of the repository are about 10 KiB each, and a larger one is
// refused as a mistake before it is read, on the message thread.
inline constexpr juce::int64 maxThemeFileBytes = 1024 * 1024;

// The file a theme's tokens are in, in the tokens' folder: "dark.tokens.json", "light.tokens.json" or
// "high-contrast.tokens.json".
juce::String getThemeFileName (ThemeName);
} // namespace phazite::ui
