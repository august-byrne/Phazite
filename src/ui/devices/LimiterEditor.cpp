// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LimiterEditor.h"
#include "devices/dsp/Math.h"
#include "devices/dynamics/Limiter.h"
#include "text/Text.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-devices.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Limiter;

    constexpr float historyLowest = -48.0f, historyReduction = 24.0f;
    constexpr float silence = -120.0f; // decibels, as devices::dsp::gainToDecibels() gives it

    const auto labelHeight = juce::roundToInt (TextSize::small) + Space::xs;
} // namespace

LimiterDisplay::LimiterDisplay (ParameterHandle c)
    : ceiling (std::move (c)),
      history (words::limiterEditor::texts::limiterHistory, historyLowest, historyReduction),
      inputMeter (words::limiterEditor::meters::input, -48.0f, 0.0f, ValueMeter::Fill::fromBottom),
      reductionMeter (words::limiterEditor::meters::gainReduction, 0.0f, 24.0f, ValueMeter::Fill::fromTop),
      outputMeter (words::limiterEditor::meters::output, -48.0f, 0.0f, ValueMeter::Fill::fromBottom)
{
    setTitle (words::limiterEditor::titles::limiter);
    history.setLine (&ceiling, words::limiterEditor::texts::ceiling, LevelHistoryView::LineKind::ceiling);
    addAndMakeVisible (history);

    // Short names under the meters, whose titles say them in full.
    const std::pair<ValueMeter*, text::Text> meters[] = { { &inputMeter, words::limiterEditor::texts::in },
                                                          { &reductionMeter, words::limiterEditor::texts::gr },
                                                          { &outputMeter, words::limiterEditor::texts::out } };

    for (const auto& [meter, name] : meters)
    {
        addAndMakeVisible (meter);
        auto* label = meterNames.add (new juce::Label ({}, name));
        label->setJustificationType (juce::Justification::centred);
        label->setFont (juce::FontOptions (TextSize::small));
        addAndMakeVisible (label);
    }
}

void LimiterDisplay::show (float input, float reduction, float output)
{
    inputMeter.update (input);
    reductionMeter.update (reduction);
    outputMeter.update (output);

    const auto mark = ceiling.isValid() ? std::optional<float> (ceiling.getValue()) : std::nullopt;
    inputMeter.setMark (mark);
    outputMeter.setMark (mark);
}

int LimiterDisplay::getMetersWidth()
{
    return 3 * (GraphTint::meterWidth + Space::s);
}

void LimiterDisplay::resized()
{
    auto area = getLocalBounds();
    auto meters = area.removeFromRight (getMetersWidth());
    area.removeFromRight (Space::xs);
    history.setBounds (area);

    ValueMeter* const shown[] = { &inputMeter, &reductionMeter, &outputMeter };

    for (int i = 0; i < 3; ++i)
    {
        auto column = meters.removeFromLeft (GraphTint::meterWidth + Space::s);
        meterNames[i]->setBounds (column.removeFromBottom (labelHeight));
        shown[i]->setBounds (column.withSizeKeepingCentre (GraphTint::meterWidth, column.getHeight()));
    }
}

//==============================================================================
LimiterEditor::LimiterEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    auto& shown = keep (std::make_unique<LimiterDisplay> (getParameterOf (device, Limiter::ceiling)));
    display = &shown;

    // The meters' first readings would show what played before the editor opened; the trail is listened to from now on.
    shownAgain();
    refresh();

    const auto gain = makeControlsPart (words::limiterEditor::texts::gain, { Limiter::gain }, 1, ParameterControls::Size::large);
    const auto limit = makeControlsPart (words::limiterEditor::texts::limit, { Limiter::release, Limiter::ceiling }, 2);
    const DeviceLayout::Part historyPart { .title = words::limiterEditor::texts::history,
                                           .content = &shown,
                                           .width = 280 + LimiterDisplay::getMetersWidth(),
                                           .height = 200,
                                           .minimumHeight = 96,
                                           .grows = true,
                                           .minimumWidth = GraphTint::minimumWidth + LimiterDisplay::getMetersWidth() };
    setParts ({ { historyPart }, { gain, limit } });
}

LimiterEditor::~LimiterEditor()
{
    if (auto* limiter = device.getProcessor<Limiter>())
        limiter->getTrail().setListening (false);
}

void LimiterEditor::shownAgain()
{
    // What played while nobody looked isn't shown: the meters start from now, the history from its next reading.
    if (auto* limiter = device.getProcessor<Limiter>())
    {
        limiter->getInputMeter().take();
        limiter->getReductionMeter().take();
        limiter->getOutputMeter().take();
        limiter->getTrail().drain();
    }

    display->clear();
}

void LimiterEditor::refresh()
{
    // The meters the loudest since the last refresh; the history the trail's readings since then, a reading every half
    // millisecond, as the compressor's history takes them.
    auto* limiter = device.getProcessor<Limiter>();

    if (limiter != nullptr)
        display->show (limiter->getInputMeter().take(), limiter->getReductionMeter().take(), limiter->getOutputMeter().take());

    const auto toDecibels = [] (float amplitude) { return devices::dsp::gainToDecibels (amplitude); }; // silence at -120 dB
    trailReader.push (limiter != nullptr ? &limiter->getTrail() : nullptr, display->getHistory(), juce::Time::getMillisecondCounterHiRes(),
                      device.getSongTime(), { silence, silence, 0.0f },
                      [&toDecibels] (const devices::LevelReading& reading) -> LevelHistoryView::Levels
                      { return { toDecibels (reading.input), toDecibels (reading.output), reading.down }; });
}
} // namespace phazite::ui
