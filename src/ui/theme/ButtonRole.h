// SPDX-License-Identifier: AGPL-3.0-or-later
// What a click on a button changes, and what it does, marked on the button where its class doesn't say, which ui::LookAndFeel
// and the materials (ui/theme/Materials.h) draw it by.
//
// Its role, where a juce::TextButton is drawn as something else than a button: a tab changes what you see (paintTab()); an
// option of a choice changes a value (paintChoiceOption(), its group painting the frame round all of them: paintChoiceFrame());
// any other button is drawn as buttons are.
//
// Its intent, which every button in the window declares where it is made, or its class in its constructor where the class
// means one (a switch, a menu button with a chevron, an add button): what a click does, which a look shows by the key it
// draws (Materials.h: drawKey()). Classic draws every intent alike. A tab needs none (it shows a view); a choice's option is a
// pick by its role.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
enum class ButtonRole
{
    neither,
    tab,         // shows one of several things, all of them there at once: a band's controls, a part of a list
    choiceOption // picks one value of several, in a group that paints their frame
};

enum class ButtonIntent
{
    act,    // does something once: Save, Undo, Play from the start, Apply
    toggle, // switches something on or off: Snap, Loop, a track's mute, a device's power
    pick,   // chooses one of several: a tool, an option of a choice, a page of a list
    open,   // opens a menu, a picker, a list or a window: a preset's menu, a plug-in's window, the More button
    add     // puts a new thing in: Add Track, a new automation lane, a new send
};

namespace detail
{
    inline const juce::Identifier& getButtonRoleProperty()
    {
        static const juce::Identifier property ("phaziteButtonRole");
        return property;
    }

    inline const juce::Identifier& getButtonIntentProperty()
    {
        static const juce::Identifier property ("phaziteButtonIntent");
        return property;
    }
} // namespace detail

inline void setButtonRole (juce::Button& button, ButtonRole role)
{
    button.getProperties().set (detail::getButtonRoleProperty(), (int) role);
    button.repaint();
}

inline ButtonRole getButtonRole (const juce::Button& button)
{
    const auto role = (int) button.getProperties()[detail::getButtonRoleProperty()];
    return role == (int) ButtonRole::tab || role == (int) ButtonRole::choiceOption ? (ButtonRole) role : ButtonRole::neither;
}

// Declares what a click on the button does. Kept on the button's properties, so it costs nothing to draw by.
inline void setButtonIntent (juce::Button& button, ButtonIntent intent)
{
    auto& properties = button.getProperties();
    const juce::var stored ((int) intent + 1);

    if (properties[detail::getButtonIntentProperty()] != stored)
    {
        properties.set (detail::getButtonIntentProperty(), stored);
        button.repaint();
    }
}

// What a click on the button does: its intent as declared, a pick for a choice's option; nothing for a tab, nor for a button
// that declared none (which the test of every button in the window refuses: tests/ButtonIntentTests.cpp).
inline std::optional<ButtonIntent> getButtonIntent (const juce::Button& button)
{
    if (getButtonRole (button) == ButtonRole::choiceOption)
        return ButtonIntent::pick;

    const auto stored = (int) button.getProperties()[detail::getButtonIntentProperty()] - 1;

    if (stored >= (int) ButtonIntent::act && stored <= (int) ButtonIntent::add)
        return (ButtonIntent) stored;

    return std::nullopt;
}

// Several buttons of one intent in one call, as a view makes several of a kind.
inline void setButtonIntents (std::initializer_list<juce::Button*> buttons, ButtonIntent intent)
{
    for (auto* button : buttons)
        setButtonIntent (*button, intent);
}

// The walk of every button in a component, hidden ones included, for one that declares neither an intent nor a tab's
// role: each found is added to found by its path, the titles of the components it is in from the component given
// (else their names, as a text button's is its text, else their classes) after path, joined by " > ", and its class.
// A juce::TabBarButton is a tab by its class. JUCE's own buttons inside its controls (a scroll bar's arrows, a slider's
// buttons, a combo box's, a tab bar's button for the tabs it has no room for, a document window's title buttons), which
// Phazite neither makes nor draws as keys, are left out by the control they are in. The tests walk the window with it
// (tests/ButtonIntentWalk.h), the gallery's smoke test its pages (src/gallery/Gallery.cpp).
void findButtonsWithoutIntent (juce::Component&, const juce::String& path, juce::StringArray& found);
} // namespace phazite::ui
