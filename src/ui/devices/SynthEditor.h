// SPDX-License-Identifier: AGPL-3.0-or-later
// The synth's editor (devices/synth/Synth.h; roadmap step 2.13), in three views under tabs in its header, as many side by side
// as its width takes. Sound, in the order the sound goes: its oscillators, each showing its table as a surface whose depth is
// the position, its slices one behind another, each the wave played there, as Serum and Ableton Live's Wavetable draw theirs,
// fainter the further back, the frame it plays lit over a wash as the newest note moves through the table, over a row of its
// controls; in a strip along the drawing's top the table's name
// opens a menu of the factory tables and Load Wavetable File..., between arrows that step through the factory tables, a sound
// dropped on the drawing (from the browser or Explorer) becomes the table, and a drag across it moves the oscillator's
// position (the grabbing hand over it, the frame it plays ringed); the frame it plays is drawn as its warp reads it. Under
// them the sub and noise and the unison; then its filter's response, which follows the newest note, with the cutoff a dot to
// drag, over the filter's controls; and its level last. Envelopes & LFOs: the amp's envelope beside the others, which show
// one at a time under tabs where they don't all fit, each drawn with how far the newest note has got, and an envelope or LFO
// that no slot of the matrix uses says so after its name. Matrix & Voice: the modulation matrix and how it plays. Each knob
// a slot moves shows the range it moves it over as a ring on its inner disc's rim.
#pragma once

#include "DeviceEditorBase.h"
#include "SynthParts.h"
#include "devices/wavetable/Wavetable.h"
#include "model/devices/ParameterHandle.h"
#include "ui/components/Controls.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class SynthEditor : public SynthEditorBase,
                    private DisplayTicker::Display
{
public:
    static constexpr int numOscillators = 2;

    explicit SynthEditor (const DeviceHandle&);
    ~SynthEditor() override;

    // An oscillator's drawing of its table.
    juce::Component& getTableView (int osc) const;

    // The frame an oscillator plays as its drawing shows it, through its warp at the amount it plays it at, from the start of
    // its cycle to its end; and what the drawing's readout says (a warp's name that the drawing can't show: FM, Ring Mod).
    std::vector<float> getPlayedWave (int osc) const;
    juce::String getTableReadout (int osc) const;

    // The name of an oscillator's table in the strip along its drawing's top, and the menu it opens: the factory tables, the
    // one playing ticked, then Load Wavetable File....
    juce::Button& getTableButton (int osc) const;
    juce::PopupMenu getTableMenu (int osc);

    // The arrows at the ends of the strip that names the table; and the factory table so many steps after the one an
    // oscillator plays (before it, for a step back), wrapping at both ends, as one undo step named as the menu's choice is:
    // from a sound file, the first factory table forward and the last back.
    juce::Button& getTableStep (int osc, bool forward) const;
    void stepTable (int osc, int steps);

    // An oscillator's drawing, for tests: how many slices it draws, one behind another; each one's position in the table (0 to
    // 1) and its box in the drawing; the wave it draws at a position, at as many places across its cycle; and the box the
    // frame it plays is drawn in.
    int getNumSlicesDrawn (int osc) const;
    float getSlicePosition (int osc, int slice) const;
    juce::Rectangle<float> getSliceBox (int osc, int slice) const;
    std::vector<float> getSliceValuesAt (int osc, float position) const;
    juce::Rectangle<float> getPlayedBox (int osc) const;

    // Puts a sound file on an oscillator as its table; returns whether it did.
    bool dropFile (int osc, const juce::File&);

    // The filter's response, with its cutoff a dot to drag, and an envelope's shape (the first the amp's), with the newest
    // note's level.
    FilterView& getFilter() const noexcept { return *filter; }
    EnvelopeView& getEnvelope (int index) const noexcept { return *envelopes[(size_t) index]; }

    // Shows what changed elsewhere (undo, the table, where it plays, which envelopes and LFOs the matrix uses); the ticker
    // does it.
    void refresh();

    // Its views, in order.
    enum View
    {
        soundView,
        envelopesView,
        matrixView
    };

private:
    class TableView;
    class Matrix;

    std::array<TableView*, numOscillators> views {};
    FilterView* filter = nullptr;
    std::array<EnvelopeView*, 3> envelopes {};
    std::unique_ptr<juce::FileChooser> chooser;

    void chooseFile (int osc);
    std::optional<int> findFactoryTable (int osc) const; // the factory table an oscillator plays, by its place; none for a file
    void tick() override { refresh(); }

    // Each knob a slot of the matrix can move: a ring on its inner disc's rim for the range the slots on it move it over, each
    // by its amount (as the slots that move it can move it) over its source's range, and while a note plays a dot where the
    // synth plays it, for what it shows (the cutoff, the oscillators' positions and warp amounts), the Cutoff's ring about the
    // cutoff the note's key tracking and velocity make of it. Worked out again only when what it is worked out from moved.
    void showOwnModulation();
    void findRingKnobs(); // every knob marked as one that can show it, then each ring target's

    std::vector<ParameterHandle> slotParameters; // each slot's source, target and amount
    std::vector<Knob*> ringKnobs;                // each ring target's knob, or none
    std::vector<float> ringInputs, lastRingInputs;

    // Which of the envelopes and LFOs after the amp's the matrix uses (Envelope 2, Envelope 3, LFO 1, LFO 2): a slot from it
    // that moves something, from the slots' values, read once a tick. One that none uses says so after its title, or in its
    // tabs' row.
    void showWhatIsUsed();
    std::array<bool, 4> used {};
    bool usedShown = false;
};
} // namespace phazite::ui
