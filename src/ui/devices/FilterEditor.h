// SPDX-License-Identifier: AGPL-3.0-or-later
// The Filter's editor (devices/filter/FilterEffect.h): its response first, taking the width there is, lit over the spectrum
// of what it plays (and fainter, what comes in, as its legend says), as Ableton's Auto Filter shows it, so each type looks
// like itself: a slope, a peak, a notch, a comb's teeth, a vowel's formants or a phaser's notches; Driven, its response to a
// quiet sound, whose peak goes off the top where it sings, and the word "Driven" in its readout; Sample & Hold, the hold's
// response up to its cutoff, and above it the band that folds back, shaded as what it is. The curve is what is heard, the Mix
// among it: under 100 %, what came in fills the cut in (FilterEffect::getHeardMagnitude()); Sample & Hold says its Mix in the
// readout too. Its nine types sit on the response they change, at its top left, each a small picture of its response
// (graph::makeFilterTypePicture(), DeviceGraph.h), named in its tooltip, the one chosen lit, as buttons where they fit whole,
// else as their list with the pictures (GraphChoice); the readout follows them on their row, or under it. A dot sits on the
// curve at the cutoff: a drag from anywhere moves the cutoff sideways and the resonance up and down, as one undo step, as far
// as the pointer goes (GraphDot, which keeps every graph's grammar), and the wheel turns the drive, which the readout names
// while it turns. Beside it its Cutoff and Resonance, large, over its Slope; and the drive's group: Clean or Driven, the Drive
// and its Quality. What does nothing as the filter is set shows faint and still (FilterEffect::hasDrivenType(),
// usesQuality()): the Slope and Clean or Driven on a type with no Driven filter (the comb, the vowel, the phaser, Sample &
// Hold), the Quality while the sound passes at its own rate (Clean, the drive at 0 dB). The editor reads the filter's values
// once a tick, for its response and its controls.
#pragma once

#include "DeviceEditorBase.h"
#include "ui/components/DisplayTicker.h"

#include <vector>

namespace phazite::ui
{
class GraphChoice;

class FilterEditor : public DeviceEditorBase,
                     private DisplayTicker::Display
{
public:
    explicit FilterEditor (const DeviceHandle&);
    ~FilterEditor() override;

    juce::Component& getGraph() const noexcept;

    // The types on the response, and a type's button there by its number (devices::dsp::FilterMode), where the buttons show.
    GraphChoice& getTypeChoice() const noexcept;
    juce::Button& getTypeButton (int type);

    // Where the graph draws its dot (on the curve at the cutoff), in its own coordinates; its readout, which follows the types
    // on their row or goes under it; and its spectra's legend, "In" and "Out": each empty where it doesn't fit.
    juce::Point<float> getDotPosition() const;
    juce::Rectangle<float> getReadoutBox() const;
    juce::Rectangle<float> getLegendBox() const;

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
    GraphChoice* typeChoice = nullptr;

    void readValues();
    void tick() override { refresh(); }
    void shownAgain() override;
};
} // namespace phazite::ui
