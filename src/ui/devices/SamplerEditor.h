// SPDX-License-Identifier: AGPL-3.0-or-later
// The sampler's editor (devices/sampler/Sampler.h; roadmap step 4.6; docs/design/devices/sampler.md, "Its editor"). Its
// header: the four modes (Classic, One-Shot, Slice, Instrument), Reverse (in the three that play the sound) and More.
// Main, in rows: the sound drawn across the editor, which takes a sound dropped on it (from the browser or Explorer);
// in the drawing's corner its name, which opens the menu of the sounds that come with Phazite and Load Sound File...
// (as a right-click anywhere on the drawing does), its root key as a note chip, which plays the sound while pressed and
// moves to another note once dragged, and Find Root Key, the name narrowing first and the chip and Find Root Key going
// under it where the corner is too narrow for them beside it (the name not shown where the drawing is too low for it
// over them; the drawing never lower than they need); under the drawing a row of the mode's own controls, in groups
// (Classic's Start, Random and End, then Loop, a button, with the loop's markers and crossfade), the level last; then a
// row of the amp's envelope (Classic's alone), Slice's choke, and the filter, its switch on its title, with its type,
// cutoff and resonance. A mode shows only what it uses. On the drawing, what the sound plays is between its start and
// end markers, Classic's loop a band between its own two, One-Shot's fades as ramps, and Slice's slices as lines, those
// put in by hand in the accent colour, each voice's place in the sound as it plays. Every marker drags, snapping to the
// zero crossing nearest (Alt places it anywhere, Shift in fine steps), each drag one undo step; the loop's band drags
// whole; a click under the drawing adds a slice there and a double-click on a slice takes it away; a press on the sound
// plays it (in Slice mode, the slice under the pointer) while it is held. More: Pitch, the Voice (Slice's without the
// voices' mode and Glide, as a slice plays at its own pitch), the amp's curves and Key Time (Classic's), the filter's
// slope and how far the keys and velocity move it; the Filter Envelope, switched at its title, with its Amount; and the
// LFO. In Instrument mode, the instrument (SamplerInstrumentView.h) takes the drawing's place and the mode's row's,
// under a button that names it and opens its menu (Choose an SFZ File..., Reload, Show in Explorer, Remove) once one is
// chosen; an SFZ file dropped on the drawing or the instrument puts that instrument on it. Where the dock is narrower,
// its groups show in pages.
#pragma once

#include "DeviceEditorBase.h"
#include "SynthParts.h"
#include "devices/sampler/Sampler.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace phazite::ui
{
class SamplerInstrumentView;

class SamplerEditor : public SynthEditorBase,
                      private DisplayTicker::Display
{
public:
    explicit SamplerEditor (const DeviceHandle&);
    ~SamplerEditor() override;

    // The sound's drawing; the button in its corner that names the sound and the menu it opens (as a right-click on the drawing
    // does): the factory sounds, the one playing ticked, and Load Sound File...; its root key's chip, and Find Root Key.
    juce::Component& getSampleView() const;
    juce::Button& getSoundButton() const;
    juce::PopupMenu getSoundMenu();
    juce::Slider& getRootChip() const;
    juce::Button& getFindRootKeyButton() const;

    // The first group of a mode's own controls (a Sampler::Mode) under the drawing: Classic's and One-Shot's Start, Random and
    // End, Slice's way to slice with its knob. Instrument mode has none: its part (getInstrumentView()) shows in the drawing's
    // place.
    juce::Component& getModeControls (int mode) const;

    // Puts a sound file on the sampler, or an SFZ file's instrument (which plays it in Instrument mode); returns whether it did.
    // A sound put on in Instrument mode plays in the mode this editor showed last before it, or Classic, in the same step.
    bool dropFile (const juce::File&);

    // In Instrument mode: the button that names the instrument (or asks for one), the menu it opens, and the instrument's
    // part, in place of the drawing.
    juce::Button& getInstrumentButton() const;
    juce::PopupMenu getInstrumentMenu();
    SamplerInstrumentView& getInstrumentView() const;

    // What Choose an SFZ File... asks with in place of the system's file chooser, given what puts the file chosen on the
    // sampler (for tests, as ProjectView's chooseReplacement).
    std::function<void (std::function<void (const juce::File&)>)> chooseInstrumentFile;

    // Where the drawing has a marker for a parameter (start, end, loopStart, loopEnd), and each slice after the first, in the
    // drawing's own coordinates: for tests and screen readers.
    float getMarkerX (devices::DeviceParameter) const;
    std::vector<float> getSliceXs() const;

    // Shows what changed elsewhere (undo, the sound, the mode); the ticker does it.
    void refresh();

private:
    static constexpr int numSliceWays = 4; // Sampler::SliceBy's

    class RootChip;
    class SampleView;
    class SliceWays;
    class InstrumentPart;

    SampleView* sampleView = nullptr;
    SliceWays* sliceWays = nullptr;
    InstrumentPart* instrumentPart = nullptr;
    SamplerInstrumentView* instrumentView = nullptr;
    std::array<ParameterControls*, 2> modeRows {}; // Classic's and One-Shot's first groups
    std::vector<ParameterHandle> handles;          // every parameter, in the description's order
    std::vector<float> values;                     // their values, read once a tick for every grid
    std::unique_ptr<juce::FileChooser> chooser;
    devices::Sampler::Mode modeBeforeInstrument = devices::Sampler::Mode::classic; // the mode shown last that wasn't Instrument

    void chooseFile();
    void chooseInstrument();
    void tick() override { refresh(); }
};
} // namespace phazite::ui
