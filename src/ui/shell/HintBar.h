// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
// The strip along the bottom of the window. It says what the control under the pointer does (its
// tooltip, or its description), and otherwise shows the default hint: the guide's next step, or a general tip. While a drag in
// an editor moves something, it says where that is now instead (TimelineEditor::getDragReadout()); while an item from the
// browser is held over a place that says what a drop there would do, that (DropReadout, ui/input/LibraryDrag.h), or a time
// line editor's readout of where it would go, read where the pointer is (the one way a drop target's words reach it).
class HintBar : public juce::Component,
                private DisplayTicker::Display
{
public:
    HintBar();
    ~HintBar() override;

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

    // Where the pointer was at the last move of a drag, whatever component it began on (from every component's mouse events:
    // juce::Desktop::addGlobalMouseListener()), and whether a button is still held: JUCE keeps as under the pointer the
    // component the press began on until the button goes up, and the mouse source's place is the system pointer's, which
    // the events agree with.
    struct DragWatch final : juce::MouseListener
    {
        // The press too, so that a place left from a drag whose release was never heard isn't looked at again.
        void mouseDown (const juce::MouseEvent& e) override
        {
            at = e.getScreenPosition();
            held = true;
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            at = e.getScreenPosition();
            held = true;
        }
        void mouseUp (const juce::MouseEvent&) override { held = false; }

        juce::Point<int> at;
        bool held = false;
    } dragWatch;

    // Checks the component under the pointer (and while a button is held, the one where the pointer is, which JUCE doesn't
    // take as under it then), while it shows; repaints only on change.
    void tick() override;
};
} // namespace phazite::ui
