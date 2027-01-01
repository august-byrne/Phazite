// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioToMidiPanel.h"
#include "services/Settings.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>
#include <PhaziteText/units.h>

#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int labelWidth = 128, sliderWidth = 200, fieldWidth = 96, buttonWidth = 96;
} // namespace

AudioToMidiPanel::AudioToMidiPanel (const juce::String& clip, const AudioToMidiOptions& options,
                                    std::function<void (const AudioToMidiOptions&)> onConvert)
    : convert (std::move (onConvert)),
      sensitivity (juce::Slider::LinearHorizontal, words::audioToMidiPanel::sensitivity, Settings::audioToMidiSensitivity.defaultValue),
      shortest (words::audioToMidiPanel::shortest, Settings::audioToMidiShortest.range.least, Settings::audioToMidiShortest.range.greatest,
                1.0, Settings::audioToMidiShortest.defaultValue),
      bends (words::audioToMidiPanel::bends),
      cancelButton (buttons::cancel),
      convertButton (words::audioToMidiPanel::convert)
{
    setTitle (words::audioToMidiPanel::title);
    about.setText (words::audioToMidiPanel::about (clip), juce::dontSendNotification);
    sensitivityLabel.setText (words::audioToMidiPanel::sensitivity, juce::dontSendNotification);
    sensitivityHint.setText (words::audioToMidiPanel::sensitivityHint, juce::dontSendNotification);
    shortestLabel.setText (words::audioToMidiPanel::shortest, juce::dontSendNotification);
    bendsHint.setText (words::audioToMidiPanel::bendsHint, juce::dontSendNotification);

    for (auto* label : { &sensitivityHint, &bendsHint })
        label->setFont (juce::FontOptions (TextSize::small));

    sensitivity.setRange (Settings::audioToMidiSensitivity.range.least, Settings::audioToMidiSensitivity.range.greatest, 1.0);
    sensitivity.textFromValueFunction = [] (double value) -> juce::String { return units::percent (juce::roundToInt (value)); };
    sensitivity.setValue (options.sensitivity, juce::dontSendNotification);
    sensitivity.updateText();
    sensitivity.setDescription (words::audioToMidiPanel::sensitivityHint);

    shortest.textFromValueFunction = [] (double value) -> juce::String { return units::milliseconds (juce::roundToInt (value)); };
    shortest.setValue (options.shortestMilliseconds, juce::dontSendNotification);
    shortest.updateText();

    setButtonIntent (bends, ButtonIntent::toggle);
    bends.setToggleState (options.bends, juce::dontSendNotification);
    bends.setDescription (words::audioToMidiPanel::bendsHint);

    setButtonIntent (cancelButton, ButtonIntent::act);
    cancelButton.onClick = [this] { close(); };
    setButtonIntent (convertButton, ButtonIntent::act);
    convertButton.onClick = [this] { convertClicked(); };

    for (auto* component :
         std::initializer_list<juce::Component*> { &about, &sensitivityLabel, &sensitivity, &sensitivityHint, &shortestLabel, &shortest,
                                                   &bends, &bendsHint, &cancelButton, &convertButton })
        addAndMakeVisible (component);

    lookAndFeelChanged();
    setWantsKeyboardFocus (true); // Enter converts, until a control takes the keys
    setSize (width, height);
}

AudioToMidiOptions AudioToMidiPanel::getOptions() const
{
    return { .sensitivity = sensitivity.getValue(), .shortestMilliseconds = shortest.getValue(), .bends = bends.getToggleState() };
}

bool AudioToMidiPanel::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress (juce::KeyPress::returnKey))
        return false;

    convertClicked();
    return true;
}

void AudioToMidiPanel::convertClicked()
{
    const auto chosen = getOptions();
    const auto goOn = convert; // the window's going may take this with it
    close();

    if (goOn != nullptr)
        goOn (chosen);
}

void AudioToMidiPanel::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0); // which deletes it
}

void AudioToMidiPanel::lookAndFeelChanged()
{
    setThemeColour (sensitivityHint, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (bendsHint, juce::Label::textColourId, &Palette::textMuted);
    setPrimary (convertButton, true);
}

void AudioToMidiPanel::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void AudioToMidiPanel::resized()
{
    auto area = getLocalBounds().reduced (Space::xl);
    auto footer = area.removeFromBottom (controlHeight);
    about.setBounds (area.removeFromTop (about.getHeightFor (area.getWidth())));
    area.removeFromTop (Space::l);

    // The names on the left, the controls in a column beside them, each hint under its control.
    const auto takeRow = [&area]
    {
        auto row = area.removeFromTop (controlHeight);
        area.removeFromTop (Space::xs);
        return row;
    };
    const auto placeHint = [&area] (WrappedLabel& hint)
    {
        const auto column = area.withTrimmedLeft (labelWidth);
        hint.setBounds (column.withHeight (hint.getHeightFor (column.getWidth())));
        area.setTop (hint.getBottom() + Space::m);
    };

    auto row = takeRow();
    sensitivityLabel.setBounds (row.removeFromLeft (labelWidth));
    sensitivity.setBounds (row.removeFromLeft (sliderWidth));
    placeHint (sensitivityHint);

    row = takeRow();
    shortestLabel.setBounds (row.removeFromLeft (labelWidth));
    shortest.setBounds (row.removeFromLeft (fieldWidth));
    area.removeFromTop (Space::m);

    bends.setBounds (takeRow().withTrimmedLeft (labelWidth));
    placeHint (bendsHint);

    convertButton.setBounds (footer.removeFromRight (buttonWidth));
    footer.removeFromRight (Space::s);
    cancelButton.setBounds (footer.removeFromRight (buttonWidth));
}
} // namespace phazite::ui
