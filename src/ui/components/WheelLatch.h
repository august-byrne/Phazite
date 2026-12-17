// SPDX-License-Identifier: AGPL-3.0-or-later
// A turn of the mouse wheel stays with what its first notch moved, as a browser keeps a scroll with what it began
// scrolling: a knob, a fader, a graph's handle or a number field that a scrolling view slides under a still pointer
// takes nothing from the wheel, and the view goes on scrolling.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
// A turn of the wheel is a run of notches less than half a second apart (WheelBurst::restMilliseconds), with no press, no
// key and no move of the pointer between them. A move ends it only where the pointer's place on the screen changed and at
// least nudgeMilliseconds have passed since its last notch, or where the pointer left the control that took it: a hand that
// nudges the mouse as it rolls the wheel keeps it, and JUCE's moves as what is under a still pointer slides
// (juce::Component::sendFakeMouseMove()) never end it.
//
// Its first notch decides whose it is. A control that changes a value by the wheel asks for each notch before it takes it
// (mayTake()): one that asks for the first notch of a turn takes the whole turn, every notch of it, even past its value's
// end; a turn whose first notch no control asked for scrolls, and every later notch of it goes past every control to what
// is around it, even where the view can scroll no further. A notch of a trackpad's momentum
// (juce::MouseWheelDetails::isInertial) never begins a control's turn.
//
// The desktop's notches, moves and presses are heard while a control that may take the wheel lives (Hearing), as JUCE
// delivers them, before or after the control hears them: a notch heard twice is counted once, by the desktop's count of
// them (juce::Desktop::getMouseWheelMoveCounter()), and its time (juce::MouseEvent::eventTime) measures the rest and the
// nudge alone. A press anywhere ends the turn, and the burst open (WheelBurst::endAll(), which a key and a
// command run end both through too). Message thread only; nothing is allocated for a notch.
class WheelLatch
{
public:
    // Whether a notch is the control's to take: the first notch of a turn, unless it is a trackpad's momentum, or a later
    // notch of a turn whose first the control took. Where it isn't, the control passes it on to what is around it, as
    // juce::Component::mouseWheelMove() does. Asked once a notch, before the control takes it, and only where the control
    // would take it (over a handle the wheel turns, with a value that can move).
    static bool mayTake (juce::Component& control, const juce::MouseEvent&, const juce::MouseWheelDetails&);

    // Ends the turn open, if one is: the next notch begins one. WheelBurst::endAll() calls it, as the tests do in place of
    // waiting for the wheel to rest.
    static void end() noexcept;

    // While one lives, the desktop's notches, moves and presses are heard. Each control that may take the wheel holds one
    // (a WheelBurst holds one), so that a turn's first notch is heard wherever it lands, before a control slides under the
    // pointer and asks for a later one.
    class Hearing
    {
    public:
        Hearing();
        ~Hearing();

        JUCE_DECLARE_NON_COPYABLE (Hearing)
    };

    static constexpr int nudgeMilliseconds = 100;
};
} // namespace phazite::ui
