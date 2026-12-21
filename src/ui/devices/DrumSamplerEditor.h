// SPDX-License-Identifier: AGPL-3.0-or-later
// The drum sampler's editor (roadmap steps 1.6 and 4.12, devices/drums/DrumSampler.h). Its header names the factory kit
// most pads play (getPadKit()), against the More button, on every page and in both views. Its Main: the pads, pinned at
// the left where the dock has room beside them, sixteen of the 128 at a time, in four rows of four, the lowest at the
// bottom left as on FL Studio's FPC and an MPC, beside a map of all of them, which shows the pads that play a sound,
// lights each as it plays and frames the sixteen shown; a click or a drag on the map, or the mouse wheel over the pads,
// shows others a row at a time; at first, the default kit's sixteen, from the kick (note 36). Each pad shows its note,
// what it plays without the kit's shared word ("Kick" for the 808 kit's "808 Kick": getShownPadName()), an empty one,
// faintly, the drum General MIDI puts on its note, its choke group in its corner, M while it is muted (faint) and S
// while it is soloed, and lights when it plays. Clicking a pad, or Space or Enter on it, plays it and shows it in the
// panel beside the pads: its note and name with Reverse, Swap (model/devices/SwapModel.h) and Reset; its sound, drawn
// as it plays (reversed, from its end), with its envelope over it: its start, the attack's ramp, the hold and the
// decay, each a handle dragged sideways as one undo step (a press takes the nearest, which lights up under the
// pointer), and a line where it is as it plays; under it its Start, Attack, Hold, Decay and Choke, then its Tune, Fine,
// Level, Pan and Sample Mode (two rows of even width, which fit beside the pads at the default dock). Its More: the
// pad's Filter (Cutoff and Resonance faint while its type is Off), its Sweep and the Kit Level, the sampler's output,
// which every pad goes through but one on a track of its own, a knob alone at the column's right end; its Layers (how
// its sounds share its hits, and each layer's sound, which a sound dropped on it replaces and its Clear takes off, with
// its level); and the pad's velocity, Cut Itself, Mute, Solo and Own Track, which gives it a track of its own or brings
// it back. A sound dropped on a pad from the browser or Explorer plays there. A dock too narrow for Main shows the pads
// on a page of their own, the panel on another (DeviceLayout.h).
#pragma once

#include "DeviceEditorBase.h"
#include "SynthParts.h"
#include "devices/drums/DrumSampler.h"
#include "model/devices/ParameterHandle.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace phazite::ui
{
class DrumSamplerEditor : public SynthEditorBase,
                          private DisplayTicker::Display
{
public:
    explicit DrumSamplerEditor (const DeviceHandle&);
    ~DrumSamplerEditor() override;

    // The pad whose controls show, by its note: the one played or dropped on last; at first the kit's kick.
    int getSelectedPad() const noexcept { return selectedPad; }
    void selectPad (int pad);

    // The lowest of the sixteen pads shown, a multiple of four; and showing others, from the row a pad is in.
    int getFirstShownPad() const noexcept { return firstShown; }
    void showPadsFrom (int pad);

    // A pad's button, by its note, while it shows (nullptr otherwise); and what dropping a file on a pad, or on one of its
    // layers, does, as a drop from the browser or Explorer.
    juce::Button* getPad (int pad);
    bool dropFile (int pad, const juce::File&, int layer = 0);

    // The selected pad's layer's place in the Layers part, which a sound is dropped on, showing what it plays.
    juce::Component& getLayerSlot (int layer) const;

    // The map of all the pads, beside the sixteen shown.
    juce::Component& getPadMap() const;

    // Swap, beside Reset while what shows the editor sets onSwap (the browser, through the Devices view or the device's
    // window): asked for the selected pad. Lit while that pad is being swapped, which a click on it then keeps.
    std::function<void (int pad)> onSwap;
    juce::Button& getSwapButton() noexcept;

    // Own Track, in More's Pad part: lit while the selected pad plays on a mixer channel of its own (a track after the
    // sampler's), which a click gives it, or takes away, bringing the pad back to the sampler's track, each as one undo step.
    juce::Button& getOwnTrackButton() noexcept;

    // The selected pad's key for mute and solo, last in its name's row, at its right end (ParameterMuteSolo.h): a click mutes
    // the pad, a right-click solos it alone, Ctrl+right-click along with the pads soloed already.
    juce::Button& getPadSwitch() noexcept;

    // The selected pad's name, first in its row: a right-click shows its mute's and its solo's parameter menus (Mute and Solo),
    // to automate them or MIDI-learn them, as the key's own right-click solos.
    juce::Component& getPadName() noexcept;

    // The selected pad's sound, drawn; and where it draws the handle of its start, of its attack's end, of its hold's end
    // or of its decay's end (one of those fields), in its own coordinates.
    juce::Component& getWaveform() const;
    float getHandleX (devices::DrumSampler::Field) const;

    // Brings the pads, the map, the drawing and the buttons up to date; the ticker does it 30 times a second.
    void refresh();

    // The words every sound of a factory kit starts with (devices/drums/FactoryDrums.h: "808", "Dark Synthwave"; none for
    // the default kit's "Kick" and "Snare"), and a sound's name as a pad of that kit shows it: without those words and the
    // space after them, or whole where they don't start it or would leave nothing. How a name shows, never what is saved.
    static juce::String getKitWords (int kit);
    static juce::String getShownPadName (const juce::String& name, const juce::String& kitWords);

    // The name of the kit in the header, as shown now.
    juce::String getShownKitName() const;

private:
    class KitName;
    class Pad;
    class PadMap;
    class PadsPart;
    class Waveform;
    class SoundPart;
    class LayerSlot;
    class LayersPart;
    class OwnTrackPart;

    int selectedPad = devices::DrumSampler::kitFirstNote;
    int firstShown = devices::DrumSampler::kitFirstNote;
    int swappedPad = -1; // the pad being swapped, as last shown, or -1
    KitName* kitName = nullptr;
    PadsPart* padsPart = nullptr;
    SoundPart* soundPart = nullptr;
    LayersPart* layersPart = nullptr;
    OwnTrackPart* ownTrackPart = nullptr;
    juce::Component* filterSwitch = nullptr;        // the filter part's, which switches the selected pad's filter
    std::vector<devices::DeviceParameter> padSolos; // every pad's solo, in the pads' order

    // The kit the header names (-1 for none), its words, and each pad's layers' names as shown (getShownName()), worked out
    // again only as what the pads play changes: the sounds the sampler plays, or a move of the song's history (where nothing
    // plays it, or a sound it can't play changes).
    static constexpr size_t numPadLayers = (size_t) devices::DrumSampler::numPads * devices::DrumSampler::numLayers;
    int shownKit = -1;
    juce::String kitWords;
    std::array<const devices::DrumSampler::Sound*, numPadLayers> namedSounds {};
    std::array<juce::String, numPadLayers> shownNames;
    std::uint64_t namedAtMove = 0;
    bool namesKnown = false;

    // The controls of the selected pad's parameters, each with the fields they show, in their order.
    std::vector<std::pair<ParameterControls*, std::vector<devices::DrumSampler::Field>>> padControls;

    // The device's values as its grids' tests read them (refreshControls()): the selected pad's and the output, read each tick.
    std::vector<float> values;
    std::vector<std::pair<size_t, ParameterHandle>> readEachTick;

    ParameterControls& makePadControls (std::vector<devices::DrumSampler::Field>, int columns, const std::vector<juce::String>& names);
    ParameterControls& makePadControls (const std::vector<ParameterEntry>&, std::vector<devices::DrumSampler::Field>, int columns);
    DeviceLayout::Part makePadPart (const juce::String& title, std::vector<devices::DrumSampler::Field>, int columns,
                                    const std::vector<juce::String>& names);
    DeviceLayout::Part makeGridPart (const juce::String& title, ParameterControls&);
    const juce::String& getShownName (int pad, int layer = 0) const; // its sound's name as the pads show it
    void nameTheSounds();                                            // the kit and the names, worked out again
    void readTheSelectedPad();
    void play (int pad, float velocity); // selects it, and plays it this hard, from 0 to 1
    void tick() override { refresh(); }
    void shownAgain() override; // what was hit while nobody looked isn't shown
};
} // namespace phazite::ui
