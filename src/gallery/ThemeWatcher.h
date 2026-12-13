// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ui/theme/DesignTokens.h"

#include <juce_events/juce_events.h>

#include <array>
#include <functional>

namespace phazite::gallery
{
// Watches the three theme files in a tokens folder (dark, light and high-contrast.tokens.json) and puts what each holds in
// place of the colours Phazite was built with (ui::replaceThemeColours()) as it is saved: twice a second it looks at each
// file's time and size, and reads one that changed (ui::readThemeFile()). A file with a mistake keeps the colours it gave
// last, and its mistake is told until it is put right. Message thread.
class ThemeWatcher : private juce::Timer
{
public:
    ThemeWatcher();
    ~ThemeWatcher() override;

    // Watches another folder, reading its files at once.
    void setFolder (const juce::File&);
    const juce::File& getFolder() const noexcept { return folder; }

    // Reads every file again, whether it changed or not.
    void reload();

    // The mistakes in the files now, one line each ("light.tokens.json, line 12: palette.text: ..."): empty where there is none.
    juce::StringArray getMistakes() const;

    // Told after the colours of one or more themes changed, or a mistake was found or put right.
    std::function<void()> onChange;

private:
    struct Watched
    {
        juce::Time modified;
        juce::int64 size = -1;
        juce::String mistake;
    };

    juce::File folder;
    std::array<Watched, std::size (ui::everyTheme)> watched; // by ui::ThemeName

    void timerCallback() override;
    bool check (ui::ThemeName, bool always); // true if what it gave changed
};
} // namespace phazite::gallery
