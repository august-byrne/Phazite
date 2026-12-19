// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's editor (devices/reverb/Reverb.h), as FabFilter's Pro-R shows its decay: a map of the tail, time across and
// pitch up, each pitch lit until it has faded by 60 dB: long in the bass, shorter in the treble past the damping, after the
// pre-delay's gap, and nothing below the low cut, so its slanted wedge says how the space sounds. Hits drift into it and fade
// as they play. Its edges drag, each one undo step, from where they were taken (graph::HandleDrag; Escape takes a drag back):
// the wedge's end for the decay, the gap for the pre-delay, the slant's corner for the damping and the floor for the low cut;
// the one under the pointer lights up, and the pointer says which way it moves. A strip over it, which no edge of the map
// crosses, says only what no control says: what a plate holds back of its Diffusion and Size where the Decay is too short for
// them, and in the Impulse space the sound's name, and its length where it ends before the Decay.
//
// Its modes are tabs along its top, Room, Plate, Hall and Impulse, each with the map first, untitled, taking the width, and
// beside it every value its handles move: the Decay and the Size, large, with the Width, what it puts out, compact at their
// row's right end, then the Pre-Delay, the Damping and the Diffusion, and the Low Cut, the High Cut and its slope. It has no
// corner.
//
// In the Impulse space the map is the response instead: its level across its time after the Pre-Delay's gap, a sound's
// read at its Size and the Decay's fade drawn over it, Reverse's swell, Gate's even level; its end (the Decay) and its gap
// drag. It takes a sound file dropped on it (from the browser or Explorer); under it, in that space alone, its Source's
// buttons and a button to choose a sound. With no sound to play it says where to drop one, and its strip names the file. A
// sound's end stops where the sound ends at its Size, however much longer the Decay (seconds in every space): the strip
// gives that length, and the hint and the Decay knob's tooltip say it. What the mode doesn't use is faint and still: the
// Diffusion and the Damping in the Impulse space, and its Size for a shape.
#pragma once

#include "DeviceEditorBase.h"

#include <cstdint>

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

    // What the map's strip says at its left: the sound's name in the Impulse space, and for a plate what it holds back
    // ("Diffusion 58%  Size 40%"); empty for none.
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

    // The Impulse space's: the button that chooses a sound file, shown in it alone; whether the map says where to drop one (its
    // Source a sound and none to play); and a sound file put on the reverb as if dropped on the map (returns whether it was).
    juce::Button& getChooseButton() const;
    bool isWaitingForSound() const;
    bool dropFile (const juce::File&);

    // Whether the map lights up for files dragged from Explorer: one sound file, nothing else.
    bool takesFileDrag (const juce::StringArray& paths) const;

    // What the map's strip says at its right: a sound's length where it ends before the Decay ("Sound 6.0 s, played whole"),
    // else nothing; and what the hint bar says of its Decay's end.
    juce::String getReadout() const;
    juce::String getDecayHint() const;

    // Whether a parameter's control shows faint and still, as one its mode doesn't use.
    bool isFaint (devices::DeviceParameter) const;

private:
    class Graph;
    class SoundRow;
    Graph* graph = nullptr;
    SoundRow* soundRow = nullptr; // the Impulse space's Source and the button that chooses a sound
    juce::String decayHelp;       // the Decay knob's tooltip as its controls made it
    double decayHelpEnd = -2.0;   // the sound's end its tooltip was last told of (-1 for none; -2 before the first)

    // Tells the Decay knob's tooltip the sound's length, as the map last read it.
    void showSoundEnd();
};
} // namespace phazite::ui
