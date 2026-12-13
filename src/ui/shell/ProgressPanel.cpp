// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ProgressPanel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int buttonWidth = 96; // as the export window's
} // namespace

ProgressPanel::ProgressPanel (std::unique_ptr<ProgressItem> toShow)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 10.0),
      item (std::move (toShow)),
      cancelButton (buttons::cancel)
{
    setTitle (item != nullptr ? item->getTitle() : juce::String());
    title.setText (words::progressPanel::working (item != nullptr ? item->getTitle() : juce::String (words::progressPanel::rendering)),
                   juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    progressBar.setTitle (words::progressPanel::titles::progress);
    setButtonIntent (cancelButton, ButtonIntent::act);
    cancelButton.setTooltip (words::progressPanel::tooltips::stopsItLeavingThe);
    cancelButton.onClick = [this] { cancel(); };

    for (auto* c : std::initializer_list<juce::Component*> { &title, &progressBar, &cancelButton })
        addAndMakeVisible (c);

    // A second way out, where it has one (a command's wait for the plug-ins' states: Go On Without Them, its Cancel then
    // dropping the command); and Escape is Cancel.
    if (const auto name = item != nullptr ? item->getGoOnName() : juce::String(); name.isNotEmpty())
    {
        setButtonIntent (goOnButton, ButtonIntent::act);
        goOnButton.setButtonText (name);
        goOnButton.setTooltip (words::progressPanel::tooltips::goesOnWithThe);
        goOnButton.onClick = [this] { goOn(); };
        addAndMakeVisible (goOnButton);
        cancelButton.setTooltip (words::progressPanel::tooltips::dropsWhatWaitsChanging);
    }

    setWantsKeyboardFocus (true);

    setSize (width, height);
}

ProgressPanel::~ProgressPanel()
{
    item = nullptr; // cancels what is still going
}

void ProgressPanel::cancel()
{
    if (item != nullptr)
        item->cancel();

    item = nullptr;
    const auto cancelled = onCancelled; // this goes with its window

    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0); // which deletes it

    if (cancelled != nullptr)
        cancelled();
}

void ProgressPanel::goOn()
{
    // What it does first, then the window goes as Cancel's does, what it showed finished.
    if (item != nullptr)
        item->goOn();

    cancel();
}

bool ProgressPanel::keyPressed (const juce::KeyPress& key)
{
    const auto isHold = item != nullptr && item->isHold();

    // Escape is Cancel for a wait with a second way out, and for a hold; a hold passes on the keys that run while a mouse
    // button is down (play and stop), which change nothing it waits for, and uses up the rest.
    if (key == juce::KeyPress::escapeKey && (isHold || goOnButton.getButtonText().isNotEmpty()))
    {
        cancel();
        return true;
    }

    if (isHold)
    {
        if (onHeldKey != nullptr)
            onHeldKey (key);

        return true;
    }

    return false;
}

bool ProgressPanel::keyStateChanged (bool isKeyDown)
{
    // A hold's: what runs its keys hears them let go, so that Space pressed again stops what it started (InputHold.h).
    if (item == nullptr || ! item->isHold())
        return false;

    if (onHeldKeyState != nullptr)
        onHeldKeyState (isKeyDown);

    return true;
}

void ProgressPanel::tick()
{
    if (item == nullptr)
        return;

    progress = item->getProgress();

    // A plug-in it has waited for as long as a hang takes live, named on the bar (known bug 42): Cancel is the user's.
    showWait (progressBar, shownWait, item->getWait());
}

void ProgressPanel::showWait (juce::ProgressBar& bar, juce::String& shown, const std::optional<RenderWait>& wait)
{
    const auto text = wait.has_value() ? juce::String (words::progressPanel::waiting (wait->plugin, units::seconds ((int) wait->seconds)))
                                       : juce::String();

    if (text == shown)
        return;

    shown = text;

    // The percentage again once the wait is over (JUCE's bar shows no percentage from the time it is given a text).
    if (text.isEmpty())
        bar.setPercentageDisplay (true);
    else
        bar.setTextToDisplay (text);
}

void ProgressPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void ProgressPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    title.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::m);
    progressBar.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::m);
    auto buttons = area.removeFromTop (controlHeight);
    cancelButton.setBounds (buttons.removeFromRight (buttonWidth));
    buttons.removeFromRight (Space::m);
    goOnButton.setBounds (buttons.removeFromRight (2 * buttonWidth));
}
} // namespace phazite::ui
