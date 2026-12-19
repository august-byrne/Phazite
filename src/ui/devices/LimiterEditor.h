// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter's editor (devices/dynamics/Limiter.h): the last two bars of what it plays, as FabFilter's limiter shows them
// (LevelHistoryView.h, with the song's beats and bars), what comes in (after its gain), what goes out and how far it turns
// the sound down, red icicles under its ceiling, which is a line to drag up or down, taking the width the editor has to
// spare; meters of the three beside them, Input, Reduction and Output, each with its peak under it; under them at the right,
// untitled, its Gain and its Ceiling, large, and its Release beside them.
#pragma once

#include "DeviceEditorBase.h"
#include "LevelHistoryView.h"
#include "ui/components/Controls.h"

#include <array>
#include <memory>

namespace phazite::ui
{
// What a limiter plays, as the limiter's editor shows it: its history, with the ceiling's line, and meters of the loudest
// coming in, how far it turns the sound down and the loudest going out, each named under it and its peak under its name: the
// most it reached, held for a second, as the mixer's meters hold their peaks (LevelMeter), then what it reaches since, and
// reset by a click on the peaks.
class LimiterDisplay : public juce::Component
{
public:
    explicit LimiterDisplay (ParameterHandle ceiling);
    ~LimiterDisplay() override;

    // A tick's meters, in decibels (the reduction 0 or more): the loudest since the last. Its editor pushes the history's
    // readings, from the limiter's trail (TrailReader).
    void show (float input, float reduction, float output);

    // Afresh, its history empty, its meters at rest and its peaks gone (its editor shown again).
    void clear();

    LevelHistoryView& getHistory() noexcept { return history; }
    const ValueMeter& getInputMeter() const noexcept { return inputMeter; }
    const ValueMeter& getReductionMeter() const noexcept { return reductionMeter; }
    const ValueMeter& getOutputMeter() const noexcept { return outputMeter; }

    // The meters in order, Input, Reduction and Output: the name under each, and the peak under that, as it reads ("-1.0 dB",
    // a reduction below 0); what a click on the peaks resets, to each meter's level now; and the peaks' button (for tests).
    static constexpr int numMeters = 3;
    const juce::Label& getMeterName (int meter) const { return *meterNames[meter]; }
    juce::String getPeakText (int meter) const;
    void resetPeaks();
    juce::Button& getPeaksButton() const noexcept;

    // The meters as wide as their names and peaks whole, side by side, beside the history. Narrower than leaves the history a
    // graph's least width beside them (a third of the dock), they go under it, as tall as this more.
    static int getMetersWidth();
    static bool stacksAt (int width);
    static int getStackedMetersHeight();
    void resized() override;

private:
    class Peaks;

    // A meter's level as it falls (as its meter does, but past its range), and the peak held, since when (Clock's milliseconds),
    // and the peak's tenths of a decibel as its number shows them.
    struct Peak
    {
        float level = 0.0f, held = 0.0f;
        double since = 0.0;
        int shownTenths = 0;
    };

    ParameterHandle ceiling;
    LevelHistoryView history;
    ValueMeter inputMeter, reductionMeter, outputMeter;
    juce::OwnedArray<juce::Label> meterNames;
    std::array<Peak, numMeters> peaks;
    std::unique_ptr<Peaks> peaksButton;

    void holdPeak (int meter, float reading, double now);
    void peaksChanged();             // their numbers read otherwise: repaints them and tells a screen reader
    float getRest (int meter) const; // where a meter rests: silence, or no reduction
    int getTenths (int meter) const; // the peak as its number reads it
};

class LimiterEditor : public DeviceEditorBase,
                      private DisplayTicker::Display
{
public:
    explicit LimiterEditor (const DeviceHandle&);
    ~LimiterEditor() override;

    LimiterDisplay& getDisplay() const noexcept { return *display; }

    // Takes the limiter's meters into the display, and its trail into the history; the ticker does it.
    void refresh();

private:
    LimiterDisplay* display = nullptr;
    TrailReader trailReader;

    void tick() override { refresh(); }
    void shownAgain() override; // its meters and its trail drained, its history empty
};
} // namespace phazite::ui
