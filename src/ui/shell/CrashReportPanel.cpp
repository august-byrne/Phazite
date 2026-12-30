// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CrashReportPanel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

namespace
{
    constexpr int aboutHeight = 40; // two lines
}

CrashReportPanel::CrashReportPanel (const juce::String& report)
    : send (words::crashReport::send),
      dontSend (words::shared::dontSend)
{
    setTitle (words::crashReport::title);
    title.setText (words::crashReport::title, juce::dontSendNotification);
    title.setFont (juce::FontOptions (TextSize::heading, juce::Font::bold));
    about.setText (words::crashReport::about, juce::dontSendNotification);
    about.setJustificationType (juce::Justification::topLeft);
    about.setMinimumHorizontalScale (1.0f); // onto another line rather than squeezed

    text.setTitle (words::crashReport::report);
    text.setReadOnly (true);
    text.setMultiLine (true, true);
    text.setScrollbarsShown (true);
    text.setCaretVisible (false);
    text.setFont (juce::FontOptions (TextSize::body));
    text.setText (report, false);

    for (auto* button : { &send, &dontSend })
    {
        setButtonIntent (*button, ButtonIntent::act);
        button->onClick = [this, sends = button == &send]
        {
            answer (sends);

            if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
                window->exitModalState (0); // which deletes it
        };
    }

    for (auto* c : std::initializer_list<juce::Component*> { &title, &about, &text, &send, &dontSend })
        addAndMakeVisible (c);

    setSize (width, height);
}

CrashReportPanel::~CrashReportPanel()
{
    answer (false);
}

void CrashReportPanel::answer (bool sends)
{
    if (const auto tell = std::exchange (onAnswer, nullptr))
        tell (sends);
}

void CrashReportPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void CrashReportPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    title.setBounds (area.removeFromTop (controlHeight));
    area.removeFromTop (Space::s);
    about.setBounds (area.removeFromTop (aboutHeight));
    area.removeFromTop (Space::s);

    // As wide as each other, so that neither looks like the one to take. Nor does a key meant for the song take one: the
    // window itself has the keyboard as it opens.
    auto footer = area.removeFromBottom (controlHeight);
    area.removeFromBottom (Space::m);
    const auto best = [] (juce::TextButton& button) { return button.getBestWidthForHeight (controlHeight); };
    const auto each = std::max (best (send), best (dontSend));
    dontSend.setBounds (footer.removeFromRight (each));
    footer.removeFromRight (Space::s);
    send.setBounds (footer.removeFromRight (each));
    text.setBounds (area);
}
} // namespace phazite::ui
