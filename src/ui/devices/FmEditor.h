// SPDX-License-Identifier: AGPL-3.0-or-later
// The FM synth's editor (devices/fm/FmSynth.h; roadmap step 4.7; docs/design/devices/fm.md), in three views under tabs, as the
// Synth's editor has its own. Operators shows the four operators as a compact overview and one of them large, as another
// DAW's FM synth does:
// - Down its left, the algorithm: its name between arrows that step through the eight, and its picture, each operator a box
//   with its number, the carriers (heard) in the device's colour along the line to what comes out, the modulators in
//   modulation's colour over what they modulate, each fed back with a loop at its side; the boxes glow with the newest note's
//   envelopes, the selected operator's on a wash. A click on it shows all eight, each with what it is good for, to pick one
//   (one undo step); the arrow keys step through them. Under it, the harmonics the operators make together as a note strikes
//   (or as the newest note plays), so that what each change does shows; and Timbre.
// - Beside it, the overview: a table of value strips, an operator to a row, headed by its switch, its number in its role's
//   colour and what it does in the algorithm ("Heard", or what it modulates: "→ 1"), then its level, its ratio (or its
//   frequency, while fixed) and its fine, each column named once over it. A click on a row selects its operator.
// - Then the selected operator: its envelope as one picture, whose points drag and whose stages bend, over its four stages
//   named in full; its tone (its wave's four pictures over its feedback and where in its wave it starts each note, still
//   while the phases run free); its pitch (Fixed and detune) over its scaling (velocity and key scale); its stages' curves.
//   Its envelope's and its tone's parts name it ("Op 2 Envelope", "Op 2 Tone"). While it is off its parts show as its strips
//   in the overview do: their titles faint, their controls faint and still, keeping their menus and tooltips. The editor
//   keeps the operator selected while it lives, as view state, not an undo step; operator 1 at first.
// Voice & Pitch Envelope: the pitch envelope, then the voices with Key Time, which shortens every envelope up the keys, and
// the level last. Filter & LFO: the filter, switched on at its title, its envelope beside it, switched on at its own title
// (faint while either is off), and the LFO, switched on at its title. A dock narrower than a view shows it in pages.
#pragma once

#include "DeviceEditorBase.h"
#include "SynthParts.h"

#include <array>

namespace phazite::ui
{
class FmEditor : public SynthEditorBase,
                 private DisplayTicker::Display
{
public:
    static constexpr int numOperators = 4;

    explicit FmEditor (const DeviceHandle&);
    ~FmEditor() override;

    // The algorithm's picture (a click shows all eight, the arrow keys step through them), the arrows beside its name, and
    // the eight while they show (nullptr otherwise).
    juce::Component& getAlgorithmView() const;
    juce::Button& getAlgorithmStep (bool next) const;
    juce::Component* getAlgorithmGrid() const;
    void showAlgorithmGrid();

    // An operator's head in the overview, which selects it, and what it does in the algorithm as the head says it ("Heard",
    // "→ 1").
    juce::Button& getOperatorHead (int op) const;
    juce::String getRoleText (int op) const;

    // The operator whose controls the panel shows, and another shown there (as a click on its row in the overview shows it).
    int getSelectedOperator() const noexcept { return selected; }
    void selectOperator (int op);

    // The operator whose box is lit as the pointer is over it or its row, or -1.
    int getHoveredOperator() const noexcept { return hovered; }

    // Shows what changed elsewhere (undo, automation, the algorithm, the operators' roles); the ticker does it.
    void refresh();

private:
    class AlgorithmView;
    class AlgorithmGrid;
    class AlgorithmPart;
    class OperatorHead;
    class OverviewPart;
    class OperatorEnvelopes;
    class RowWatcher;
    class StillCover;

    // A grid of the selected operator's controls, and its parameters' fields, in its order (FmSynth::Field).
    struct PanelGrid
    {
        ParameterControls* controls = nullptr;
        std::vector<int> fields;
    };

    AlgorithmView* algorithmView = nullptr;
    ParameterControls* overview = nullptr;
    std::array<OperatorHead*, numOperators> heads {};
    OperatorEnvelopes* envelopes = nullptr;
    ChoiceButtons* wave = nullptr; // the selected operator's
    ParameterHandle waveMenu;      // the selected operator's wave, whose menu its buttons' cover shows
    std::vector<PanelGrid> panelGrids;
    std::unique_ptr<StillCover> envelopeCover, waveCover; // over the picture and the wave's buttons while the operator is off
    std::unique_ptr<RowWatcher> rowWatcher;               // the operator whose row the pointer is over or presses
    juce::Component::SafePointer<juce::CallOutBox> gridBox;
    juce::Component* filterEnvelopePart = nullptr; // faint while the filter or its envelope is off
    ParameterHandle filterOn, filterEnvelopeOn;
    std::vector<ParameterHandle> operatorsOn;
    int selected = 0, hovered = -1, hoveredRow = -1, describedAlgorithm = -1;
    bool panelFaint = false; // the selected operator's parts' titles, faint while it is off

    void showSelected(); // the selected operator's controls in the panel, its number in its parts' titles
    void describe (int algorithm);
    void tick() override { refresh(); }
};
} // namespace phazite::ui
