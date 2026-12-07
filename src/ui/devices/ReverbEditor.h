// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's editor (devices/reverb/Reverb.h), as FabFilter's Pro-R shows its decay: a map of the tail, time across and
// pitch up, each pitch lit until it has faded by 60 dB: long in the bass, shorter in the treble past the damping, after the
// pre-delay's gap, and nothing below the low cut, so its slanted wedge says how the space sounds. Hits drift into it and fade
// as they play. Its edges drag, each one undo step, from where they were taken (graph::HandleDrag; Escape takes a drag back):
// the wedge's end for the decay, the gap for the pre-delay, the slant's corner for the damping and the floor for the low cut;
// the one under the pointer lights up, and the pointer says which way it moves. Its top names the mode, a room or a plate, and what a plate holds
// back of its Diffusion and Size where the Decay is too short for them. Then its Decay and Size, large, its Mode with its
// Source and Pre-Delay, and its tone.
//
// In the Impulse space the map is the response instead: its level across its time after the Pre-Delay's gap, a sound's
// read at its Size and the Decay's fade drawn over it, Reverse's swell, Gate's even level; its end (the Decay) and its gap
// drag. It takes a sound file dropped on it (from the browser or Explorer), and has a button to choose one; with no sound
// to play it says where to drop one, and its top names the file. A sound's end stops where the sound ends at its Size,
// however much longer the Decay (seconds in every space): its readout gives that length, and the hint and the Decay knob's
// tooltip say it. What the mode doesn't use is faint: the Diffusion and the Damping in the Impulse space, its Size for a
// shape, the Source outside it.
#pragma once

#include "DeviceEditorBase.h"

#include <cstdint>
#include <vector>

namespace phazite::ui
{
class ReverbEditor : public DeviceEditorBase
{
public:
    explicit ReverbEditor (const DeviceHandle&);
    ~ReverbEditor() override;

    juce::Component& getGraph() const noexcept;

    // The times the map shows, in seconds: up to where the slowest fade ends, and a little after.
    double getShownSeconds() const;

    // Where the map draws the tail's end for the bass (the decay), the pre-delay's edge and the damping's corner, in its own
    // coordinates.
    juce::Point<float> getDecayHandle() const;
    juce::Point<float> getPredelayHandle() const;
    juce::Point<float> getDampingHandle() const;

    // What the map's top says of the mode: its name, and for a plate what it holds back ("Plate  Diffusion 58%").
    juce::String getModeText() const;

    // The work the map's decays have taken since it was made, in the reverb's lines' energies worked out
    // (Reverb::getDecayAt()): it works them out again when a value or the sample rate changes, not for each paint. For tests.
    std::int64_t getDecayLineUpdates() const;

    // Brings the map up to date; the ticker does it.
    void refresh();

    // How many times the map has worked the tail's shape out: once for each change of the values it shows, not at each repaint.
    int getShapesWorkedOut() const noexcept;

    // The loudest of what came in that the map shows drifting in after the pre-delay, as a gain (0 for none): each peak taken
    // with its moment, and afresh when the map shows again.
    float getLoudestHit() const;

    // The Impulse space's: the button that chooses a sound file, shown in it; whether the map says where to drop one (its
    // Source a sound and none to play); and a sound file put on the reverb as if dropped on the map (returns whether it was).
    juce::Button& getChooseButton() const;
    bool isWaitingForSound() const;
    bool dropFile (const juce::File&);

    // Whether the map lights up for files dragged from Explorer: one sound file, nothing else.
    bool takesFileDrag (const juce::StringArray& paths) const;

    // What the map's top says of the decay and the pre-delay ("2.0 s  Pre-delay 10 ms"; a sound that ends before the Decay,
    // "6.0 s, the whole sound  Pre-delay 10 ms"), and what the hint bar says of its Decay's end.
    juce::String getReadout() const;
    juce::String getDecayHint() const;

    // Whether a parameter's control shows faint, as one its mode doesn't use.
    bool isFaint (devices::DeviceParameter) const;

private:
    class Graph;
    Graph* graph = nullptr;
    juce::String decayHelp;     // the Decay knob's tooltip as its controls made it
    double decayHelpEnd = -2.0; // the sound's end its tooltip was last told of (-1 for none; -2 before the first)

    void fadeUnused (const std::vector<float>& values);
};
} // namespace phazite::ui
