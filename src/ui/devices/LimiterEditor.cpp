// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LimiterEditor.h"
#include "devices/core/Clock.h"
#include "devices/dsp/Math.h"
#include "devices/dynamics/Limiter.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/ValueText.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <climits>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Limiter;

    constexpr float historyLowest = -48.0f, historyReduction = 24.0f;
    constexpr float silence = -120.0f;              // decibels, as devices::dsp::gainToDecibels() gives it
    constexpr double peakHoldMilliseconds = 1000.0; // as the mixer's meters hold their peaks
    constexpr float levelFall = 0.5f;               // dB a tick, as the meters beside the peaks fall: 15 dB a second
    constexpr int reductionIndex = 1;               // among the meters

    const auto labelHeight = juce::roundToInt (TextSize::small) + Space::xs;
    constexpr int historyHeight = 200, lowestHistory = 96; // the history's, as it wants it and at its least
    constexpr int stackedMeterHeight = 64;                 // the meters' own height where they are under the history

    juce::Font getSmallFont()
    {
        return juce::Font (juce::FontOptions (TextSize::small));
    }

    // A meter's column: as wide as the widest of the meters' names and of the peaks they may read, with a gap.
    int getColumnWidth()
    {
        auto widest = 0.0f;
        const auto font = getSmallFont();

        for (const auto& text :
             { juce::String (words::limiterEditor::meters::input), juce::String (words::limiterEditor::meters::reduction),
               juce::String (words::limiterEditor::meters::output), formatDecibels (-88.8), formatDecibels (88.8) })
            widest = std::max (widest, juce::GlyphArrangement::getStringWidth (font, text));

        return std::max (GraphTint::meterWidth + Space::s, juce::roundToInt (std::ceil (widest)) + Space::xs);
    }
} // namespace

//==============================================================================
// The meters' peaks, each under its meter's name, which a click or Return resets; a screen reader reads the three.
class LimiterDisplay::Peaks : public juce::Button
{
public:
    explicit Peaks (LimiterDisplay& d)
        : juce::Button (words::limiterEditor::titles::resetPeaks),
          display (d)
    {
        setTitle (words::limiterEditor::titles::resetPeaks);
        setTooltip (words::limiterEditor::tooltips::peaks);
        setMouseClickGrabsKeyboardFocus (false); // a click leaves the keys where they were; Tab reaches it
        setButtonIntent (*this, ButtonIntent::act);
        onClick = [this] { display.resetPeaks(); };
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool) override
    {
        const auto& p = getPalette (*this);
        g.setColour (isMouseOver ? p.text : p.textMuted);
        g.setFont (getSmallFont());
        auto area = getLocalBounds();
        const auto columnWidth = getWidth() / numMeters;

        for (int i = 0; i < numMeters; ++i)
            g.drawText (display.getPeakText (i), area.removeFromLeft (columnWidth), juce::Justification::centred, false);

        if (isDrawnFocused (*this))
        {
            g.setColour (p.focus);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), getShapeCorner (*this, cornerRadius), 1.0f);
        }
    }

private:
    LimiterDisplay& display;
};

//==============================================================================
LimiterDisplay::LimiterDisplay (ParameterHandle c)
    : ceiling (std::move (c)),
      history (words::limiterEditor::texts::limiterHistory, historyLowest, historyReduction),
      inputMeter (words::limiterEditor::meters::input, -48.0f, 0.0f, ValueMeter::Fill::fromBottom),
      reductionMeter (words::limiterEditor::meters::reduction, 0.0f, 24.0f, ValueMeter::Fill::fromTop),
      outputMeter (words::limiterEditor::meters::output, -48.0f, 0.0f, ValueMeter::Fill::fromBottom),
      peaksButton (std::make_unique<Peaks> (*this))
{
    setTitle (words::limiterEditor::titles::limiter);
    history.setLine (&ceiling, words::limiterEditor::texts::ceiling, LevelHistoryView::LineKind::ceiling);
    addAndMakeVisible (history);

    // Each meter named under it in full, as its title for screen readers names it.
    for (auto* meter : { &inputMeter, &reductionMeter, &outputMeter })
    {
        addAndMakeVisible (meter);
        auto* label = meterNames.add (new juce::Label ({}, meter->getTitle()));
        label->setJustificationType (juce::Justification::centred);
        label->setFont (getSmallFont());
        label->setBorderSize ({});
        addAndMakeVisible (label);
    }

    addAndMakeVisible (*peaksButton);
    clear();
}

LimiterDisplay::~LimiterDisplay() = default;

void LimiterDisplay::clear()
{
    history.clear();
    inputMeter.reset();
    reductionMeter.reset();
    outputMeter.reset();

    for (int i = 0; i < numMeters; ++i)
        peaks[(size_t) i] = { .level = getRest (i), .held = getRest (i), .since = 0.0, .shownTenths = INT_MAX }; // drawn again

    resetPeaks();
}

float LimiterDisplay::getRest (int meter) const
{
    return meter == reductionIndex ? 0.0f : silence;
}

int LimiterDisplay::getTenths (int meter) const
{
    const auto shown = meter == reductionIndex ? -peaks[(size_t) meter].held : peaks[(size_t) meter].held;
    return shown <= (float) silenceDb ? INT_MIN : juce::roundToInt (shown * 10.0f);
}

juce::String LimiterDisplay::getPeakText (int meter) const
{
    const auto held = peaks[(size_t) meter].held;
    return formatDecibels (meter == reductionIndex ? -held : held);
}

juce::Button& LimiterDisplay::getPeaksButton() const noexcept
{
    return *peaksButton;
}

void LimiterDisplay::holdPeak (int meter, float reading, double now)
{
    // The level falls as the meter does; the peak holds for a second, unless a higher one comes, then takes the level then.
    auto& peak = peaks[(size_t) meter];
    peak.level = std::max ({ reading, peak.level - levelFall, getRest (meter) });

    if (peak.level > peak.held || now - peak.since > peakHoldMilliseconds)
    {
        peak.held = peak.level;
        peak.since = now;
    }

    // Its number repaints only where it reads otherwise.
    if (const auto tenths = getTenths (meter); tenths != peak.shownTenths)
    {
        peak.shownTenths = tenths;
        peaksChanged();
    }
}

void LimiterDisplay::peaksChanged()
{
    peaksButton->setDescription (
        words::limiterEditor::descriptions::peaks (getPeakText (0), getPeakText (reductionIndex), getPeakText (2)));
    peaksButton->repaint();
}

void LimiterDisplay::resetPeaks()
{
    const auto now = devices::Clock::getMilliseconds();

    for (int i = 0; i < numMeters; ++i)
    {
        auto& peak = peaks[(size_t) i];
        peak.held = peak.level;
        peak.since = now;

        if (const auto tenths = getTenths (i); tenths != peak.shownTenths)
        {
            peak.shownTenths = tenths;
            peaksChanged();
        }
    }
}

void LimiterDisplay::show (float input, float reduction, float output)
{
    inputMeter.update (input);
    reductionMeter.update (reduction);
    outputMeter.update (output);

    const auto now = devices::Clock::getMilliseconds();
    holdPeak (0, input, now);
    holdPeak (reductionIndex, reduction, now);
    holdPeak (2, output, now);

    const auto mark = ceiling.isValid() ? std::optional<float> (ceiling.getValue()) : std::nullopt;
    inputMeter.setMark (mark);
    outputMeter.setMark (mark);
}

int LimiterDisplay::getMetersWidth()
{
    return numMeters * getColumnWidth();
}

bool LimiterDisplay::stacksAt (int width)
{
    return width < getMetersWidth() + Space::xs + GraphTint::minimumWidth;
}

int LimiterDisplay::getStackedMetersHeight()
{
    return stackedMeterHeight + 2 * labelHeight + Space::xs;
}

void LimiterDisplay::resized()
{
    auto area = getLocalBounds();
    const auto stacked = stacksAt (getWidth());
    auto meters = stacked ? area.removeFromBottom (getStackedMetersHeight()) : area.removeFromRight (getMetersWidth());

    if (stacked)
        area.removeFromBottom (Space::xs);
    else
        area.removeFromRight (Space::xs);

    history.setBounds (area);

    // Under the meters, their names, then their peaks.
    meters = meters.withSizeKeepingCentre (std::min (meters.getWidth(), getMetersWidth()), meters.getHeight());
    peaksButton->setBounds (meters.removeFromBottom (labelHeight));
    auto names = meters.removeFromBottom (labelHeight);
    meters.removeFromBottom (Space::xs);
    ValueMeter* const shown[] = { &inputMeter, &reductionMeter, &outputMeter };
    const auto columnWidth = meters.getWidth() / numMeters;

    for (int i = 0; i < numMeters; ++i)
    {
        meterNames[i]->setBounds (names.removeFromLeft (columnWidth));
        const auto column = meters.removeFromLeft (columnWidth);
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

    // The history first, untitled, as its readouts name what it shows, taking the width there is to spare; under it at the
    // right, under the meters, one group with no title: the Gain and the Ceiling, large, and the Release beside them. Under
    // tabs (a third of the dock), the History and the Controls name them.
    auto knobs = makeHeroPart ({ Limiter::gain, Limiter::ceiling }, { Limiter::release }).withName (words::limiterEditor::parts::controls);
    knobs.standsAtEnd = true;
    const DeviceLayout::Part historyPart {
        .title = {},
        .name = words::limiterEditor::parts::history,
        .content = &shown,
        .width = 280 + LimiterDisplay::getMetersWidth(),
        .height = historyHeight,
        .minimumHeight = lowestHistory,
        .grows = true,
        .minimumWidth = GraphTint::minimumWidth + LimiterDisplay::getMetersWidth(),
        .titleSwitch = nullptr,
        .heightsAt =
            [] (int width)
        {
            // With the meters under it where it is narrow, as much taller.
            const auto under = LimiterDisplay::stacksAt (width) ? LimiterDisplay::getStackedMetersHeight() : 0;
            return DeviceLayout::Part::Heights { .height = historyHeight + under, .minimum = lowestHistory + under, .whole = 0 };
        },
        .takesWidth = true
    };
    setParts ({ { historyPart, knobs } });
}

LimiterEditor::~LimiterEditor()
{
    if (auto* limiter = findProcessor<Limiter> (device))
        limiter->getTrail().setListening (false);
}

void LimiterEditor::shownAgain()
{
    // What played while nobody looked isn't shown: the meters start from now, the history from its next reading.
    if (auto* limiter = findProcessor<Limiter> (device))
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
    auto* limiter = findProcessor<Limiter> (device);

    if (limiter != nullptr)
        display->show (limiter->getInputMeter().take(), limiter->getReductionMeter().take(), limiter->getOutputMeter().take());

    const auto toDecibels = [] (float amplitude) { return devices::dsp::gainToDecibels (amplitude); }; // silence at -120 dB
    trailReader.push (limiter != nullptr ? &limiter->getTrail() : nullptr, display->getHistory(), juce::Time::getMillisecondCounterHiRes(),
                      device.getSongTime(), { silence, silence, 0.0f },
                      [&toDecibels] (const devices::LevelReading& reading) -> LevelHistoryView::Levels
                      { return { toDecibels (reading.input), toDecibels (reading.output), reading.down }; });
}
} // namespace phazite::ui
