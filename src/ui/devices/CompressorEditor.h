// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor's editor (roadmap steps 1.6 and S6.3, devices/dynamics/Compressor.h): three tabs along its header, Compress,
// Duck and Transient, which are its modes, as Fruity Limiter's LIMIT and COMP tabs are its own (the owner, 2026-11-11:
// "should the line graph even co-exist in the same effect as sidechaining"; the research found no transfer curve helps
// while ducking, so the curve and the ducking don't share a view: Compress shows the curve, Duck shows time). A click on a
// tab sets the mode, as one undo step, and shows its views. Each mode's Main shows whole in the default dock, with what is
// reached for in the first minute; its More (Compress's and Duck's) the rest, beside it where the editor is wide enough
// (docs/design/devices/compressor.md, "Its editor"). Each shows its history (LevelHistoryView.h), first and taking the width
// there is: the last two bars at the song's tempo with its beats and bars, a reading every half millisecond from the
// compressor's trail (devices/core/LevelTrail.h), and how far it turns the sound down in red from the top (Transient's, up
// and down about the middle). Every mode has the output corner at its right: Output, faint while ducking, where the makeup
// does nothing, over Auto Makeup's switch, faint but in Compress.
//
// - Compress, kept plain for a quick compressor (the owner, 2026-11-01): its characters as a row of buttons in the header;
//   its curve, drawn and edited as the multiband's are, as Maximus's (DynamicsCurve.h), lit up to the level it hears, with
//   its menu's shapes to start from, and a meter beside it of how far it turns the sound down (from its middle down) or up
//   (from its middle up), that as a number by the curve's tools; beside them its history, what comes in pale and what goes
//   out in its colour, the pairing of Maximus's curve and Fruity Limiter's display the owner finds useful (with a key, the
//   key as Duck's shows it), over its knobs in the order the sound meets them: Input, Attack, Release, Hold and Look-Ahead.
//   Its More: the Drive, and the sidechain, the track it listens to picked there (SidechainMenus.h; given the project), over
//   the key's cuts and Listen, which plays the key instead of the sound while it shows.
// - Duck, for sidechain pumping: the track it listens to picked in the header; its history as its graph, with no curve: the
//   key filled in its track's colour and named, its threshold a line across it to drag, and how far it ducks the sound on
//   the levels' own scale; under it its threshold, depth, attack, hold, release and release curve. Its More: the key's cuts
//   and Listen.
// - Transient: its history, with how far it turns the sound up and down as a line about the middle, beside its punch and
//   sustain, large, over its speed and its detector's low cut.
//
// Its mix, for parallel compression, is its row's in the Devices view.
#pragma once

#include "DeviceEditorBase.h"
#include "DynamicsCurve.h"
#include "LevelHistoryView.h"
#include "devices/core/LevelTrail.h"

#include <memory>
#include <vector>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
class SidechainButton;

class CompressorEditor : public DeviceEditorBase,
                         private DisplayTicker::Display
{
public:
    // Given the project and the device's ID, it has its key's picker too.
    explicit CompressorEditor (const DeviceHandle&, ProjectContext* = nullptr, DeviceID = {});
    ~CompressorEditor() override;

    // Its modes' tabs, by the mode (Compressor::Mode: Compress, Duck, then Transient), and whether Duck's page shows, or
    // Transient's.
    juce::Button& getModeTab (int mode);
    bool isDucking() const noexcept;
    bool isShapingTransients() const noexcept;

    DynamicsCurve& getCurve();
    LevelHistoryView& getHistory();
    juce::Button& getListenButton(); // plays the key instead of the sound, while on and showing
    juce::Button& getCharacterButton (int character);

    // The track picker of the mode shown: Duck's in the header, else Compress's in its More; nullptr without the project.
    SidechainButton* getKeyPicker() const noexcept;
    SidechainButton* getHeaderKeyPicker() const noexcept; // Duck's, in the header

    // What the meters show: the level the detector hears, and how far the sound goes down and up (0 or more), in decibels.
    float getShownLevel() const noexcept { return shownLevel; }
    float getShownReduction() const noexcept { return shownReduction; }
    float getShownBoost() const noexcept { return shownBoost; }

    // Brings the curve, the meter, the history, the key and the character's buttons up to date, and keeps the key playing
    // while Listen is on and Duck's page shows; the ticker does it.
    void refresh();

private:
    class CurvePart;
    class KeyPart;
    class HeaderKey;

    ProjectContext* const context;
    std::vector<ParameterHandle> parameters; // every parameter, in the compressor's order, for the curve
    std::vector<float> values;
    ParameterHandle threshold; // Duck's, which the history's line drags
    float shownLevel, shownReduction = 0.0f, shownBoost = 0.0f;
    TrailReader trailReader; // the compressor's trail into its history, at each refresh
    DrawnNumbers drawnCurve; // what its curve and meter show
    int shownSongVersion = -1;

    CurvePart* curvePart = nullptr;
    ChoiceButtons* characters = nullptr;
    KeyPart* keyPart = nullptr;
    HeaderKey* headerKey = nullptr; // Duck's picker, given the project
    LevelHistoryView* history = nullptr;

    void modeShown (int) override;
    void showKey(); // the key's track in the picker, and in the history while it ducks
    void tick() override { refresh(); }
    void shownAgain() override; // its meters drained, its history empty
};
} // namespace phazite::ui
