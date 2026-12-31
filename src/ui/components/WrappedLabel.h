// SPDX-License-Identifier: AGPL-3.0-or-later
// A label that shows its text whole, on as many lines as it takes: what a notice says, or why something failed, which may name
// a file by its path. A line ends between two words, and inside one only where the word is longer than a line.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
class WrappedLabel : public juce::Label
{
public:
    // How tall it must be, so wide, for all of its text, with a little to spare: 0 without a text.
    int getHeightFor (int width) const;

    // Draws its text alone, in the lines that height was measured with. Where only the last word of a text is longer than a
    // line, juce::Label doesn't break it but cuts it short with dots, however tall the label is. JUCE workaround W106
    // (docs/juce-workarounds.md).
    void paint (juce::Graphics&) override;

private:
    // What a layout is made of.
    struct Parts
    {
        juce::String text;
        juce::Font font;
        juce::Colour colour;
        juce::Justification justification;
        int width;

        bool operator== (const Parts&) const = default;
    };

    // Its text laid out for a width: kept until something of it changes, as a notice is painted again at each frame of what
    // moves under it.
    const juce::TextLayout& layOutFor (int width) const;
    mutable juce::TextLayout layout;
    mutable std::optional<Parts> laidOut; // what that is made of
};
} // namespace phazite::ui
