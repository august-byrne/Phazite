// SPDX-License-Identifier: AGPL-3.0-or-later
// The walk of every button in a component, hidden ones included, for one that says neither what it is for (its intent,
// ui::ButtonIntent) nor that it is a tab or a choice's option (ui::ButtonRole): the looks draw a button's key by its intent
// (ui/theme/Materials.h), so a button without one would be drawn as nothing in particular. tests/ButtonIntentTests.cpp walks
// the window, each view and every device editor; each test of a card or a dialog walks its own.
#pragma once

#include "TestHelpers.h"
#include "ui/theme/ButtonRole.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <typeinfo>

#if defined(__GNUG__)
 #include <cstdlib>
 #include <cxxabi.h>
#endif

namespace phazite::test
{
// A component's class, as it is written: GCC and Clang give typeid's name mangled, MSVC as written.
inline juce::String getComponentClassName (const juce::Component& c)
{
    const char* name = typeid (c).name();

#if defined(__GNUG__)
    int status = 0;

    if (char* written = abi::__cxa_demangle (name, nullptr, nullptr, &status); written != nullptr)
    {
        const juce::String result (written);
        std::free (written);
        return result;
    }
#endif

    return name;
}

// JUCE's own buttons inside its controls, which Phazite neither makes nor draws as keys: a scroll bar's arrows, a slider's
// increment buttons, a tab bar's button for the tabs it has no room for, a document window's title buttons. They are left
// out by the component they are in.
inline bool holdsOnlyJuceButtons (const juce::Component& c)
{
    return dynamic_cast<const juce::ScrollBar*> (&c) != nullptr || dynamic_cast<const juce::Slider*> (&c) != nullptr
           || dynamic_cast<const juce::ComboBox*> (&c) != nullptr || dynamic_cast<const juce::DocumentWindow*> (&c) != nullptr;
}

// The paths of the buttons in the component, shown or hidden, that declare neither an intent nor a tab's role, each by the
// titles (else the classes) of the components it is in. A juce::TabBarButton is a tab by its class.
inline void findButtonsWithoutIntent (juce::Component& c, const juce::String& path, juce::StringArray& found)
{
    const auto here = path + " > " + (c.getTitle().isNotEmpty() ? c.getTitle() : getComponentClassName (c));

    if (auto* button = dynamic_cast<juce::Button*> (&c))
    {
        const auto isTab = dynamic_cast<juce::TabBarButton*> (button) != nullptr || ui::getButtonRole (*button) == ui::ButtonRole::tab;
        const auto isTabBarsOwn = dynamic_cast<juce::TabbedButtonBar*> (c.getParentComponent()) != nullptr;

        if (! isTab && ! isTabBarsOwn && ! ui::getButtonIntent (*button).has_value())
            found.addIfNotAlreadyThere (here + " (" + getComponentClassName (c) + ")");
    }

    if (holdsOnlyJuceButtons (c))
        return;

    for (auto* child : c.getChildren())
        findButtonsWithoutIntent (*child, here, found);
}

// Checks (CHECK) that every button in the component declares an intent or a tab's role, naming each that doesn't.
inline void checkButtonIntents (juce::Component& c, const juce::String& where)
{
    juce::StringArray found;
    findButtonsWithoutIntent (c, where, found);
    INFO ("Buttons that declare no intent (ui::setButtonIntent()):\n" << found.joinIntoString ("\n").toStdString());
    CHECK (found.isEmpty());
}
} // namespace phazite::test
