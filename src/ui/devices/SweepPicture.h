// SPDX-License-Identifier: AGPL-3.0-or-later
// What the pictures of the effects that sweep share (Motion's three modes', the chorus's, the flanger's and the phaser's,
// devices/motion/, MotionEditor.h): their
// response over the spectrum of what they play (lit) and of what comes in (faint), drawn where their LFO has swept each side
// now, and under it a strip of the LFO, one cycle of its sweep with a dot for each side's copy (the right a part of a cycle
// ahead), as Ableton's Phaser-Flanger shows its LFO, so that the sweep moves with the sound and a knob's turn shows at once
// (the Rate's or the Note's knob, beside the picture, says how fast). The LFO's shape, Sine or Triangle, is picked on its
// strip, at its left end inside its frame (GraphChoice), the strip's drawing after it, in every mode.
// The device's own picture draws its response and its dot, which a drag from anywhere moves both ways, as far as the pointer
// goes (GraphDot, which keeps every graph's grammar); a strip between the two may show more of it. The response's numbers
// every 12 dB, by its levels, and its frequencies' (graph::AxisLabels), under its readout's row.
#pragma once

#include "DeviceGraph.h"
#include "GraphChoice.h"
#include "GraphDot.h"
#include "model/devices/DeviceHandle.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace phazite::ui
{
class SweepPicture : public juce::Component,
                     public juce::TooltipClient,
                     public graph::AxisLabels,
                     private DisplayTicker::Display
{
public:
    // Motion's picture: its values by its enum (devices/motion/Motion.h), and its response's levels, in decibels.
    SweepPicture (const DeviceHandle&, juce::Range<float> levels, int stripHeight = 0);
    ~SweepPicture() override;

    // The LFO's shape, on its strip.
    GraphChoice& getShapes() noexcept { return shapes; }

    // Where the response is drawn; the device's strip under it (empty if it has none); and the LFO's strip at the bottom.
    juce::Rectangle<float> getResponseArea() const;
    juce::Rectangle<float> getStripArea() const;
    juce::Rectangle<float> getLfoArea() const;
    graph::FrequencyAxis getFrequencies() const { return { getResponseArea() }; }
    graph::LevelAxis getLevels() const { return { getResponseArea(), levelRange.getStart(), levelRange.getEnd() }; }

    // Where the LFO has a side now, from -1 (the bottom of the sweep) to 1 (the top): from the phase the device last played
    // at, and the shape and stereo offset set now, so that a turn of those shows even while nothing plays.
    float getLfoValue (int channel) const;

    // How many copies each side sweeps, a dot each on the LFO's strip (the chorus has up to eight; one at first); where
    // a side's copy is in the LFO's cycle now (whole cycles in or not: the right side a part of a cycle ahead); and the
    // sweep at a point in its cycle, from -1 to 1 (the LFO's shape at first).
    virtual int getNumVoices() const { return 1; }
    virtual double getVoicePhase (int channel, int voice) const;
    virtual float getSweepValue (double phase) const;

    // Where the device's dot is drawn, in the picture's own coordinates.
    virtual juce::Point<float> getDotPosition() const = 0;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    juce::String getTooltip() override { return dot.getDrag().getTooltip(); }

    static constexpr int lfoHeight = 30;

protected:
    DeviceHandle device;
    std::vector<ParameterHandle> parameters; // every parameter, in the device's order
    std::vector<float> values;               // their values now, for its response

    // The dot, which paintResponse() draws.
    GraphDot dot { *this, [this] { return getDotPosition(); } };

    double getSampleRate() const;
    void readValues();
    double getLfoPhase() const noexcept { return (double) phase; } // as the device last played, from 0 to 1

    // The device's response and handles over the spectrum (and its strip); and its LFO's phase as it plays (0 to 1).
    virtual void paintResponse (juce::Graphics&, const Palette&, juce::Colour tint) = 0;
    virtual float readPhase() const = 0;

private:
    const juce::Range<float> levelRange;
    const int stripHeight;
    float phase = 0.0f;
    GraphChoice shapes; // at the LFO's strip's left end
    graph::SpectrumTrace input, output;
    DrawnNumbers drawn;

    void paintLfo (juce::Graphics&, const Palette&, juce::Colour tint) const;
    void placeLabels();
    void tick() override;
    void shownAgain() override;
};
} // namespace phazite::ui
