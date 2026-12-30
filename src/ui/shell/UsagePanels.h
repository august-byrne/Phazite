// SPDX-License-Identifier: AGPL-3.0-or-later
// What the user sees of the usage numbers (services/UsageNumbers.h; docs/design/privacy-licences.md): the welcome window's page
// that asks whether Phazite may send them, and the window that shows what it sent last, word for word. Both have a button that
// opens the page with everyone's totals.
#pragma once

#include "services/UsageNumbers.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
//==============================================================================
// The question, with two buttons that look alike and neither of them chosen, so that a no is as easy as a yes. Nothing is
// sent before a yes; without an answer it stays at no.
class UsagePage final : public juce::Component
{
public:
    explicit UsagePage (UsageNumbers&);

    bool isAnswered() const { return state.getText().isNotEmpty(); } // now or before, which it says
    std::function<void()> onAnswer;                                  // either
    std::function<void (const juce::String&)> openPage;              // in the browser, unless replaced (tests)

    void visibilityChanged() override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests: its buttons, and what it says of the answer.
    juce::TextButton& getSendButton() noexcept { return send; }
    juce::TextButton& getDontSendButton() noexcept { return dontSend; }
    juce::TextButton& getTotalsButton() noexcept { return totals; }
    juce::String getState() const { return state.getText(); }

private:
    UsageNumbers& numbers;
    juce::Label title, about, state, later;
    juce::TextButton send, dontSend, totals;

    void showState();

    JUCE_DECLARE_NON_COPYABLE (UsagePage)
};

//==============================================================================
class SentUsagePanel final : public juce::Component
{
public:
    explicit SentUsagePanel (const UsageNumbers&);

    static constexpr int width = 480, height = 520;

    std::function<void (const juce::String&)> openPage; // in the browser, unless replaced (tests)

    void paint (juce::Graphics&) override;
    void resized() override;

    // For tests: what it says of the text, and the text.
    juce::String getAbout() const { return about.getText(); }
    juce::String getText() const { return text.getText(); }
    juce::TextButton& getTotalsButton() noexcept { return totals; }
    juce::TextButton& getCloseButton() noexcept { return closeButton; }

private:
    juce::Label title, about;
    juce::TextEditor text;
    juce::TextButton totals, closeButton;

    JUCE_DECLARE_NON_COPYABLE (SentUsagePanel)
};
} // namespace phazite::ui
