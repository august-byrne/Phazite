// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StepButton.h"
#include "ui/theme/ButtonRole.h"

namespace phazite::ui
{
StepButton::StepButton (const juce::String& title, Direction direction, const juce::String& tooltip)
    : IconButton (title, direction == Direction::forward ? Icon::stepForward : Icon::stepBack)
{
    setQuiet (true);
    setButtonIntent (*this, ButtonIntent::act);
    setTooltip (tooltip);
}

bool StepButton::keyPressed (const juce::KeyPress& key)
{
    if (key.isKeyCode (juce::KeyPress::spaceKey) && isEnabled())
    {
        triggerClick();
        return true;
    }

    return IconButton::keyPressed (key);
}
} // namespace phazite::ui
