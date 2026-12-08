// SPDX-License-Identifier: AGPL-3.0-or-later
// The sampler's editor (devices/sampler/Sampler.h; roadmap step 4.6; docs/design.md, section 9). First the sound: the three
// modes, Classic, One-Shot and Slice, as buttons; a button with its name, which opens a menu of the sounds that come with
// Phazite, Load Sound File... and Find Root Key; Reverse; and the sound drawn, which takes a sound dropped on it (from the
// browser or Explorer). On the drawing, what the sound plays is between its start and end markers, Classic's loop a band between
// its own two, One-Shot's fades as ramps, and Slice's slices as lines, those put in by hand in the accent colour, each
// voice's place in the sound as it plays. Every marker drags, snapping to the zero crossing nearest (Alt places it
// anywhere, Shift in fine steps), each drag one undo step; the loop's band drags whole; a click under the drawing adds a
// slice there and a double-click on a slice takes it away; a press on the sound plays it (in Slice mode, the slice under
// the pointer) while it is held. Under the drawing, in one row, the controls of the mode it plays in (Classic's and
// One-Shot's with Start Random beside Start; in Slice mode, the knob of the way it slices). Then Pitch over Voice, the Amp
// envelope with its Key Time (Classic's; faint in the other modes, where the fades shape a note), the Filter with how far
// velocity and the keys move it, its Envelope and the LFO, each switched on at its title. A dock narrower than them shows
// them in pages. In Instrument mode, the button beside the modes names the instrument and opens its menu (Choose an SFZ
// File..., Reload, Show in Explorer, Remove), and the instrument's part (SamplerInstrumentView.h) takes the drawing's and the
// mode row's place; an SFZ file dropped anywhere on the Sample part puts that instrument on it.
#pragma once

#include "DeviceEditorBase.h"
#include "SynthParts.h"
#include "devices/sampler/Sampler.h"

#include <array>
#include <functional>
#include <memory>

namespace phazite::ui
{
class SamplerInstrumentView;

class SamplerEditor : public SynthEditorBase,
                      private DisplayTicker::Display
{
public:
    explicit SamplerEditor (const DeviceHandle&);
    ~SamplerEditor() override;

    // The sound's drawing, the button that names it and the menu it opens: the factory sounds, the one playing ticked, Load
    // Sound File... and Find Root Key.
    juce::Component& getSampleView() const;
    juce::Button& getSoundButton() const;
    juce::PopupMenu getSoundMenu();

    // The controls under the drawing for a mode (a Sampler::Mode); the one shown is the mode's. Instrument mode has none: its
    // part (getInstrumentView()) shows in the drawing's and the controls' place.
    juce::Component& getModeControls (int mode) const;

    // Puts a sound file on the sampler, or an SFZ file's instrument (which plays it in Instrument mode); returns whether it did.
    // A sound put on in Instrument mode plays in the mode this editor showed last before it, or Classic, in the same step.
    bool dropFile (const juce::File&);

    // In Instrument mode: the button that names the instrument (or asks for one), the menu it opens, and the instrument's
    // part, in place of the drawing and the mode's controls.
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
    class SampleView;
    class SamplePart;

    SampleView* sampleView = nullptr;
    SamplePart* samplePart = nullptr;
    SamplerInstrumentView* instrumentView = nullptr;
    juce::Component* ampContent = nullptr;
    std::unique_ptr<juce::FileChooser> chooser;
    devices::Sampler::Mode modeBeforeInstrument = devices::Sampler::Mode::classic; // the mode shown last that wasn't Instrument

    void chooseFile();
    void chooseInstrument();
    void tick() override { refresh(); }
};
} // namespace phazite::ui
