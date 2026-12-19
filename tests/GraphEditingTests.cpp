// SPDX-License-Identifier: AGPL-3.0-or-later
// The pictures in Phazite's device and modulator editors as controls (the owner, 2026-11-01: move "the key points around"
// and "scroll on lines in order to bend them"): an envelope's points, an LFO's depth and rate, a compressor's curve, the
// Stereo's fan and a breakpoint envelope's points and lines. Each drag is one undo step.
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/dsp/Envelopes.h"
#include "devices/dsp/Oscillators.h"
#include "devices/dynamics/Compressor.h"
#include "devices/fm/FmSynth.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "model/automation/AutomationModel.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/modulation/ModulationModel.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/devices/CompressorEditor.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceGraph.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/StereoEditor.h"
#include "ui/devices/SynthEditor.h"
#include "ui/devices/SynthParts.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <utility>

namespace
{
constexpr float notchUp = 0.1f; // the wheel turned a notch up, as JUCE reports it

float valueOf (phazite::test::TestSong& song, phazite::DeviceID device, const char* parameterID)
{
    return phazite::getParameter (song.context, { device, parameterID }).getValue();
}

juce::String describeUndo (phazite::test::TestSong& song)
{
    return phazite::describeUndo (phazite::findSong (song.context));
}

void undo (phazite::test::TestSong& song)
{
    phazite::undo (*phazite::findSong (song.context));
}
} // namespace

TEST_CASE ("An envelope's points drag in its picture, each drag one undo step, and a double-click puts a point back")
{
    using Point = phazite::ui::EnvelopeView::Point;
    phazite::test::TestSong song;
    const auto synth = song.setInstrument (song.firstTrack, phazite::devices::Synth::typeID);
    auto editor = phazite::ui::createDeviceEditor (phazite::getDeviceHandle (song.context, synth));
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());
    dynamic_cast<phazite::ui::SynthEditor&> (*editor).showView (phazite::ui::SynthEditor::envelopesView);
    auto* envelope = dynamic_cast<phazite::ui::EnvelopeView*> (phazite::test::findComponentWithTitle (*editor, "Envelope 1"));
    REQUIRE (envelope != nullptr);
    REQUIRE (envelope->isShowing());
    const auto decay = valueOf (song, synth, "env1Decay"), sustain = valueOf (song, synth, "env1Sustain");

    // The corner where the decay ends, right and down: a longer decay and a lower sustain, as one step.
    phazite::test::Mouse mouse (*envelope);
    const auto corner = envelope->getPointPosition (Point::decay).roundToInt();
    mouse.press (corner);
    mouse.dragTo (corner + juce::Point<int> (20, 10));
    mouse.release();
    CHECK (valueOf (song, synth, "env1Decay") > decay);
    CHECK (valueOf (song, synth, "env1Sustain") < sustain);
    CHECK (describeUndo (song).startsWith ("Undo Change"));

    undo (song);
    CHECK (valueOf (song, synth, "env1Decay") == doctest::Approx (decay));
    CHECK (valueOf (song, synth, "env1Sustain") == doctest::Approx (sustain));

    // Dragged again, then a double-click puts it back where it started, as a knob's does.
    mouse.press (corner);
    mouse.dragTo (corner + juce::Point<int> (30, -10));
    mouse.release();
    REQUIRE (valueOf (song, synth, "env1Decay") > decay);
    mouse.doubleClick (envelope->getPointPosition (Point::decay).roundToInt());
    CHECK (valueOf (song, synth, "env1Decay") == doctest::Approx (decay));
    CHECK (valueOf (song, synth, "env1Sustain") == doctest::Approx (sustain));
}

TEST_CASE ("An envelope's stages bend by the handle in their middle, the wheel leaves them be, and a double-click puts a curve back")
{
    using Point = phazite::ui::EnvelopeView::Point;
    phazite::test::TestSong song;
    const auto synth = song.setInstrument (song.firstTrack, phazite::devices::Synth::typeID);
    auto editor = phazite::ui::createDeviceEditor (phazite::getDeviceHandle (song.context, synth));
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());
    dynamic_cast<phazite::ui::SynthEditor&> (*editor).showView (phazite::ui::SynthEditor::envelopesView);
    auto* envelope = dynamic_cast<phazite::ui::EnvelopeView*> (phazite::test::findComponentWithTitle (*editor, "Envelope 1"));
    REQUIRE (envelope != nullptr);
    REQUIRE (envelope->isShowing());

    // Each stage starts as an analog envelope's, which the synth played before its stages could bend.
    const auto attackCurve = valueOf (song, synth, "env1AttackCurve"), decayCurve = valueOf (song, synth, "env1DecayCurve");
    CHECK (attackCurve == doctest::Approx (phazite::devices::dsp::Adsr::analogAttackCurve));
    CHECK (decayCurve == doctest::Approx (phazite::devices::dsp::Adsr::analogSettleCurve));

    // The attack's handle dragged up, an eighth of the picture's height, bends it up, rising faster at first: its curve lower,
    // as one undo step.
    REQUIRE (envelope->getBendPosition (Point::attack).has_value());
    phazite::test::Mouse mouse (*envelope);
    const auto up = juce::Point<int> (0, std::max (10, envelope->getHeight() / 8));
    const auto handle = envelope->getBendPosition (Point::attack)->roundToInt();
    mouse.press (handle);
    mouse.dragTo (handle - up);
    mouse.release();
    CHECK (valueOf (song, synth, "env1AttackCurve") < attackCurve - 0.05f);
    CHECK (describeUndo (song).startsWith ("Undo Change"));
    undo (song);
    CHECK (valueOf (song, synth, "env1AttackCurve") == doctest::Approx (attackCurve));

    // The decay's handle dragged up bends it up too, slower at first: its curve higher.
    REQUIRE (envelope->getBendPosition (Point::decay).has_value());
    const auto decayHandle = envelope->getBendPosition (Point::decay)->roundToInt();
    mouse.press (decayHandle);
    mouse.dragTo (decayHandle - up);
    mouse.release();
    CHECK (valueOf (song, synth, "env1DecayCurve") > decayCurve + 0.05f);

    // The wheel over it bends nothing: it is the view's, to scroll it (no envelope editor found bends with it).
    const auto bent = valueOf (song, synth, "env1DecayCurve");
    const auto overDecay = juce::Point<int> (
        (envelope->getPointPosition (Point::attack).roundToInt().x + envelope->getPointPosition (Point::decay).roundToInt().x) / 2,
        envelope->getHeight() / 2);
    mouse.wheel (overDecay, notchUp);
    CHECK (valueOf (song, synth, "env1DecayCurve") == doctest::Approx (bent));

    // A double-click on the decay puts its curve back.
    mouse.doubleClick (overDecay);
    CHECK (valueOf (song, synth, "env1DecayCurve") == doctest::Approx (decayCurve));

    // A level stage has nothing to bend: a decay to a full sustain has no handle.
    phazite::getParameter (song.context, { synth, "env1Sustain" }).setValue (1.0f);
    CHECK_FALSE (envelope->getBendPosition (Point::decay).has_value());
}

TEST_CASE ("An LFO's picture sets its depth with a drag up or down, and its rate with the wheel")
{
    phazite::test::TestSong song;
    const auto synth = song.setInstrument (song.firstTrack, phazite::devices::FmSynth::typeID);
    auto editor = phazite::ui::createDeviceEditor (phazite::getDeviceHandle (song.context, synth));
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());

    // The FM synth's LFO is on its third view, Filter & LFO.
    auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());
    REQUIRE (base != nullptr);
    base->showView (2);
    const auto lfos = phazite::test::findAll<phazite::ui::LfoView> (*editor);
    REQUIRE (lfos.size() == 1);
    auto& lfo = *lfos.getFirst();
    REQUIRE (lfo.isShowing());
    phazite::test::Mouse mouse (lfo);
    const auto centre = lfo.getLocalBounds().getCentre();

    // Half the picture's height up: half the depth more, from the quarter a new FM synth's LFO has, ready for when it is
    // switched on.
    CHECK (valueOf (song, synth, "lfoDepth") == doctest::Approx (0.25f));
    mouse.press (centre);
    mouse.dragTo (centre - juce::Point<int> (0, lfo.getHeight() / 2));
    mouse.release();
    CHECK (valueOf (song, synth, "lfoDepth") == doctest::Approx (0.75f).epsilon (0.05));
    CHECK (describeUndo (song).startsWith ("Undo Change"));

    // A notch of the wheel up: a tenth faster.
    const auto rate = valueOf (song, synth, "lfoRate");
    mouse.wheel (centre, notchUp);
    CHECK (valueOf (song, synth, "lfoRate") == doctest::Approx (rate * 1.1f).epsilon (0.01));
}

TEST_CASE ("The random LFO is drawn as it plays: one value held for the whole cycle")
{
    // Known bug 121: it was drawn as four steps a cycle, where dsp::Lfo holds one random value a cycle.
    using phazite::devices::dsp::LfoShape;
    const auto first = phazite::ui::getDrawnLfoValue ((int) LfoShape::random, 0.0f);
    CHECK (std::abs (first) <= 1.0f);

    for (int step = 1; step < 20; ++step)
    {
        const auto phase = (float) step * 0.05f;
        CAPTURE (phase);
        CHECK (phazite::ui::getDrawnLfoValue ((int) LfoShape::random, phase) == doctest::Approx (first));
    }

    // As the LFO plays it: one value until its cycle ends.
    phazite::devices::dsp::Lfo lfo;
    lfo.prepare (1000.0);
    lfo.setRate (10.0); // a cycle in 100 samples
    lfo.reset();
    const auto held = lfo.next (LfoShape::random);

    for (int i = 1; i < 100; ++i)
        REQUIRE (lfo.next (LfoShape::random) == doctest::Approx (held));
}

TEST_CASE ("A compressor's curve is the multiband's: a point drags, a line bends by its handle, and the wheel changes nothing")
{
    using phazite::devices::Compressor;
    phazite::test::TestSong song;
    const auto device = song.addEffect (song.firstTrack, Compressor::typeID);
    phazite::ui::CompressorEditor editor (phazite::getDeviceHandle (song.context, device));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    phazite::test::Mouse mouse (curve);

    // Its corner at -18 dB, dragged down: it turns down more, from there on.
    const auto corner = curve.getPointPosition (1).roundToInt();
    const auto before = valueOf (song, device, "point2Y");
    mouse.press (corner, juce::ModifierKeys::ctrlModifier); // Ctrl keeps it where it is across
    mouse.dragTo (corner + juce::Point<int> (0, 20));
    mouse.release();
    CHECK (valueOf (song, device, "point2Y") < before);
    CHECK (describeUndo (song) == juce::String ("Undo Move Point"));
    undo (song);
    CHECK (valueOf (song, device, "point2Y") == doctest::Approx (before));
    editor.refresh();

    // The handle in the middle of the line over it, dragged up: the line bends up.
    REQUIRE (curve.getTensionPosition (2).has_value());
    const auto handle = curve.getTensionPosition (2)->roundToInt();
    mouse.press (handle);
    mouse.dragTo (handle - juce::Point<int> (0, 20));
    mouse.release();
    CHECK (valueOf (song, device, "point3Tension") > 0.1f);
    CHECK (describeUndo (song) == juce::String ("Undo Bend Line"));
    editor.refresh();

    // The wheel is the view's, to scroll it: no compressor's graph found turns anything with it (docs/design.md, B123).
    const auto tension = valueOf (song, device, "point3Tension"), height = valueOf (song, device, "point2Y");
    mouse.wheel (curve.getTensionPosition (2)->roundToInt(), notchUp);
    mouse.wheel (curve.getPointPosition (1).roundToInt(), notchUp);
    CHECK (valueOf (song, device, "point3Tension") == doctest::Approx (tension));
    CHECK (valueOf (song, device, "point2Y") == doctest::Approx (height));
}

TEST_CASE ("Stereo's fan follows a drag across its disc, and the wheel opens or closes it a step at a time")
{
    phazite::test::TestSong song;
    const auto device = song.addEffect (song.firstTrack, phazite::devices::Stereo::typeID);
    phazite::ui::StereoEditor editor (phazite::getDeviceHandle (song.context, device));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::test::Mouse mouse (editor.getImage());
    const auto centre = editor.getDiscCentre();
    const auto from = [centre] (float x, float y) { return (centre + juce::Point<float> (x, y)).roundToInt(); };

    // The fan's edge, an eighth of a turn at the width it comes in at, turned as far as the pointer turns: straight up, mono;
    // flat, twice as wide. A press changes nothing (known bug 116). One step.
    CHECK (valueOf (song, device, "width") == doctest::Approx (1.0f));
    mouse.press (from (40.0f, -40.0f));
    CHECK (valueOf (song, device, "width") == doctest::Approx (1.0f));
    mouse.dragTo (from (0.0f, -40.0f));
    CHECK (valueOf (song, device, "width") < 0.01f);
    mouse.dragTo (from (-40.0f, 0.0f));
    CHECK (valueOf (song, device, "width") == doctest::Approx (2.0f));
    mouse.release();
    CHECK (describeUndo (song) == juce::String ("Undo Change Width"));

    // A notch of the wheel down: five points narrower.
    mouse.pause();
    mouse.wheel (from (0.0f, -40.0f), -notchUp);
    CHECK (valueOf (song, device, "width") == doctest::Approx (1.95f));
}

TEST_CASE ("A breakpoint envelope's points drag in its picture, its lines bend by their handles, and a double-click straightens one")
{
    phazite::test::TestSong song;
    const auto modulator = song.addModulator (song.firstTrack, phazite::ModulatorType::breakpoints);

    // Two points: from nothing up to the top at half the cycle, and down to nothing at its end.
    for (const auto& [id, value] :
         { std::pair { "numActivePoints", 2.0f }, std::pair { "stageZeroValue", 0.0f }, std::pair { "stageOneValue", 1.0f },
           std::pair { "stageOneTime", 0.5f }, std::pair { "stageOneCurve", 0.0f }, std::pair { "stageTwoValue", 0.0f },
           std::pair { "stageTwoTime", 1.0f }, std::pair { "stageTwoCurve", 0.0f } })
        song.setModulatorParameter (modulator, id, value);

    const auto valueOfPart = [&song, modulator] (const char* id)
    { return phazite::getModulatorParameter (song.context, modulator, id).getValue(); };

    phazite::ui::ModulatorEditor editor { song.context, modulator };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto* graph = phazite::test::findComponentWithTitle (editor, "Breakpoints");
    REQUIRE (graph != nullptr);
    phazite::test::Mouse mouse (*graph);

    // Where a time in the cycle and a level are in the picture: inside the room its handles take at its edges.
    const auto area = graph->getLocalBounds().toFloat().reduced (phazite::ui::GraphTint::handleRadius * 1.5f + 1.0f);
    const auto at = [area] (float time, float level)
    { return juce::Point<float> (area.getX() + time * area.getWidth(), area.getBottom() - level * area.getHeight()).roundToInt(); };

    // The first point, along and down, as one undo step.
    mouse.press (at (0.5f, 1.0f));
    mouse.dragTo (at (0.5f, 1.0f) + juce::Point<int> (20, 10));
    mouse.release();
    CHECK (valueOfPart ("stageOneTime") == doctest::Approx (0.5f + 20.0f / area.getWidth()).epsilon (0.01));
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (1.0f - 10.0f / area.getHeight()).epsilon (0.01));
    undo (song);
    CHECK (valueOfPart ("stageOneTime") == doctest::Approx (0.5f));
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (1.0f));

    // The handle in the middle of the first line, dragged up: the rising line bows up (a curve below 0, quick at first).
    mouse.press (at (0.25f, 0.5f));
    mouse.dragTo (at (0.25f, 0.5f) + juce::Point<int> (0, -10));
    mouse.release();
    CHECK (valueOfPart ("stageOneCurve") == doctest::Approx (-10.0f / area.getHeight()).epsilon (0.05));

    // A double-click on the line straightens it.
    mouse.doubleClick (at (0.25f, 0.5f));
    CHECK (valueOfPart ("stageOneCurve") == doctest::Approx (0.0f));

    // The wheel over the second line bends nothing: it is the view's, to scroll it.
    mouse.wheel (at (0.75f, 0.2f), notchUp);
    CHECK (valueOfPart ("stageTwoCurve") == doctest::Approx (0.0f));
}

TEST_CASE ("A breakpoint envelope's points move from the keyboard, each run of presses one undo step, and type in by a right-click")
{
    phazite::test::TestSong song;
    const auto modulator = song.addModulator (song.firstTrack, phazite::ModulatorType::breakpoints);

    for (const auto& [id, value] :
         { std::pair { "numActivePoints", 2.0f }, std::pair { "stageZeroValue", 0.0f }, std::pair { "stageOneValue", 1.0f },
           std::pair { "stageOneTime", 0.5f }, std::pair { "stageOneCurve", 0.0f }, std::pair { "stageTwoValue", 0.0f },
           std::pair { "stageTwoTime", 1.0f }, std::pair { "stageTwoCurve", 0.0f } })
        song.setModulatorParameter (modulator, id, value);

    const auto valueOfPart = [&song, modulator] (const char* id)
    { return phazite::getModulatorParameter (song.context, modulator, id).getValue(); };

    phazite::ui::ModulatorEditor editor { song.context, modulator };
    phazite::test::TestWindow window { editor, editor.getWidth(), editor.getHeight() };
    auto* graph = phazite::test::findComponentWithTitle (editor, "Breakpoints");
    REQUIRE (graph != nullptr);
    CHECK (graph->getWantsKeyboardFocus());
    const auto undos = describeUndo (song);

    // Right chooses the first point, changing nothing; Shift and Down, three times, lower it.
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (describeUndo (song) == undos);

    for (int i = 0; i < 3; ++i)
        CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0)));

    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (0.85f));

    // Ctrl and Right move it later, finely, in the same run: the run is one undo step.
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0)));
    CHECK (valueOfPart ("stageOneTime") == doctest::Approx (0.51f));
    CHECK (describeUndo (song) == juce::String ("Undo Change Point 1 Level"));
    undo (song);
    CHECK (valueOfPart ("stageOneTime") == doctest::Approx (0.5f));
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (1.0f));

    // Another point chosen ends a run: back on the first, a run of its own.
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (0.9f));
    undo (song);
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (0.95f));
    undo (song);
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (1.0f));

    // The keyboard's focus going ends a run, and so does a press of the mouse, on a handle or not: each after is its own.
    const auto shiftDown = juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0);
    const auto area = graph->getLocalBounds().toFloat().reduced (phazite::ui::GraphTint::handleRadius * 1.5f + 1.0f);
    const auto at = [area] (float time, float level)
    { return juce::Point<float> (area.getX() + time * area.getWidth(), area.getBottom() - level * area.getHeight()).roundToInt(); };
    phazite::test::Mouse mouse (*graph);
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::rightKey))); // a run of its own from here
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));

    CHECK (graph->keyPressed (shiftDown));
    graph->focusLost (juce::Component::focusChangedDirectly);
    CHECK (graph->keyPressed (shiftDown));
    mouse.click (at (0.02f, 0.98f)); // over no handle
    mouse.pause();
    CHECK (graph->keyPressed (shiftDown));
    CHECK (valueOfPart ("stageOneValue") == doctest::Approx (0.85f));

    for (const auto expected : { 0.9f, 0.95f, 1.0f })
    {
        undo (song);
        CHECK (valueOfPart ("stageOneValue") == doctest::Approx (expected));
    }

    // A double-click that straightens a line in the middle of a run is a step of its own: line 1 bent, then line 2 bent
    // from the keys, then line 1 straightened, undone one by one.
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::altModifier, 0)));
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::altModifier, 0)));
    CHECK (valueOfPart ("stageTwoCurve") == doctest::Approx (0.05f));
    mouse.doubleClick (at (0.25f, 0.5f));
    CHECK (valueOfPart ("stageOneCurve") == doctest::Approx (0.0f));
    undo (song);
    CHECK (valueOfPart ("stageOneCurve") == doctest::Approx (-0.05f));
    CHECK (valueOfPart ("stageTwoCurve") == doctest::Approx (0.05f));
    undo (song);
    CHECK (valueOfPart ("stageTwoCurve") == doctest::Approx (0.0f));
    undo (song);
    CHECK (valueOfPart ("stageOneCurve") == doctest::Approx (0.0f));
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));

    // Alt and Up bend the line that rises to it up: quick at first, a curve below 0. Up and Down alone do nothing here.
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::altModifier, 0)));
    CHECK (valueOfPart ("stageOneCurve") == doctest::Approx (-0.05f));
    CHECK_FALSE (graph->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));

    // A point goes no further than its neighbours, nor the start's level below nothing.
    CHECK (graph->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    for (int i = 0; i < 20; ++i)
        graph->keyPressed (juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0));

    CHECK (valueOfPart ("stageTwoTime") >= valueOfPart ("stageOneTime"));

    // A right-click on a point: each of its values typed in, as a knob's is.
    auto* drag = phazite::ui::graph::HandleDrag::findOf (*graph);
    REQUIRE (drag != nullptr);
    const auto menu = drag->getMenuAt ({ area.getX() + valueOfPart ("stageOneTime") * area.getWidth(),
                                         area.getBottom() - valueOfPart ("stageOneValue") * area.getHeight() });
    int typed = 0;

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
        typed += item.getItem().text == juce::String ("Type a Value...") ? 1 : 0;

    CHECK (typed == 2); // its level and its time
}
