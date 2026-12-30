// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UsagePanels.h"
#include "SettingsPanel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

#include <algorithm>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    constexpr int askedHeight = 112; // what is asked, five lines
    constexpr int laterHeight = 40;  // two lines

    void openInBrowser (const juce::String& address)
    {
        juce::URL (address).launchInDefaultBrowser();
    }

    void setUpTotals (juce::TextButton& button, const juce::String& address, const std::function<void (const juce::String&)>& openPage)
    {
        button.setButtonText (words::usage::totals);
        button.setTooltip (words::usage::totalsTip);
        setButtonIntent (button, ButtonIntent::open);
        button.onClick = [address, &openPage] { openPage (address); };
    }

    int getWidthOf (juce::TextButton& button)
    {
        return button.getBestWidthForHeight (controlHeight);
    }
} // namespace

//==============================================================================
UsagePage::UsagePage (UsageNumbers& n)
    : openPage (&openInBrowser),
      numbers (n),
      send (words::usage::ask::send),
      dontSend (words::shared::dontSend)
{
    setTitle (words::usage::ask::title);
    title.setText (words::usage::ask::title, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::title, juce::Font::bold));
    about.setText (words::usage::ask::what, juce::dontSendNotification);
    later.setText (words::usage::ask::later (getGroupName (SettingsGroup::privacy)), juce::dontSendNotification);

    for (auto* label : { &about, &later })
        label->setJustificationType (juce::Justification::topLeft);

    for (auto* button : { &send, &dontSend })
    {
        setButtonIntent (*button, ButtonIntent::act);
        button->onClick = [this, agrees = button == &send]
        {
            numbers.answer (agrees);
            showState();

            if (onAnswer != nullptr)
                onAnswer();
        };
    }

    setUpTotals (totals, numbers.getTotalsAddress(), openPage);

    for (auto* c : std::initializer_list<juce::Component*> { &title, &about, &send, &dontSend, &state, &later, &totals })
        addAndMakeVisible (c);

    lookAndFeelChanged();

    if (numbers.wasAsked())
        showState();
}

void UsagePage::showState()
{
    state.setText (numbers.isOn() ? words::usage::ask::isOn : words::usage::ask::isOff, juce::dontSendNotification);
}

void UsagePage::visibilityChanged()
{
    if (isVisible())
        numbers.setAsked();
}

void UsagePage::lookAndFeelChanged()
{
    for (auto* label : { &about, &later })
        setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);
}

void UsagePage::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (controlHeight));
    about.setBounds (area.removeFromTop (askedHeight));
    area.removeFromTop (Space::m);

    // As wide as each other, so that neither looks like the one to take.
    auto row = area.removeFromTop (controlHeight);
    const auto width = std::max (getWidthOf (send), getWidthOf (dontSend));
    send.setBounds (row.removeFromLeft (width));
    row.removeFromLeft (Space::s);
    dontSend.setBounds (row.removeFromLeft (width));
    row.removeFromLeft (Space::m);
    state.setBounds (row);

    area.removeFromTop (Space::l);
    later.setBounds (area.removeFromTop (laterHeight));
    area.removeFromTop (Space::s);
    totals.setBounds (area.removeFromTop (controlHeight).removeFromLeft (getWidthOf (totals)));
}

//==============================================================================
SentUsagePanel::SentUsagePanel (const UsageNumbers& numbers)
    : openPage (&openInBrowser),
      closeButton (buttons::close)
{
    setTitle (words::usage::sent::title);
    title.setText (words::usage::sent::title, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));

    const auto last = numbers.getLastSent();
    about.setText (last.isNotEmpty() ? words::usage::sent::last
                   : numbers.isOn()  ? words::usage::sent::notYet
                                     : words::usage::sent::never,
                   juce::dontSendNotification);
    about.setJustificationType (juce::Justification::topLeft);

    text.setTitle (words::usage::sent::text);
    text.setReadOnly (true);
    text.setMultiLine (true, true);
    text.setScrollbarsShown (true);
    text.setCaretVisible (false);
    text.setFont (juce::FontOptions (TextSize::body));
    text.setText (last.isEmpty() && numbers.isOn() ? numbers.getToday() : last, false);

    setUpTotals (totals, numbers.getTotalsAddress(), openPage);
    setButtonIntent (closeButton, ButtonIntent::act);
    closeButton.onClick = [this]
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0); // which deletes it
    };

    for (auto* c : std::initializer_list<juce::Component*> { &title, &about, &text, &totals, &closeButton })
        addAndMakeVisible (c);

    text.setVisible (text.getText().isNotEmpty());
    setSize (width, height);
}

void SentUsagePanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void SentUsagePanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    title.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);
    about.setBounds (area.removeFromTop (laterHeight));
    area.removeFromTop (Space::s);
    auto footer = area.removeFromBottom (controlHeight);
    area.removeFromBottom (Space::m);
    totals.setBounds (footer.removeFromLeft (getWidthOf (totals)));
    closeButton.setBounds (footer.removeFromRight (getWidthOf (closeButton)));
    text.setBounds (area);
}
} // namespace phazite::ui
