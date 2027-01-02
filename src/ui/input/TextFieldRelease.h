// SPDX-License-Identifier: AGPL-3.0-or-later
// A text field lets the keys go when the mouse is pressed anywhere else, as text fields do in other apps, so that they go
// back to the window's shortcuts (Space plays again); and a field the keys left shows no selection (the owner's request,
// 2026-11-07). JUCE leaves the keys in a field when a press lands on what doesn't take them (a panel's background, a
// button, a knob), and draws a field's selection at half strength once the keys have gone. A knob or a fader (a slider)
// that has the keys lets them go the same way, as the number keys type a value into it (ui::ValueSlider) and the arrow
// keys move it: a press elsewhere gives the tools' and the tracks' keys back to the shortcuts.
//
// A press in a menu or a call-out over the field (its own menu's Cut, Copy and Paste) is the field's, as is one on the
// scroll bar of a view that the field is in, with which the user looks at what they write about; and one outside the dialog
// a field is in changes nothing, as the dialog ignores it. A field whose window went behind another app's keeps its
// selection: the keys come back to it with the window. And a press while the window takes no input (work holds it) changes
// nothing, a field's edit included: the app says what holds it (setHold()). JUCE workaround W21 (docs/juce-workarounds.md).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class TextFieldRelease : private juce::MouseListener,
                         private juce::FocusChangeListener
{
public:
    TextFieldRelease(); // hears every press and every move of the keys in the app, until it goes
    ~TextFieldRelease() override;

    // Whether a modal component is the window's hold on its input, under which a press lets no field go (the app's InputHold);
    // none, where nothing holds it.
    void setHold (std::function<bool (const juce::Component*)> isHoldToUse) { isHold = std::move (isHoldToUse); }

private:
    std::function<bool (const juce::Component*)> isHold;
    juce::Component::SafePointer<juce::TextEditor> field; // the field that has the keys, or had them last

    void mouseDown (const juce::MouseEvent&) override;
    void globalFocusChanged (juce::Component* focused) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TextFieldRelease)
};

// Takes a field's selection away, leaving its caret where it was, as a field shows once the keys have gone.
void clearSelection (juce::TextEditor&);
} // namespace phazite::ui
