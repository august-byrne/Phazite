// SPDX-License-Identifier: AGPL-3.0-or-later
// What a click on a juce::TextButton changes, where its class doesn't say, which ui::LookAndFeel draws it by: what a click
// changes says how its control looks. A tab changes what you see (paintTab()); an option of a choice changes a value
// (paintChoiceOption(), its group painting the frame round all of them: paintChoiceFrame()); any other button is drawn as
// buttons are.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
enum class ButtonRole
{
    neither,
    tab,         // shows one of several things, all of them there at once: a band's controls, a part of a list
    choiceOption // picks one value of several, in a group that paints their frame
};

namespace detail
{
    inline const juce::Identifier& getButtonRoleProperty()
    {
        static const juce::Identifier property ("phaziteButtonRole");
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
} // namespace phazite::ui
