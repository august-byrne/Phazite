// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ThemeWatcher.h"

#include "ui/theme/ThemeFile.h"

namespace phazite::gallery
{
namespace
{
    constexpr ui::ThemeName everyTheme[] { ui::ThemeName::dark, ui::ThemeName::light, ui::ThemeName::highContrast };
    constexpr int checkMilliseconds = 500;
} // namespace

ThemeWatcher::ThemeWatcher()
{
    startTimer (checkMilliseconds);
}

ThemeWatcher::~ThemeWatcher()
{
    stopTimer();
}

void ThemeWatcher::setFolder (const juce::File& newFolder)
{
    folder = newFolder;
    reload();
}

void ThemeWatcher::reload()
{
    for (const auto theme : everyTheme)
        check (theme, true);

    if (onChange != nullptr)
        onChange();
}

juce::StringArray ThemeWatcher::getMistakes() const
{
    juce::StringArray mistakes;

    for (const auto& file : watched)
        if (file.mistake.isNotEmpty())
            mistakes.add (file.mistake);

    return mistakes;
}

void ThemeWatcher::timerCallback()
{
    auto changed = false;

    for (const auto theme : everyTheme)
        changed = check (theme, false) || changed;

    if (changed && onChange != nullptr)
        onChange();
}

bool ThemeWatcher::check (ui::ThemeName theme, bool always)
{
    auto& file = watched[(size_t) theme];
    const auto name = ui::getThemeFileName (theme);
    const auto path = folder.getChildFile (name);
    const auto modified = path.getLastModificationTime();
    const auto size = path.getSize();

    if (! always && modified == file.modified && size == file.size)
        return false;

    file.modified = modified;
    file.size = size;
    const auto mistakeBefore = file.mistake;

    if (! path.existsAsFile())
    {
        file.mistake = name + ": there is no such file in " + folder.getFullPathName() + ".";
        return file.mistake != mistakeBefore;
    }

    // Not loaded at all where it is too long: readThemeFile() would refuse it, after the message thread had read it whole.
    auto reading =
        size > ui::maxThemeFileBytes
            ? ui::ThemeFileReading { std::nullopt,
                                     ui::ThemeFileMistake { 0, "it is longer than a theme's file is (1 MiB): is it the right file?" } }
            : ui::readThemeFile (path.loadFileAsString());

    if (reading.mistake.has_value())
    {
        const auto line = reading.mistake->line > 0 ? ", line " + juce::String (reading.mistake->line) : juce::String();
        file.mistake = name + line + ": " + reading.mistake->message;
        return file.mistake != mistakeBefore;
    }

    file.mistake.clear();
    ui::replaceThemeColours (theme, std::move (reading.colours));
    return true;
}
} // namespace phazite::gallery
