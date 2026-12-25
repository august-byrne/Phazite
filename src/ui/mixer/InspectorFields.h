// SPDX-License-Identifier: AGPL-3.0-or-later
// The fields the inspector's pages are made of (InspectorPage.h, InspectorPages.h): a value of one thing selected or of several,
// and a note's name as it is shown and typed.
#pragma once

#include "model/commands/SongGesture.h"
#include "ui/components/Controls.h"
#include "ui/components/WheelBurst.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <limits>
#include <memory>
#include <optional>

namespace phazite::ui
{
// A value of one item or of several, as Logic Pro's inspector shows one for several regions: the lowest of theirs, or their
// range while they differ ("64 to 100"). Dragged, scrolled or stepped with the arrow keys, each item changes by as much as the
// field, by whole steps from where it was, as far as the first of them to reach its end goes, so that what is between them
// stays (change; a drag is one undo step, and so is a turn of the wheel); a value typed goes to set. Its value at its left, as
// the page's lists and names have theirs.
struct MultiField : public NumberField
{
    MultiField (ProjectContext&, const juce::String& title, double minimum, double maximum, double step, const juce::String& undoName);
    ~MultiField() override; // ends a drag in progress, keeping its change

    // What the items have now: their lowest value and their highest. While a value is typed in it or it is dragged, it goes on
    // showing that.
    void show (double low, double high);

    double snapValue (double attemptedValue, DragMode) override; // a drag changes the items by whole steps from where they were
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<juce::String (double)> format;
    std::function<std::optional<double> (const juce::String&)> parse;
    std::function<void (double amount)> change = [] (double) {};
    std::function<void (double value)> set = [] (double) {};

    // Where set, what is typed is read by it in place of parse, calling back later (a plug-in's value, which its helper reads
    // without the message thread waiting: known bug 166); its call must come after it has returned.
    std::function<void (const juce::String&, std::function<void (std::optional<double>)>)> parseLater;

private:
    ProjectContext& context;
    const juce::String dragName;
    std::unique_ptr<SongGesture> gesture;
    WheelBurst burst { *this };  // a turn of the wheel, whose gesture it ends: after the gesture
    bool turning = false;        // the wheel is moving it
    std::optional<double> typed; // the value typed, until it is set
    juce::String beingRead;      // what was typed, while parseLater reads it
    double lowest = 0.0, highest = 0.0;
    double shown = 0.0;    // the lowest, as the items have it, which a change is from
    double dragFrom = 0.0; // the field's value as the drag started
};

// A note's name, with middle C as C4 (the keys' and the top bar's), and one typed so ("F#3", "Bb2") or as its number.
juce::String getPitchName (int pitch);
std::optional<double> parsePitch (const juce::String&);

// What a value typed that is no finite number passes on as, which the model's setters refuse (known bug 148).
inline constexpr auto noNumber = std::numeric_limits<float>::quiet_NaN();
} // namespace phazite::ui
