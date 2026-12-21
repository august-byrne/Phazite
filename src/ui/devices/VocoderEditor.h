// SPDX-License-Identifier: AGPL-3.0-or-later
// The vocoder's editor (devices/vocoder/Vocoder.h), as a hardware vocoder's bank of level meters: each band drawn faintly
// where it plays the carrier, as wide as Band Width makes it, so that at rest the picture shows the bands Bands, Low, High and
// Band Width set; over it, while the voice sounds, a column of lights for each band, as high as the voice is in it, standing
// over the band, over a mark where the band listens to the voice, so that Formant shows as the columns leaning away from their
// marks; at the top left the bands and their range ("16 bands  100 Hz to 10 kHz"), wherever they fit; what the carrier is (the buzz's note,
// or the track that feeds it, or a warning that none does), how loud it plays, and a light for the consonants it hears. A
// drag sideways moves the carrier's bands (Formant), as one undo step: over the picture the pointer is a left-and-right
// arrow, the lines from the marks to the columns light up, and the hint bar says what a drag does. Its header holds the
// carrier, as four buttons, and given the project, the track that carries after them (SidechainMenus.h), faint while the
// carrier isn't Track; picking a track there makes Track the carrier in the same undo step. Main: the bands first, taking
// the width, then the carrier's Pitch (faint but for the Buzz), Formant and Unvoiced, large, and Output at the right end.
// More: the bands' range and their response.
#pragma once

#include "DeviceEditorBase.h"
#include "DeviceGraph.h"

#include <vector>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
class SidechainButton;

class VocoderEditor : public DeviceEditorBase
{
public:
    // Given the project and the device's ID, it has the carrier track's picker too.
    explicit VocoderEditor (const DeviceHandle&, ProjectContext* = nullptr, DeviceID = {});
    ~VocoderEditor() override;

    juce::Component& getBands() const noexcept;
    SidechainButton* getTrackPicker() const noexcept; // nullptr without the project
    bool isTrackPickerFaint() const;                  // while the carrier isn't Track (false without the picker)
    bool isBandsLit() const;                          // under the pointer, or dragged
    bool doBandsSayTheirRange() const;                // in their corner, wherever it fits

    // Each band as the picture draws it at rest, in its own coordinates: where it plays the carrier and how wide.
    const std::vector<juce::Path>& getBandShapes() const;

    // What making those shapes last took: a band's sections designed once each, and its level worked out once a pixel of it.
    struct BandWork
    {
        int sections = 0, levels = 0;
    };

    BandWork getBandWork() const;

    // What the bands show now: a band's level (a gain), the consonant light (0 to 1), and what their corner says of the
    // carrier, beside the header that names it: the Buzz's note ("Buzz C3"), or that Track needs a track; else nothing.
    float getShownLevel (int band) const;
    float getShownConsonant() const;
    juce::String getCornerText() const;

    // Where the picture draws a band's column (its centre at the bottom), in its own coordinates; and its one scale, the
    // lights', from the quietest at the columns' foot to 0 dB at the top of their lights, which its numbers and its bands
    // at rest are drawn to.
    juce::Point<float> getColumnPosition (int band) const;
    graph::LevelAxis getLevels() const;

    // Its frequencies, along whose bottom their numbers stand under the columns (graph::getFrequencyNumbersRow()); and where
    // a band's light is drawn, counted from its column's foot, of the lights a column has.
    graph::FrequencyAxis getFrequencies() const;
    juce::Rectangle<float> getLight (int band, int light) const;
    int getNumLights() const;

private:
    class Bands;
    class TrackPicker;
    Bands* bands = nullptr;
    TrackPicker* trackPicker = nullptr;
};
} // namespace phazite::ui
