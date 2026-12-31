// SPDX-License-Identifier: AGPL-3.0-or-later
// The question after a crash (services/CrashReports.h; docs/design/privacy-licences.md): the report, to read before it goes,
// and two buttons that look alike, to send it or not.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class CrashReportPanel final : public juce::Component
{
public:
    explicit CrashReportPanel (const juce::String& report);
    ~CrashReportPanel() override; // closed without an answer, which is a no

    static constexpr int width = 480, height = 440;

    std::function<void (bool send)> onAnswer; // called once

    void paint (juce::Graphics&) override;
    void resized() override;

    // For tests: what there is to read, and its buttons.
    juce::String getText() const { return text.getText(); }
    juce::TextButton& getSendButton() noexcept { return send; }
    juce::TextButton& getDontSendButton() noexcept { return dontSend; }

private:
    juce::Label title, about;
    juce::TextEditor text;
    juce::TextButton send, dontSend;

    void answer (bool sends);

    JUCE_DECLARE_NON_COPYABLE (CrashReportPanel)
};
} // namespace phazite::ui
