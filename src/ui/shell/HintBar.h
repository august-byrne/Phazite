// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
// The strip along the bottom of the window. It says what the control under the pointer does (its
// tooltip, or its description), and otherwise shows the default hint: the guide's next step, or a general tip. While a drag in
// an editor moves something, it says where that is now instead (TimelineEditor::getDragReadout()).
class HintBar : public juce::Component,
                private DisplayTicker::Display
{
public:
    HintBar();

    // The hint for when the pointer is on nothing that explains itself, asked for each time the bar looks (ten times a
    // second while it shows), so it follows the keys and the guide.
    void setDefaultHint (std::function<juce::String()>);

    juce::String getHint() const { return hint; } // what it shows now
    void paint (juce::Graphics&) override;

    // Something wrong that needs the user, such as no audio output: shown in place of the hints, in the warning color, until
    // cleared (an empty text); a click runs fix.
    void setAlert (const juce::String& text, std::function<void()> fix);
    juce::String getAlert() const { return alert; }

    // What a command just made that its name doesn't say, such as copies that didn't fit (CommandRegistry.h,
    // takeCommandOutcome()): shown in place of the hints, whatever is under the pointer, for outcomeSeconds, and said by
    // screen readers as it comes.
    void showOutcome (const juce::String&);
    static constexpr double outcomeSeconds = 6.0;

    // A click while no alert shows: the lesson's next step (AppShell, Lessons.h).
    std::function<void()> onClick;

    void mouseUp (const juce::MouseEvent&) override;

private:
    // How often it looks for what to say, at the displays' ticks: ten times a second, and while a drag's readout shows, at
    // every tick, as often as it changes.
    static constexpr double hintHz = 10.0, dragReadoutHz = DisplayTicker::ticksPerSecond;

    std::function<juce::String()> defaultHint;
    juce::String hint, alert, outcome;
    double outcomeUntil = 0.0; // when the outcome goes, in milliseconds (juce::Time::getMillisecondCounterHiRes())
    std::function<void()> fixAlert;
    bool readingDrag = false; // at the drag readout's rate

    void tick() override; // checks the component under the pointer, while it shows; repaints only on change
};
} // namespace phazite::ui
