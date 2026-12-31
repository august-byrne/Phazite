// SPDX-License-Identifier: AGPL-3.0-or-later
// One of a window's own buttons, at the right end of a title bar that Phazite draws: the main window's (ui/shell/TitleBar.h),
// and that of a window beside it, a dialog's, a device's or a panel's, which ui::LookAndFeel draws. As wide as Windows 11's, its
// glyph as big as Windows draws its own, and Close red under the pointer as there, in every theme.
#pragma once

#include "Icons.h"

#include <optional>

namespace phazite::ui
{
class WindowButton : public juce::Button
{
public:
    enum class Kind
    {
        minimise,
        maximise, // on (setToggleState()) while its window is maximized, which it then restores, as its glyph and its title say
        close
    };

    explicit WindowButton (Kind);

    void setDimmed (bool); // while another window is in front
    bool isDimmed() const noexcept { return dimmed; }

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    const Kind kind;
    TintedIcon glyph;
    std::optional<TintedIcon> glyphWhileOn;
    bool dimmed = false;

    void buttonStateChanged() override;
};
} // namespace phazite::ui
