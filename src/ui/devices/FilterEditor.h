// SPDX-License-Identifier: AGPL-3.0-or-later
// The Filter's editor (devices/filter/FilterEffect.h): its nine types along its header, each a small picture of its response
// (DeviceGraph.h's graph::makeResponseIcon(), the EQ's band tabs' shapes where they are the same), named in its tooltip, the
// one chosen lit. Then its response, first and taking the width there is, lit over the spectrum of what it plays (and fainter,
// what comes in), as Ableton's Auto Filter shows it, so each type looks like itself: a slope, a peak, a notch, a comb's teeth,
// a vowel's formants or a phaser's notches; Driven, its response to a quiet sound, whose peak goes off the top where it sings,
// and the word "Driven" in its readout. The curve is what is heard, the Mix among it: under 100 %, what came in fills the cut
// in (FilterEffect::getHeardMagnitude()); Sample & Hold, which has no single response, says its Mix in the readout instead.
// A dot sits at the cutoff, as high as the resonance: a drag from anywhere moves both, as one undo step, as far as the pointer
// goes (GraphDot, which keeps every graph's grammar), and the wheel turns the drive, which the readout names while it turns.
// Beside it its Cutoff and Resonance, large, over its Slope; and the drive's group: Clean or Driven, the Drive and its
// Quality. What does nothing as the filter is set shows faint and still (FilterEffect::hasDrivenType(), usesQuality()): the
// Slope and Clean or Driven on a type with no Driven filter (the comb, the vowel, the phaser, Sample & Hold), the Quality
// while the sound passes at its own rate (Clean, the drive at 0 dB). The editor reads the filter's values once a tick, for
// its response and its controls.
#pragma once

#include "DeviceEditorBase.h"
#include "ui/components/DisplayTicker.h"

#include <vector>

namespace phazite::ui
{
class FilterEditor : public DeviceEditorBase,
                     private DisplayTicker::Display
{
public:
    explicit FilterEditor (const DeviceHandle&);
    ~FilterEditor() override;

    juce::Component& getGraph() const noexcept;

    // A type's button in the header, by its number (devices::dsp::FilterMode).
    juce::Button& getTypeButton (int type);

    // Where the graph draws its dot (the cutoff, as high as the resonance), in its own coordinates.
    juce::Point<float> getDotPosition() const;

    // What the graph draws: its curve's level at a frequency, in decibels, and its readouts along the top, at the left and at
    // the right (the drive, while it is up or the wheel turns it).
    float getCurveDecibels (double frequency) const;
    juce::String getReadout() const;
    juce::String getRightReadout() const;

    // The spectrum of what it plays, at a frequency, tilted, in decibels (graph::SpectrumTrace): afresh when it shows again.
    float getSpectrumLevel (double frequency) const;

    // Reads the filter's values, and shows them in the response and the controls; the ticker does it.
    void refresh();

private:
    class Graph;

    std::vector<ParameterHandle> parameters; // every parameter, in the filter's order
    std::vector<float> values;
    Graph* graph = nullptr;

    void readValues();
    void tick() override { refresh(); }
    void shownAgain() override;
};
} // namespace phazite::ui
