// SPDX-License-Identifier: AGPL-3.0-or-later
// One of the status bar's items (StatusBar.h): a short text, an icon before it where it has one, lit under the pointer
// where a click on it does something, and for something that takes a while, a bar of how far it has come after the
// text. What it says in full is its tooltip, which the hint bar shows too. A switch among them (Low Latency) is lit
// while it is on. Made by the status bar, and by the gallery (src/gallery), which shows it in each look as the bar
// draws it.
#pragma once

#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>

namespace phazite::ui
{
class StatusItem final : public juce::Button
{
public:
    enum class Emphasis
    {
        quiet,  // as it should be
        normal, // worth a look: changes not saved
        warning // needs the user: no audio output, the engine near its limit
    };

    // Opens something by default (its menu or its window); a switch says it is one (ui::setButtonIntent()). A click
    // leaves the keys where they were.
    explicit StatusItem (const juce::String& title);

    // What a click does (a command, its menu or its window): an item with an action is lit under the pointer, takes
    // the keys from Tab and draws their focus (WCAG 2.2, 2.4.7); one without, a text alone, does none of these.
    void setAction (std::function<void()>);

    // What it says, and how much it asks to be looked at; its title too, what screen readers say.
    void show (const juce::String& shown, Emphasis);

    // Its tooltip, worked out as it is asked for: for one that changes by itself (which tracks take the most of the CPU),
    // so that nothing works it out while nobody reads it. It then stays as it is for two seconds: juce::TooltipWindow waits
    // again for a text that changed, so one that changed at every look would never show.
    void setTooltipSource (std::function<juce::String()>);
    juce::String getTooltip() override;

    // How far something has come, from 0 to 1, as a bar after the text; or no bar.
    void showProgress (std::optional<double>);
    std::optional<double> getProgress() const noexcept { return progress; }

    // An icon before its text, as VS Code's status bar items have.
    void setIcon (Icon);

    // As wide as its icon, its text and its bar: its text measured once for each text, as the bar asks several times a
    // second whether an item's width changed, and measuring shapes the text.
    int getPreferredWidth() const;

    // As wide as it would be saying this: a width it keeps whatever it says (the CPU's, at its widest).
    int getWidthFor (const juce::String& shown) const;

    void lookAndFeelChanged() override;
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    using juce::Button::onClick; // set through setAction(), which says too whether the item takes the keys

    std::function<juce::String()> tooltipSource;
    juce::String heldTooltip;       // what it gave last,
    juce::uint32 tooltipHeldAt = 0; // and when
    Emphasis emphasis = Emphasis::quiet;
    std::optional<double> progress;
    std::unique_ptr<TintedIcon> icon;
    mutable juce::String measuredText;
    mutable int measuredWidth = 0;
    mutable bool measured = false, measuredWithProgress = false;

    juce::Font getFont() const;
};
} // namespace phazite::ui
