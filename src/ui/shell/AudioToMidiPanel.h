// SPDX-License-Identifier: AGPL-3.0-or-later
// Convert to MIDI's window, before Phazite listens to the clip (services/AudioToMidi.h): how readily it hears a note, the
// shortest note it keeps, and whether it writes pitch bends. Convert goes on; what was chosen is kept for the next time.
#pragma once

#include "services/AudioToMidi.h"
#include "ui/components/Controls.h"
#include "ui/components/WrappedLabel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class AudioToMidiPanel : public juce::Component
{
public:
    // The clip's name, what the controls show at first, and what Convert does with what they show then, once the window goes.
    AudioToMidiPanel (const juce::String& clip, const AudioToMidiOptions&, std::function<void (const AudioToMidiOptions&)> convert);

    static constexpr int width = 460, height = 300;

    AudioToMidiOptions getOptions() const; // as the controls show them

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    bool keyPressed (const juce::KeyPress&) override; // Enter: Convert

    // For tests.
    ValueSlider& getSensitivitySlider() noexcept { return sensitivity; }
    NumberField& getShortestField() noexcept { return shortest; }
    juce::ToggleButton& getBendsButton() noexcept { return bends; }
    juce::TextButton& getConvertButton() noexcept { return convertButton; }
    juce::TextButton& getCancelButton() noexcept { return cancelButton; }

private:
    const std::function<void (const AudioToMidiOptions&)> convert;
    juce::Label sensitivityLabel, shortestLabel;
    WrappedLabel about, sensitivityHint, bendsHint;
    ValueSlider sensitivity;
    NumberField shortest;
    juce::ToggleButton bends;
    juce::TextButton cancelButton, convertButton;

    void convertClicked();
    void close();

    JUCE_DECLARE_NON_COPYABLE (AudioToMidiPanel)
};
} // namespace phazite::ui
