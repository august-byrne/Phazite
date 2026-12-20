// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor's editor (src/ui/devices/CompressorEditor.h): its tabs, which are its modes, each with views of its own, a
// click on one an undo step; compressing, its characters' buttons in the header, its knobs, its curve (the multiband's,
// src/ui/devices/DynamicsCurve.h) lit up to the level it hears, its meter both ways, and no key; ducking, its key picked in
// the header, the key's cuts with Listen in its More, its knobs, and its threshold a line to drag in its history; its history,
// two bars long at the song's tempo, in every mode; the output corner, every mode's, faint where it does nothing; and each
// mode's Main whole in the default dock, its More beside it at 1192 by 398.
#include "GoldenFiles.h"
#include "PerformanceCounts.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/dynamics/Compressor.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"
#include "ui/devices/CompressorEditor.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceGraph.h"
#include "ui/devices/DynamicsCurve.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <string_view>
#include <vector>

namespace
{
using phazite::devices::Compressor;
namespace curves = phazite::devices::curves;

// Three tracks, Kick, Bass and Keys, with a compressor on the bass, open in a context of their own whose session plays
// them.
struct Song
{
    Song()
    {
        phazite::setSong (context, song.get());
        const auto tracks = phazite::ensureTracks (*song, 3);
        phazite::setTrackName (*song, tracks[0], "Kick");
        phazite::setTrackName (*song, tracks[1], "Bass");
        phazite::setTrackName (*song, tracks[2], "Keys");
        compressor = phazite::test::addOwnDevice (*song, tracks[1], Compressor::typeID);
        REQUIRE (compressor.isValid());
        phazite::getSession (context)->update();
        song->getHistory().clear();
    }

    ~Song() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, compressor); }
    float valueOf (const char* id) const { return phazite::getValueSetByHand (*song, phazite::ParameterRef { compressor, id }); }
    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }
    phazite::TrackID getTrack (int index) const { return phazite::getTrackIDs (*song)[(size_t) index]; }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID compressor;
};

std::vector<float> getDefaults()
{
    std::vector<float> values;

    for (const auto& parameter : Compressor::info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

// How far its curve turns a level down, at its default settings, once settled.
float getDefaultReduction (float decibels)
{
    const auto values = getDefaults();
    return decibels
           - 20.0f * std::log10 (curves::fromAxis (curves::getAt (Compressor::getCurve (values), curves::axisForDecibels (decibels))));
}

// Plays a steady level through the compressor's DSP, at its default settings or at the ones given, as the audio thread would.
void play (Compressor& compressor, float decibels, int numSamples, std::vector<float> values = getDefaults())
{
    juce::AudioBuffer<float> buffer (2, numSamples);

    for (int i = 0; i < numSamples; ++i)
        for (int channel = 0; channel < 2; ++channel)
            buffer.setSample (channel, i, (i % 2 == 0 ? 1.0f : -1.0f) * juce::Decibels::decibelsToGain (decibels));

    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = numSamples;
    block.parameters = values;
    compressor.process (block);
}

// A menu open inside a window (as the app's open: ui/theme/Popups.h), or nullptr.
juce::Component* findMenuWindow (const juce::Component& window)
{
    for (auto* child : window.getChildren())
        if (child->getName() == "menu")
            return child;

    return nullptr;
}

// Whether a parameter's control shows in the editor.
bool shows (const phazite::ui::CompressorEditor& editor, const char* id)
{
    const auto* control = editor.findControlForTests (id);
    return control != nullptr && control->isShowing();
}

// What each mode's Main shows of the compressor's parameters, in the order the sound meets them: compressing, the knobs under
// the history; ducking, its own; shaping transients, its punch, sustain, speed and low cut. And what its More shows:
// compressing, the drive and the key's cuts; ducking, the cuts. Every mode's corner: the makeup (Output) and Auto Makeup.
const std::vector<const char*> compressKnobs { "inputGain", "attack", "release", "levelHold", "lookahead" };
const std::vector<const char*> compressMore { "drive", "keyLowCut", "keyHighCut" };
const std::vector<const char*> duckKnobs { "threshold", "depth", "attack", "hold", "release", "releaseCurve" };
const std::vector<const char*> duckMore { "keyLowCut", "keyHighCut" };
const std::vector<const char*> transientKnobs { "punch", "sustain", "speed", "keyLowCut" };

// Clicks a mode's tab.
void clickMode (phazite::ui::CompressorEditor& editor, Compressor::Mode mode)
{
    auto& tab = editor.getModeTab ((int) mode);
    phazite::test::Mouse mouse (tab);
    mouse.click (tab.getLocalBounds().getCentre());
}
} // namespace

TEST_CASE ("The compressor's editor compresses at first: its characters, its curve, whose corner drags as one undo step, and no key")
{
    Song song;
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::CompressorEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::CompressorEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // Its Compress tab in front: its characters, a row of buttons, and the knobs of what it compresses by; none of Duck's, no
    // key, and its mix its header's.
    CHECK (editor.getModeTab (0).getButtonText() == juce::String ("Compress"));
    CHECK (editor.getModeTab (1).getButtonText() == juce::String ("Duck"));
    CHECK (editor.getModeTab (0).getToggleState());
    CHECK_FALSE (editor.getModeTab (1).getToggleState());
    CHECK_FALSE (editor.isDucking());
    CHECK (shows (editor, "character"));

    for (const auto* id : compressKnobs)
    {
        CAPTURE (id);
        CHECK (shows (editor, id));
        CHECK (dynamic_cast<const phazite::ui::Knob*> (editor.findControlForTests (id)) != nullptr);
    }

    CHECK (shows (editor, "keyHighCut")); // the cuts of what it hears, its own sound or a key, in its More beside its Main
    CHECK (shows (editor, "makeup"));
    CHECK (shows (editor, "autoMakeup"));

    for (const auto* id : { "threshold", "depth", "hold", "releaseCurve" })
    {
        CAPTURE (id);
        CHECK_FALSE (shows (editor, id));
    }

    CHECK (editor.findControlForTests ("mix") == nullptr);
    CHECK (editor.findControlForTests ("points") == nullptr);
    CHECK (editor.getKeyPicker() == nullptr); // without the project
    CHECK (editor.getListenButton().isShowing());
    phazite::test::checkChildrenApart (editor);

    // Its history beside the curve: what comes in and goes out, and how far it turned down, with no line to drag.
    CHECK (editor.getHistory().isShowing());
    CHECK (editor.getHistory().showsReduction());
    CHECK_FALSE (editor.getHistory().hasLine());

    // The curve whole, square, beside its meter, over its tools.
    auto& curve = editor.getCurve();
    CHECK (curve.isShowing());
    CHECK (curve.getWidth() == curve.getHeight());
    CHECK (curve.getWidth() >= 150);

    // Its corner at -18 dB dragged left, level (Shift): it turns down from lower.
    phazite::test::Mouse mouse (curve);
    const auto corner = curve.getPointPosition (1).roundToInt();
    mouse.press (corner, juce::ModifierKeys::shiftModifier);
    mouse.dragTo (corner - juce::Point<int> (20, 0));
    mouse.release();
    CHECK (song.valueOf ("point2X") < curves::axisForDecibels (-18.0f) - 0.02f);
    CHECK (song.valueOf ("point2Y") == doctest::Approx (curves::axisForDecibels (-18.0f)).epsilon (1.0e-4));
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));

    phazite::undo (*song.song);
    editor.refresh();
    CHECK (song.valueOf ("point2X") == doctest::Approx (curves::axisForDecibels (-18.0f)).epsilon (1.0e-4));
}

TEST_CASE ("The compressor's tabs are its modes: a click on one sets it, one undo step, and shows its views; an undo shows the other")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    CHECK (song.valueOf ("mode") == doctest::Approx ((float) Compressor::Mode::compress));
    REQUIRE (editor.getKeyPicker() != nullptr);
    CHECK (editor.getKeyPicker()->isShowing()); // keyed by the track it picks

    // Duck: the mode, one undo step, and its views: the key picked in the header, its cuts and Listen in its More, its knobs,
    // and the history with the threshold's line; no curve, no characters, the Output faint.
    clickMode (editor, Compressor::Mode::duck);
    CHECK (song.valueOf ("mode") == doctest::Approx ((float) Compressor::Mode::duck));
    CHECK (song.describeUndo() == juce::String ("Undo Change Mode"));
    CHECK (editor.isDucking());
    CHECK (editor.getModeTab (1).getToggleState());
    CHECK_FALSE (editor.getModeTab (0).getToggleState());
    CHECK (editor.getKeyPicker()->isShowing());
    CHECK (editor.getListenButton().isShowing());

    for (const auto* id : duckKnobs)
    {
        CAPTURE (id);
        CHECK (shows (editor, id));
    }

    for (const auto* id : { "character", "inputGain", "drive" })
    {
        CAPTURE (id);
        CHECK_FALSE (shows (editor, id));
    }

    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (shows (editor, "makeup")); // in the corner, faint: it does nothing while it ducks
    CHECK (editor.findControlForTests ("makeup")->getAlpha() < 1.0f);

    CHECK_FALSE (editor.getCurve().isShowing());
    CHECK (editor.getHistory().isShowing());
    CHECK (editor.getHistory().hasLine());
    phazite::test::checkChildrenApart (editor);

    // Compress again: the curve, and the key it can hear; then undone, at the tabs' next refresh, Duck's views again.
    clickMode (editor, Compressor::Mode::compress);
    CHECK (song.valueOf ("mode") == doctest::Approx ((float) Compressor::Mode::compress));
    CHECK (editor.getCurve().isShowing());
    CHECK (editor.getKeyPicker()->isShowing());
    CHECK_FALSE (editor.getHistory().hasLine());
    phazite::undo (*song.song);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.isDucking());
    CHECK (editor.getModeTab (1).getToggleState());
    CHECK (editor.getKeyPicker()->isShowing());
}

TEST_CASE ("The compressor's editor has its key's cuts, and Listen plays the key while Compress's or Duck's More shows it")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    clickMode (editor, Compressor::Mode::duck);
    CHECK (shows (editor, "keyLowCut"));
    CHECK (shows (editor, "keyHighCut"));

    // Off at first; on, the compressor plays its key, as long as the editor asks (each refresh).
    auto* compressor = song.getDevice().getProcessor<Compressor>();
    REQUIRE (compressor != nullptr);
    phazite::test::HeldClock clock;
    editor.refresh();
    CHECK_FALSE (compressor->isPlayingKey());
    phazite::test::Mouse mouse (editor.getListenButton());
    mouse.click (editor.getListenButton().getLocalBounds().getCentre());
    CHECK (editor.getListenButton().getToggleState());
    editor.refresh();
    CHECK (compressor->isPlayingKey());

    // Compressing, its More shows the same Listen, which asks on; shaping transients, which hears its own sound and has no
    // Listen, it no longer asks: once the last ask has run out, the key stops.
    clock.advance (501.0);
    clickMode (editor, Compressor::Mode::compress);
    editor.refresh();
    CHECK (compressor->isPlayingKey());
    clock.advance (501.0);
    clickMode (editor, Compressor::Mode::transient);
    editor.refresh();
    CHECK_FALSE (compressor->isPlayingKey());
}

TEST_CASE (
    "The compressor's editor hidden while a loud sound plays, shown again in silence, shows silence: its history empty, its meter at rest")
{
    Song song;
    const auto device = song.getDevice();
    auto* compressor = device.getProcessor<Compressor>();
    REQUIRE (compressor != nullptr);
    compressor->prepare (48000.0, 24000);
    phazite::ui::CompressorEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    ticker.tickNow();

    // A short loud hit between two ticks shows in the next reading, at its deepest.
    play (*compressor, -6.0f, 480);
    ticker.tickNow();
    CHECK (editor.getHistory().getNewestReduction() > 1.0f);

    // Hidden (its tab, another device), a loud sound plays; shown again in silence.
    editor.setVisible (false);
    ticker.tickNow();
    play (*compressor, -3.0f, 24000);
    editor.setVisible (true);
    ticker.tickNow();
    CHECK (editor.getHistory().getNumReadings() == 1);
    CHECK (editor.getHistory().getNewestReduction() == doctest::Approx (0.0f));
    CHECK (editor.getShownReduction() == doctest::Approx (0.0f));
    CHECK (editor.getShownLevel() < -60.0f);
}

TEST_CASE ("The compressor's editor lights its curve up to the level it hears, and shows how far it turns the sound down or up")
{
    Song song;
    const auto device = song.getDevice();
    auto* compressor = device.getProcessor<Compressor>();
    REQUIRE (compressor != nullptr);
    compressor->prepare (48000.0, 24000);

    // What played before the editor opened doesn't show.
    play (*compressor, -6.0f, 4800);
    phazite::ui::CompressorEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    CHECK (editor.getShownReduction() == doctest::Approx (0.0f));
    CHECK (curve.getHeardX() == doctest::Approx (curve.getPosition (0.0f, 0.0f).x));

    // 12 dB over its corner, lit up to -6 dB and turned down as its curve says.
    play (*compressor, -6.0f, 24000);
    editor.refresh();
    CHECK (editor.getShownLevel() == doctest::Approx (-6.0f).epsilon (0.01));
    CHECK (curve.getHeardX() == doctest::Approx (curve.getPosition (curves::axisForDecibels (-6.0f), 0.0f).x).epsilon (0.01));
    CHECK (getDefaultReduction (-6.0f) > 8.0f);
    CHECK (editor.getShownReduction() == doctest::Approx (getDefaultReduction (-6.0f)).epsilon (0.01));
    CHECK (editor.getShownBoost() == doctest::Approx (0.0f));

    // Then, with nothing playing, the meters fall back smoothly.
    editor.refresh();
    CHECK (editor.getShownReduction() == doctest::Approx (getDefaultReduction (-6.0f) - 0.5f).epsilon (0.01));

    // Its curve lifting what is quiet: a quiet level comes out louder, and the meter says how far.
    REQUIRE (curve.applyShape ("lift30"));
    std::vector<float> values;

    for (const auto& parameter : Compressor::info.parameters)
        values.push_back (song.valueOf (parameter.id.data()));

    play (*compressor, -45.0f, 24000, values);
    editor.refresh();
    CHECK (editor.getShownBoost() > 3.0f);
}

TEST_CASE ("Compressing, the history draws what came in as it came in, not as the detector hears it after the input gain")
{
    // Known bug 119: the history drew the detector's level as what came in.
    Song song;
    const auto device = song.getDevice();
    auto* compressor = device.getProcessor<Compressor>();
    REQUIRE (compressor != nullptr);
    compressor->prepare (48000.0, 24000);
    phazite::ui::CompressorEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    editor.refresh(); // it listens from now on, to the compressor's trail
    REQUIRE (compressor->getTrail().isListening());

    // -12 dB comes in, which the input gain turns up 12 dB before the detector hears it.
    auto values = getDefaults();
    auto found = false;

    for (size_t i = 0; i < values.size(); ++i)
    {
        if (Compressor::info.parameters[i].id == "inputGain")
        {
            values[i] = 12.0f;
            found = true;
        }
    }

    REQUIRE (found);
    play (*compressor, -12.0f, 24000, values);
    editor.refresh();
    CHECK (editor.getShownLevel() > -3.0f); // what the detector heard
    CHECK (editor.getHistory().getNewestInput() == doctest::Approx (-12.0f).epsilon (0.01));
}

TEST_CASE ("The compressor's characters are a row of buttons: a click picks one as one undo step, and the one in use is lit")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    editor.refresh();
    CHECK (editor.getCharacterButton (0).getToggleState()); // Clean at first
    CHECK (editor.getCharacterButton (0).getButtonText() == juce::String ("Clean"));
    CHECK (editor.getCharacterButton (4).getButtonText() == juce::String ("Tube"));

    // Opto: a click, one undo step, and its button lit alone.
    phazite::test::Mouse mouse (editor.getCharacterButton (3));
    mouse.click (editor.getCharacterButton (3).getLocalBounds().getCentre());
    CHECK (song.valueOf ("character") == doctest::Approx ((float) Compressor::Character::opto));
    CHECK (song.describeUndo() == juce::String ("Undo Change Character"));
    CHECK (editor.getCharacterButton (3).getToggleState());
    CHECK_FALSE (editor.getCharacterButton (0).getToggleState());

    // Undone, the editor shows Clean again at the ticker's next refresh.
    phazite::undo (*song.song);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getCharacterButton (0).getToggleState());
    CHECK_FALSE (editor.getCharacterButton (3).getToggleState());
}

TEST_CASE ("How far the compressor turns the sound down reads the same for any number of displays, then falls back")
{
    Song song;
    auto* compressor = song.getDevice().getProcessor<Compressor>();
    REQUIRE (compressor != nullptr);
    compressor->prepare (48000.0, 24000);
    const auto* reduction = compressor->getGainReduction();
    REQUIRE (reduction != nullptr);
    CHECK (reduction->get() == doctest::Approx (0.0f));

    // It falls by the clock (devices/core/Clock.h), which stands still here but as far as the test moves it, however long
    // the machine keeps this thread from running.
    phazite::test::HeldClock clock;

    // 12 dB over its corner, turned down as its curve says; reading it takes nothing away from the next reader.
    play (*compressor, -6.0f, 24000);
    const auto first = reduction->get();
    CHECK (first == doctest::Approx (getDefaultReduction (-6.0f)).epsilon (0.02));
    CHECK (juce::exactlyEqual (reduction->get(), first));

    // With nothing played since (a device asleep on silence plays nothing), it falls 15 dB a second, exactly as far as the
    // clock moved, and no lower than none.
    clock.advance (200.0);
    CHECK (reduction->get() == doctest::Approx (first - 3.0f));
    clock.advance (100.0);
    CHECK (reduction->get() == doctest::Approx (first - 4.5f));
    clock.advance (2000.0);
    CHECK (juce::exactlyEqual (reduction->get(), 0.0f));
}

TEST_CASE ("Ducking, the compressor's key is picked over its cuts and Listen: a track chosen there, one undo step, sets it up to duck")
{
    // The owner (2026-11-10): the button in the effect list "should be moved inside of the effect". As the user picks the key:
    // a click on Duck, then on the key, opens its menu (inside the window, as the app's menus open), the arrow keys go down to
    // the kick, and Return.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display

    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::ui::setPopupsInside (window);
    clickMode (editor, Compressor::Mode::duck);

    // Above the sidechain's cuts and Listen: none at first, the compressor hearing its own sound.
    auto* picker = editor.getKeyPicker();
    REQUIRE (picker != nullptr);
    CHECK (picker->isShowing());
    CHECK (picker->getTitle() == juce::String ("Sidechain"));
    CHECK (picker->getButtonText() == juce::String ("None"));

    for (auto* below : { editor.findControlForTests ("keyLowCut"), editor.findControlForTests ("keyHighCut"),
                         static_cast<juce::Component*> (&editor.getListenButton()) })
    {
        REQUIRE (below != nullptr);
        CHECK (picker->getScreenBounds().getBottom() <= below->getScreenBounds().getY());
    }

    // Its menu: None, ticked, then the other tracks, not the bass it is on.
    const auto menu = picker->getMenu();
    const auto* none = phazite::test::findMenuItem (menu, { "None (its own sound)" });
    REQUIRE (none != nullptr);
    CHECK (none->isTicked);
    CHECK (phazite::test::findMenuItem (menu, { "Kick" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Keys" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Bass" }) == nullptr);

    // A click opens it. The kick is then chosen as its item runs: keys reach a menu differently in each system's test window
    // (in CI's sanitizer builds on Linux the menu hadn't taken them yet).
    phazite::test::Mouse mouse (*picker);
    mouse.click (picker->getLocalBounds().getCentre());
    REQUIRE (findMenuWindow (window) != nullptr);
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    CHECK (findMenuWindow (window) == nullptr);
    REQUIRE (phazite::test::runMenuItem (picker->getMenu(), { "Kick" }));
    phazite::test::dispatchPendingMessages();

    // It listens to the kick, set up to duck as it was still as it was made but for its mode, all one undo step; the picker
    // and the history name the kick.
    CHECK (phazite::getSidechainSource (song.context, song.compressor) == song.getTrack (0));
    CHECK (song.describeUndo() == juce::String ("Undo Sidechain from Kick"));
    CHECK (song.valueOf ("threshold") == doctest::Approx (-14.0f));
    CHECK (song.valueOf ("hold") == doctest::Approx (120.0f));
    CHECK (song.valueOf ("release") == doctest::Approx (80.0f));
    CHECK (picker->getButtonText() == juce::String ("Kick"));
    editor.refresh();
    CHECK (editor.getHistory().getKeyName() == juce::String ("Kick"));
    CHECK_FALSE (editor.getHistory().showsReduction()); // what the kick does is the bass's dips
    CHECK (editor.getHistory().getDescription().contains ("Kick, what it listens to"));

    // Compressing, keyed by the kick, the history shows it too; shaping transients, its own sound, the kick kept for when it
    // compresses or ducks again.
    clickMode (editor, Compressor::Mode::compress);
    CHECK (editor.getHistory().getKeyName() == juce::String ("Kick"));
    clickMode (editor, Compressor::Mode::transient);
    CHECK (editor.getHistory().getKeyName().isEmpty());
    CHECK (phazite::getSidechainSource (song.context, song.compressor) == song.getTrack (0));
    clickMode (editor, Compressor::Mode::duck);
    CHECK (editor.getHistory().getKeyName() == juce::String ("Kick"));

    // Undone (the modes' clicks, then the key): none again, at the editor's next look.
    for (int step = 0; step < 4; ++step)
        phazite::undo (*song.song);

    editor.refresh();
    CHECK (picker->getButtonText() == juce::String ("None"));
    CHECK (editor.getHistory().getKeyName().isEmpty());
}

TEST_CASE ("Ducking, the threshold is a line across the history: near it an up-and-down arrow, lit, and a drag moves it, one undo step")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& history = editor.getHistory();
    CHECK_FALSE (history.hasLine()); // compressing, the curve sets the level
    clickMode (editor, Compressor::Mode::duck);
    REQUIRE (history.hasLine());
    CHECK (history.getDescription().contains ("Drag the threshold's line"));

    // On it: an up-and-down arrow, the line lit, and the hint saying what a drag does.
    phazite::test::Mouse mouse (history);
    const auto y = juce::roundToInt (history.getYForLevel (song.valueOf ("threshold")));
    mouse.moveTo ({ 60, history.getHeight() - 4 });
    CHECK_FALSE (history.isLineLit());
    mouse.moveTo ({ 60, y + 2 });
    CHECK (history.isLineLit());
    CHECK (history.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    CHECK (history.getTooltip().contains ("Drag up or down to move the threshold"));

    // Dragged up: the threshold rises, as far as the levels' scale says, one undo step.
    mouse.press ({ 60, y });
    mouse.dragTo ({ 60, y - 20 });
    mouse.release();
    const auto perPixel = 60.0f / (float) (history.getHeight() - 2);
    CHECK (song.valueOf ("threshold") == doctest::Approx (-24.0f + 20.0f * perPixel).epsilon (0.02));
    CHECK (song.describeUndo() == juce::String ("Undo Change Threshold"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("threshold") == doctest::Approx (-24.0f));

    // Back to compressing: no line, and nothing near where it was to light up.
    clickMode (editor, Compressor::Mode::compress);
    CHECK_FALSE (history.hasLine());
    mouse.moveTo ({ 60, y });
    CHECK_FALSE (history.isLineLit());
    CHECK (history.getMouseCursor() == juce::MouseCursor::NormalCursor);
}

TEST_CASE ("The compressor's history shows the last two bars at the song's tempo: 4 s at 120 BPM, 8 s at 60, two bars of 3/4")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& history = editor.getHistory();
    CHECK (history.isShowing());
    phazite::test::checkChildrenApart (editor);

    phazite::setTempo (*song.song, 120.0);
    editor.refresh();
    CHECK (history.getSpanMilliseconds() == doctest::Approx (4000.0));

    phazite::setTempo (*song.song, 60.0);
    editor.refresh();
    CHECK (history.getSpanMilliseconds() == doctest::Approx (8000.0));

    phazite::setTimeSignature (*song.song, { 3, 4 });
    editor.refresh();
    CHECK (history.getSpanMilliseconds() == doctest::Approx (6000.0));

    // Without a key, what it hears is its own sound.
    CHECK (history.getKeyName().isEmpty());
}

namespace
{
// Whether the editor shows one view whole: no pages, no tabs, nothing squeezed, nothing over anything else.
void checkWhole (phazite::ui::CompressorEditor& editor)
{
    auto& layout = editor.getLayout();
    CHECK_FALSE (layout.usesPages());

    for (int column = 0; column < layout.getNumColumns(); ++column)
    {
        CAPTURE (column);
        CHECK_FALSE (layout.usesTabs (column));
    }

    CHECK (phazite::test::findCutControls (editor).isEmpty());
    phazite::test::checkChildrenApart (editor);
}

// Whether the editor shows a control at the left of another, and a picture over a control.
bool isLeftOf (const phazite::ui::CompressorEditor& editor, const char* left, const char* right)
{
    const auto* a = editor.findControlForTests (left);
    const auto* b = editor.findControlForTests (right);
    return a != nullptr && b != nullptr
           && editor.getLocalArea (a, a->getLocalBounds()).getRight() <= editor.getLocalArea (b, b->getLocalBounds()).getX();
}

bool isOver (const phazite::ui::CompressorEditor& editor, const juce::Component& picture, const char* id)
{
    const auto* control = editor.findControlForTests (id);
    return control != nullptr
           && editor.getLocalArea (&picture, picture.getLocalBounds()).getBottom()
                  <= editor.getLocalArea (control, control->getLocalBounds()).getY();
}

bool isMoreButtonShowing (const phazite::ui::CompressorEditor& editor)
{
    return editor.getMoreButton() != nullptr && editor.getMoreButton()->isShowing();
}
} // namespace

TEST_CASE ("In the default dock each of the compressor's modes shows its Main whole: no pages and no tabs, the corner at its right")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    constexpr int dockWidth = 552, dockHeight = 260;
    REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    auto& history = editor.getHistory();

    // Compress: the modes and the characters along the header, More at its right; the curve with its meter and tools beside
    // the history over its knobs, in the order the sound meets them; the corner's Output and Auto Makeup. Its drive and key
    // are its More's.
    CHECK_FALSE (editor.areViewsSideBySide());
    CHECK_FALSE (editor.isMoreView (editor.getShownView()));
    checkWhole (editor);

    for (int mode = 0; mode < 3; ++mode)
        CHECK (editor.getModeTab (mode).isShowing());

    CHECK (editor.getCharacterButton (0).isShowing());
    CHECK (editor.getCharacterButton (0).getParentComponent()->getParentComponent() == editor.getHeader());
    CHECK (isMoreButtonShowing (editor));
    auto& curve = editor.getCurve();
    CHECK (curve.isShowing());
    CHECK (curve.getWidth() >= 120);
    CHECK (curve.getWidth() == curve.getHeight());
    CHECK (history.isShowing());
    CHECK (history.getWidth() >= phazite::ui::GraphTint::minimumWidth);
    CHECK (history.getHeight() >= 96);
    CHECK (editor.getLocalArea (&curve, curve.getLocalBounds()).getRight()
           < editor.getLocalArea (&history, history.getLocalBounds()).getX());

    for (size_t i = 0; i < compressKnobs.size(); ++i)
    {
        CAPTURE (compressKnobs[i]);
        CHECK (shows (editor, compressKnobs[i]));
        CHECK (editor.findControlForTests (compressKnobs[i])->getWidth() >= phazite::ui::compactKnobSize);
        CHECK (isOver (editor, history, compressKnobs[i]));

        if (i + 1 < compressKnobs.size())
            CHECK (isLeftOf (editor, compressKnobs[i], compressKnobs[i + 1]));
    }

    CHECK (isLeftOf (editor, "lookahead", "makeup"));
    CHECK (shows (editor, "autoMakeup"));

    for (const auto* id : compressMore)
    {
        CAPTURE (id);
        CHECK_FALSE (shows (editor, id));
    }

    CHECK_FALSE (editor.getKeyPicker()->isShowing());
    CHECK_FALSE (editor.getHeaderKeyPicker()->isShowing());

    // Duck: its picker in the header, not its characters; the history over its knobs; the corner. The key's cuts and Listen
    // are its More's.
    clickMode (editor, Compressor::Mode::duck);
    CHECK_FALSE (editor.isMoreView (editor.getShownView()));
    checkWhole (editor);
    REQUIRE (editor.getKeyPicker() == editor.getHeaderKeyPicker());
    CHECK (editor.getHeaderKeyPicker()->isShowing());
    CHECK (editor.getHeader()->isParentOf (editor.getHeaderKeyPicker()));
    CHECK_FALSE (editor.getCharacterButton (0).isShowing());
    CHECK (isMoreButtonShowing (editor));
    CHECK (history.isShowing());
    CHECK (history.getWidth() >= 300);
    CHECK (history.getHeight() >= 96);

    for (size_t i = 0; i < duckKnobs.size(); ++i)
    {
        CAPTURE (duckKnobs[i]);
        CHECK (shows (editor, duckKnobs[i]));
        CHECK (isOver (editor, history, duckKnobs[i]));

        if (i + 1 < duckKnobs.size())
            CHECK (isLeftOf (editor, duckKnobs[i], duckKnobs[i + 1]));
    }

    CHECK (shows (editor, "makeup"));
    CHECK_FALSE (shows (editor, "keyLowCut"));
    CHECK_FALSE (editor.getListenButton().isShowing());

    // Transient: the history beside its punch and sustain, large, over its speed and low cut; the corner; no More, no picker.
    clickMode (editor, Compressor::Mode::transient);
    CHECK (editor.isShapingTransients());
    checkWhole (editor);
    CHECK_FALSE (isMoreButtonShowing (editor));
    CHECK_FALSE (editor.getHeaderKeyPicker()->isShowing());
    CHECK (history.isShowing());
    CHECK (history.getWidth() >= 300);
    CHECK (history.getHeight() >= 96);
    CHECK_FALSE (editor.getCurve().isShowing());
    CHECK_FALSE (editor.getListenButton().isShowing());

    for (const auto* id : transientKnobs)
    {
        CAPTURE (id);
        CHECK (shows (editor, id));
        CHECK (editor.findControlForTests (id)->getWidth() >= phazite::ui::compactKnobSize);
    }

    CHECK (editor.findControlForTests ("punch")->getWidth() >= phazite::ui::knobSize); // large
    CHECK (editor.findControlForTests ("sustain")->getWidth() >= phazite::ui::knobSize);
    CHECK (shows (editor, "makeup"));
}

TEST_CASE ("At 1192 by 398 the compressor's Main and More show side by side, its history taking the width")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, 1192, std::max (398, editor.getMinimumHeightAtWidth (1192)));
    CHECK (editor.getHeight() == 398);

    // Compress: its Main and its More, the drive and the key picked over the cuts and Listen; no More button.
    CHECK (editor.areViewsSideBySide());
    checkWhole (editor);
    CHECK_FALSE (isMoreButtonShowing (editor));

    for (const auto* id : compressMore)
    {
        CAPTURE (id);
        CHECK (shows (editor, id));
    }

    CHECK (editor.getKeyPicker()->isShowing());
    CHECK (editor.getListenButton().isShowing());
    CHECK (editor.getHistory().getWidth() > editor.getCurve().getWidth());

    // Duck: its More, the cuts and Listen; the picker in the header alone.
    clickMode (editor, Compressor::Mode::duck);
    CHECK (editor.areViewsSideBySide());
    checkWhole (editor);

    for (const auto* id : duckMore)
    {
        CAPTURE (id);
        CHECK (shows (editor, id));
    }

    CHECK (editor.getListenButton().isShowing());
    CHECK (editor.getHeaderKeyPicker()->isShowing());
    auto pickersShown = 0;

    for (const auto* picker : phazite::test::findAll<phazite::ui::SidechainButton> (editor))
        pickersShown += picker->isShowing() ? 1 : 0;

    CHECK (pickersShown == 1);

    // Transient: its Main alone, its history the widest part.
    clickMode (editor, Compressor::Mode::transient);
    checkWhole (editor);
    CHECK (editor.getHistory().getWidth() > editor.getWidth() / 2);
}

TEST_CASE ("At a third of the dock the compressor's modes and characters are lists in its header: a choice there is one undo "
           "step, and an Undo shows in the views and the lists")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, 552 / 3, 272);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    REQUIRE (editor.getHeader() != nullptr);

    const auto findList = [&editor] (const juce::String& title) -> juce::ComboBox*
    {
        for (auto* list : phazite::test::findAll<juce::ComboBox> (*editor.getHeader()))
            if (list->isShowing() && list->getTitle() == title)
                return list;

        return nullptr;
    };

    auto* modes = findList ("Mode");
    auto* characters = findList ("Character");
    REQUIRE (modes != nullptr);
    REQUIRE (characters != nullptr);
    CHECK_FALSE (editor.getModeTabs()->isShowing());
    REQUIRE (editor.getShownMode() == (int) Compressor::Mode::compress);
    song.song->getHistory().clear();

    // Duck from the list: one step, Duck's views.
    modes->setSelectedItemIndex ((int) Compressor::Mode::duck, juce::sendNotificationSync);
    phazite::test::dispatchPendingMessages();
    CHECK (song.describeUndo() == juce::String ("Undo Change Mode"));
    CHECK (editor.getShownMode() == (int) Compressor::Mode::duck);
    CHECK (editor.isDucking());

    // Undone: Compress's views again, at the next tick, though the tabs that follow the mode are hidden.
    phazite::undo (*song.song);
    ticker.tickNow();
    CHECK_FALSE (song.song->getHistory().canUndo());
    CHECK (editor.getShownMode() == (int) Compressor::Mode::compress);
    CHECK_FALSE (editor.isDucking());
    CHECK (modes->getSelectedItemIndex() == (int) Compressor::Mode::compress);

    // A character from its list, undone: the list shows the one before.
    characters = findList ("Character");
    REQUIRE (characters != nullptr);
    const auto before = characters->getSelectedItemIndex();
    const auto other = before == 0 ? 1 : 0;
    characters->setSelectedItemIndex (other, juce::sendNotificationSync);
    CHECK (song.valueOf ("character") == doctest::Approx ((float) other));
    CHECK (song.describeUndo() == juce::String ("Undo Change Character"));
    phazite::undo (*song.song);
    ticker.tickNow();
    CHECK (song.valueOf ("character") == doctest::Approx ((float) before));
    CHECK (characters->getSelectedItemIndex() == before);
}

TEST_CASE ("At a third of the dock Compress's pages' bar shows the Curve and the Timing, both in it, and the Timing's page the "
           "History and the Controls under tabs")
{
    // The app's look in its font, Inter, by which the bar measures its tabs as the window draws them; JUCE's cache of typefaces
    // emptied as it is set and unset, as a case before may have filled it with the system's font for the same family.
    phazite::ui::LookAndFeel lookAndFeel { phazite::test::getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile (
        "resources/fonts/Inter") };
    REQUIRE (lookAndFeel.hasInter());
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    juce::Typeface::clearTypefaceCache();
    const juce::ScopeGuard noLook { []
                                    {
                                        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
                                        juce::Typeface::clearTypefaceCache();
                                    } };
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, 552 / 3, 272);
    REQUIRE (editor.getShownMode() == (int) Compressor::Mode::compress);
    auto& layout = editor.getLayout();
    REQUIRE (layout.usesPages());
    REQUIRE (layout.getNumPages() == 2);
    CHECK (layout.getPageName (0) == juce::String ("Curve"));
    CHECK (layout.getPageName (1) == juce::String ("Timing"));

    // Both in the bar, neither in its More button's menu: the mode's curve one click away, beside a name short enough for it.
    CHECK (layout.getNumPagesInBar() == 2);
    CHECK ((layout.getMorePagesButton() == nullptr || ! layout.getMorePagesButton()->isShowing()));

    layout.showPage (1);
    REQUIRE (layout.usesTabs (1));
    REQUIRE (layout.getPartTab (1, 0) != nullptr);
    REQUIRE (layout.getPartTab (1, 1) != nullptr);
    CHECK (layout.getPartTab (1, 0)->getButtonText() == juce::String ("History"));
    CHECK (layout.getPartTab (1, 1)->getButtonText() == juce::String ("Controls"));
}

TEST_CASE ("In the default dock the compressor's curve keeps its menu button alone, Freeze and Snap in its menu; wider, their "
           "buttons beside it")
{
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, 552, 260);
    const auto tools = phazite::test::findAll<phazite::ui::DynamicsCurveTools> (editor);
    REQUIRE (tools.size() == 1);
    auto& shown = *tools.getFirst();
    REQUIRE (shown.isShowing());

    CHECK (shown.isCompact());
    CHECK (shown.getMenuButton().isShowing());
    CHECK_FALSE (shown.getFreezeButton().isShowing());
    CHECK_FALSE (shown.getSnapButton().isShowing());
    auto menu = shown.getMenu();
    CHECK (phazite::test::findMenuItem (menu, { shown.getFreezeButton().getTitle() }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { shown.getSnapButton().getTitle() }) != nullptr);

    // At a 1920 by 1080 window's dock, the buttons, and the menu without them.
    editor.setSize (1192, 398);
    CHECK_FALSE (shown.isCompact());
    CHECK (shown.getFreezeButton().isShowing());
    CHECK (shown.getSnapButton().isShowing());
    menu = shown.getMenu();
    CHECK (phazite::test::findMenuItem (menu, { shown.getFreezeButton().getTitle() }) == nullptr);
}

TEST_CASE ("The compressor's corner is every mode's: Output and Auto Makeup faint and still where they do nothing, their menus "
           "opening, and as the mode is undone")
{
    const phazite::test::ScopedDisplay display;
    Song song;
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, 552, 260);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto* output = editor.findControlForTests ("makeup");
    auto* autoMakeup = editor.findControlForTests ("autoMakeup");
    REQUIRE (output != nullptr);
    REQUIRE (autoMakeup != nullptr);
    REQUIRE (editor.getCorner() != nullptr);
    CHECK (editor.getCorner()->getContent (0, 0)->isParentOf (output));
    CHECK (editor.getCorner()->getContent (0, 0)->isParentOf (autoMakeup));

    // Auto Makeup's tooltip names it once, then says what it does.
    auto* autoTip = dynamic_cast<juce::TooltipClient*> (autoMakeup);
    REQUIRE (autoTip != nullptr);
    CHECK (autoTip->getTooltip().startsWith ("Auto Makeup: Turns the sound up after the curve"));
    CHECK_FALSE (autoTip->getTooltip().contains ("Auto Makeup: Auto Makeup"));

    // In each mode, whether each does something: both compressing, neither ducking, the Output alone shaping transients.
    const auto check = [&] (bool outputActs, bool autoActs)
    {
        CAPTURE (song.valueOf ("mode"));
        ticker.tickNow();
        CHECK (output->isShowing());
        CHECK (autoMakeup->isShowing());
        CHECK ((output->getAlpha() < 1.0f) != outputActs);
        CHECK ((autoMakeup->getAlpha() < 1.0f) != autoActs);
        CHECK (output->getWantsKeyboardFocus() == outputActs);

        // Still, not disabled: a disabled control would take no right-click, and so show no menu.
        CHECK (output->isEnabled());
        CHECK (autoMakeup->isEnabled());
    };

    check (true, true);
    clickMode (editor, Compressor::Mode::duck);
    check (false, false);

    // Ducking, a drag on the Output changes nothing, and a right-click there still opens its menu.
    const auto before = song.valueOf ("makeup");
    const auto centre = editor.getLocalArea (output, output->getLocalBounds()).getCentre();
    phazite::test::Mouse mouse (editor);
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -40));
    mouse.release();
    CHECK (song.valueOf ("makeup") == doctest::Approx (before));
    CHECK (song.describeUndo() == juce::String ("Undo Change Mode"));
    mouse.pause();
    mouse.click (centre, juce::ModifierKeys::rightButtonModifier);
    CHECK ((juce::Component::getCurrentlyModalComponent() != nullptr || ! juce::Process::isForegroundProcess()));
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();

    clickMode (editor, Compressor::Mode::transient);
    check (true, false);

    // Undone, Duck's again, then Compress's.
    phazite::undo (*song.song);
    check (false, false);
    phazite::undo (*song.song);
    check (true, true);
    CHECK_FALSE (editor.isDucking());
}

TEST_CASE ("Shaping transients, the compressor's history shows its gain up and down about its middle, and no key")
{
    Song song;
    phazite::setSidechainSource (song.context, song.compressor, song.getTrack (0));
    song.song->getHistory().clear();
    phazite::ui::CompressorEditor editor (song.getDevice(), &song.context, song.compressor);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& history = editor.getHistory();

    // Compressing, keyed by the kick: the kick as a line in its colour, named, and how far it turned down from the top no
    // more.
    phazite::test::dispatchPendingMessages();
    editor.refresh();
    REQUIRE (Compressor::getMode (song.valueOf ("mode")) == Compressor::Mode::duck); // set up to duck as it was made
    clickMode (editor, Compressor::Mode::compress);
    editor.refresh();
    CHECK (history.getKeyName() == juce::String ("Kick"));
    CHECK_FALSE (history.showsReduction());
    CHECK_FALSE (history.showsGainAroundMiddle());

    // Transient: no key, its gain about the middle; a click on its tab one undo step.
    clickMode (editor, Compressor::Mode::transient);
    CHECK (song.valueOf ("mode") == doctest::Approx ((float) Compressor::Mode::transient));
    CHECK (song.describeUndo() == juce::String ("Undo Change Mode"));
    editor.refresh();
    CHECK (history.getKeyName().isEmpty());
    CHECK (history.showsGainAroundMiddle());

    // Turning a hit up: a reading below 0, as far as it turned up.
    auto* compressor = song.getDevice().getProcessor<Compressor>();
    REQUIRE (compressor != nullptr);
    compressor->prepare (48000.0, 4800);
    auto values = getDefaults();
    values[Compressor::mode] = (float) Compressor::Mode::transient;
    values[Compressor::punch] = 1.0f;
    juce::AudioBuffer<float> buffer (2, 4800);
    buffer.clear();

    for (int i = 2400; i < 4800; ++i)
        for (int channel = 0; channel < 2; ++channel)
            buffer.setSample (channel, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 200.0 * i / 48000.0));

    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = 4800;
    block.parameters = values;
    compressor->process (block);
    editor.refresh();
    auto furthestUp = 0.0f;

    for (int i = 0; i < history.getNumReadings(); ++i)
        furthestUp = std::min (furthestUp, history.getReduction (i));

    CHECK (furthestUp < -10.0f);
    CHECK (editor.getShownBoost() > 10.0f);
}

TEST_CASE ("The compressor's curve shows levels evenly in decibels, -60 to +12 dB both ways: a point at -30 dB is as easy to take")
{
    // Even in decibels, from -60 dB (out there, silence) to the axes' top, +12 dB, as the curve's own axes are
    // (devices/dynamics/DynamicsCurve.h): a quiet point is not squeezed into the corner.
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    const auto decibelsOf = [&song] (const char* id) { return juce::Decibels::gainToDecibels (curves::fromAxis (song.valueOf (id))); };
    const auto bottomLeft = curve.getPosition (0.0f, 0.0f), topRight = curve.getPosition (1.0f, 1.0f);
    const auto width = topRight.x - bottomLeft.x, height = bottomLeft.y - topRight.y;
    const auto top = 20.0f * std::log10 (curves::fromAxis (1.0f));
    const auto shareOf = [top] (float decibels) { return (decibels + 60.0f) / (top + 60.0f); };
    CHECK (top == doctest::Approx (12.04f).epsilon (0.001));

    REQUIRE (curve.setPointLevels (1, "-30, -30"));
    editor.refresh();
    const auto point = curve.getPointPosition (1);
    CHECK ((point.x - bottomLeft.x) / width == doctest::Approx (shareOf (-30.0f)).epsilon (0.001));
    CHECK ((bottomLeft.y - point.y) / height == doctest::Approx (shareOf (-30.0f)).epsilon (0.001));
    CHECK (curve.getPosition (curves::axisForDecibels (0.0f), 0.0f).x - bottomLeft.x == doctest::Approx (shareOf (0.0f) * width));
    CHECK (curve.getPosition (curves::axisForDecibels (-72.0f), 0.0f).x == doctest::Approx (bottomLeft.x)); // under -60: the edge

    // A drag of it a tenth of the way across moves it a tenth of the scale in, through the same scale; Snap off, so that it lands where it is
    // dragged; Shift keeps it level.
    curve.snaps = false;
    phazite::test::Mouse mouse (curve);
    mouse.press (point.roundToInt(), juce::ModifierKeys::shiftModifier);
    mouse.dragTo (point.roundToInt() + juce::Point<int> (juce::roundToInt (0.1f * width), 0));
    mouse.release();
    const auto moved = (float) juce::roundToInt (0.1f * width) / width * (top + 60.0f);
    CHECK (decibelsOf ("point2X") == doctest::Approx (-30.0f + moved).epsilon (0.01));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-30.0f).epsilon (1.0e-4));
    phazite::undo (*song.song);
    editor.refresh();

    // Snap: dragged near the -24 dB line, it goes onto it, exactly.
    curve.snaps = true;
    mouse.pause();
    const auto onLine = curve.getPosition (curves::axisForDecibels (-24.0f), curves::axisForDecibels (-30.0f));
    mouse.press (curve.getPointPosition (1).roundToInt());
    mouse.dragTo ((onLine + juce::Point<float> (2.0f, 0.0f)).roundToInt());
    mouse.release();
    CHECK (decibelsOf ("point2X") == doctest::Approx (-24.0f).epsilon (1.0e-4));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-30.0f).epsilon (1.0e-4));
}

TEST_CASE ("The compressor's curve by numbers: its corner reads a point and its line's ratio, typed levels and the arrows move it")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    const auto decibelsOf = [&song] (const char* id) { return juce::Decibels::gainToDecibels (curves::fromAxis (song.valueOf (id))); };

    // The default curve's corner at -18 dB, as numbers, and the line that leaves it, 4:1 to the end; from the bottom left
    // corner (in -60 dB, out -60 dB: the compressor plays -60 dB and under with the gain just over the bottom, where the line
    // rises), level in level out.
    CHECK (curve.describePoint (1) == juce::String ("In -18.0 dB, Out -18.0 dB"));
    CHECK (curve.describeRatio (1) == juce::String ("4.0:1"));
    CHECK (curve.describePoint (0) == juce::String ("In -60.0 dB, Out -60.0 dB"));
    CHECK (curve.describeRatio (0) == juce::String ("1.0:1"));
    CHECK (curve.describeRatio (curve.getCount() - 1).isEmpty()); // the last point: no line leaves it

    // Under the pointer, the corner reads it.
    CHECK (curve.getReadout().isEmpty());
    phazite::test::Mouse mouse (curve);
    mouse.moveTo (curve.getPointPosition (1).roundToInt());
    CHECK (curve.getReadout() == juce::String ("In -18.0 dB, Out -18.0 dB\n4.0:1"));

    // Ratios: a line that expands, a limit, a gate; and one that lifts quiet levels, 2:1 as it rises.
    REQUIRE (curve.applyShape ("lift30")); // from -60 dB in, -45 out, to -30 dB both
    editor.refresh();
    CHECK (curve.describeRatio (0) == juce::String ("2.0:1"));
    REQUIRE (curve.applyShape ("expand24")); // from -42 dB in, silence out, to -24 dB both
    editor.refresh();
    CHECK (curve.describeRatio (1) == juce::String ("1:2.0"));
    REQUIRE (curve.applyShape ("limitAt0"));
    editor.refresh();
    CHECK (curve.describeRatio (1) == juce::String ("Limit"));
    REQUIRE (curve.applyShape ("gate40"));
    editor.refresh();
    CHECK (curve.describeRatio (1) == juce::String ("Gate"));
    REQUIRE (curve.applyShape ("compress4To1"));
    editor.refresh();

    // Type Values...: "in, out" in decibels, exactly, one undo step named as a drag's; the curve's end its level out alone.
    REQUIRE (curve.setPointLevels (1, "-24, -20 dB"));
    CHECK (decibelsOf ("point2X") == doctest::Approx (-24.0f).epsilon (1.0e-4));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-20.0f).epsilon (1.0e-4));
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));
    phazite::undo (*song.song);
    editor.refresh();
    CHECK (decibelsOf ("point2X") == doctest::Approx (-18.0f).epsilon (1.0e-4));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-18.0f).epsilon (1.0e-4));
    const auto last = curve.getCount() - 1;
    REQUIRE (last == 2);
    REQUIRE (curve.setPointLevels (last, "-3"));
    CHECK (song.valueOf ("point3X") == doctest::Approx (1.0f));
    CHECK (decibelsOf ("point3Y") == doctest::Approx (-3.0f).epsilon (1.0e-4));
    CHECK_FALSE (curve.setPointLevels (1, "loud"));
    CHECK_FALSE (curve.setPointLevels (1, "-12")); // a point between needs both
    phazite::undo (*song.song);
    editor.refresh();

    // From its menu, the field over the point, with its levels: Enter moves it.
    curve.typeValues (1);
    auto* field = curve.getValuesField();
    REQUIRE (field != nullptr);
    CHECK (field->getText() == juce::String ("-18.0, -18.0"));
    field->setText ("-30, -28");
    field->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (decibelsOf ("point2X") == doctest::Approx (-30.0f).epsilon (1.0e-4));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-28.0f).epsilon (1.0e-4));
    phazite::undo (*song.song);
    editor.refresh();

    // The keyboard: Tab reaches it; Right chooses the next point, and with Ctrl the arrows move it a tenth of a decibel, with
    // Shift a decibel; a run of presses is one undo step, which the next choice ends.
    CHECK (curve.getWantsKeyboardFocus());
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (curve.getChosenPoint() == 0);
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (curve.getChosenPoint() == 1);
    const auto before = song.describeUndo();
    curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0));
    CHECK (decibelsOf ("point2X") == doctest::Approx (-17.9f).epsilon (1.0e-3));
    curve.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0));
    curve.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-16.0f).epsilon (1.0e-3));
    CHECK (decibelsOf ("point2X") == doctest::Approx (-17.9f).epsilon (1.0e-3));
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey))); // chooses the first point: the run ends
    CHECK (curve.getChosenPoint() == 0);
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));
    CHECK (song.describeUndo() != before);
    phazite::undo (*song.song);
    editor.refresh();
    CHECK (decibelsOf ("point2X") == doctest::Approx (-18.0f).epsilon (1.0e-4));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-18.0f).epsilon (1.0e-4));
    CHECK (song.describeUndo() == before);
}

TEST_CASE ("The compressor's curve reads its bottom as the compressor plays it, and a level typed there is what was typed")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    const auto decibelsOf = [&song] (const char* id) { return juce::Decibels::gainToDecibels (curves::fromAxis (song.valueOf (id))); };
    const auto out = [&curve] (int point) { return curve.describePoint (point).fromFirstOccurrenceOf ("Out ", false, false); };

    // At the bottom left, where a line rises, the compressor plays -60 dB as -60 dB: no silence beside a 1.0:1 line.
    CHECK (out (0) == juce::String ("-60.0 dB"));
    CHECK (curve.describeRatio (0) == juce::String ("1.0:1"));

    // There, -60 or under typed is what it plays already: no change, and no undo step.
    const auto before = song.describeUndo();

    for (const auto* typed : { "-60", "-70 dB" })
    {
        CAPTURE (typed);
        REQUIRE (curve.setPointLevels (0, typed));
        editor.refresh();
        CHECK (song.valueOf ("point1Y") == 0.0f);
        CHECK (song.describeUndo() == before);
        CHECK (out (0) == juce::String ("-60.0 dB"));
    }

    // A gate's floor, along the bottom: silence, at its corner and where the floor ends.
    REQUIRE (curve.applyShape ("gate40"));
    editor.refresh();
    CHECK (out (0) == juce::String ("silence"));
    CHECK (out (1) == juce::String ("silence"));
    REQUIRE (curve.applyShape ("compress4To1"));
    editor.refresh();

    // Typed at the point between: -60 is -60 dB, played as a level; -59.9 is -59.9 dB; silence is silence.
    REQUIRE (curve.setPointLevels (1, "-30, -60"));
    editor.refresh();
    CHECK (out (1) == juce::String ("-60.0 dB"));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-60.0f).epsilon (1.0e-3));
    REQUIRE (curve.setPointLevels (1, "-30, -59.9"));
    editor.refresh();
    CHECK (out (1) == juce::String ("-59.9 dB"));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-59.9f).epsilon (1.0e-3));
    REQUIRE (curve.setPointLevels (1, "-30, silence"));
    editor.refresh();
    CHECK (out (1) == juce::String ("silence"));
    CHECK (song.valueOf ("point2Y") == 0.0f);

    // Silence is read in any case, and as -inf or inf, as it was before its word came from the strings table.
    for (const auto* typed : { "-30, -inf", "-30, inf", "-30, SILENCE", "-30, -INF" })
    {
        CAPTURE (typed);
        REQUIRE (curve.setPointLevels (1, "-30, -30"));
        REQUIRE (curve.setPointLevels (1, typed));
        CHECK (song.valueOf ("point2Y") == 0.0f);
    }

    // Typed at the curve's start: -60 and -59.9 as typed; silence leaves it at the bottom, which the compressor plays as -60
    // dB where the line rises from it, and the corner says so.
    REQUIRE (curve.setPointLevels (1, "-18, -18"));
    REQUIRE (curve.setPointLevels (0, "-59.9"));
    editor.refresh();
    CHECK (out (0) == juce::String ("-59.9 dB"));
    REQUIRE (curve.setPointLevels (0, "-60"));
    editor.refresh();
    CHECK (out (0) == juce::String ("-60.0 dB"));
    REQUIRE (curve.setPointLevels (0, "silence"));
    editor.refresh();
    CHECK (song.valueOf ("point1Y") == 0.0f);
    CHECK (out (0) == juce::String ("-60.0 dB"));
}

TEST_CASE ("The compressor's curve by keys, as a user presses them: Tab reaches it, and a key not its own ends a run of presses")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();

    // Tab from the characters' first button, through the window's focus traversal, reaches the curve.
    editor.getCharacterButton (0).grabKeyboardFocus();
    REQUIRE (editor.getCharacterButton (0).hasKeyboardFocus (false));

    for (int i = 0; i < 40 && ! curve.hasKeyboardFocus (false); ++i)
        window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));

    REQUIRE (curve.hasKeyboardFocus (false));

    // Right chooses the corner, Ctrl and Up moves it; a key that isn't the curve's ends the run, a step of its own, there and
    // then (the next key's action, Delete say, landed in it).
    window.pressKey (juce::KeyPress (juce::KeyPress::rightKey));
    REQUIRE (curve.getChosenPoint() == 1);
    window.pressKey (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::commandModifier, 0));
    CHECK (phazite::Gesture::isInProgress (*song.song));
    window.pressKey (juce::KeyPress ('a'));
    CHECK_FALSE (phazite::Gesture::isInProgress (*song.song));
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));
    CHECK (juce::Decibels::gainToDecibels (curves::fromAxis (song.valueOf ("point2Y"))) == doctest::Approx (-17.9f).epsilon (1.0e-3));
}

TEST_CASE ("Type Values reads a decimal comma where it can't be mistaken, and says why it refuses what it can't read")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    const auto decibelsOf = [&song] (const char* id) { return juce::Decibels::gainToDecibels (curves::fromAxis (song.valueOf (id))); };
    const auto last = curve.getCount() - 1;

    // An end's "-3,5" is -3.5 dB; a point between's "-18,5, -12" is -18.5 in and -12 out; "-20;-14" and "-20 -14" alike.
    REQUIRE (last == 2);
    REQUIRE (curve.setPointLevels (last, "-3,5"));
    CHECK (decibelsOf ("point3Y") == doctest::Approx (-3.5f).epsilon (1.0e-4));
    REQUIRE (curve.setPointLevels (1, "-18,5, -12"));
    CHECK (decibelsOf ("point2X") == doctest::Approx (-18.5f).epsilon (1.0e-4));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-12.0f).epsilon (1.0e-4));
    REQUIRE (curve.setPointLevels (1, "-20;-14"));
    CHECK (decibelsOf ("point2Y") == doctest::Approx (-14.0f).epsilon (1.0e-4));
    REQUIRE (curve.setPointLevels (1, "-21 -15 dB"));
    CHECK (decibelsOf ("point2X") == doctest::Approx (-21.0f).epsilon (1.0e-4));
    CHECK (curve.getRefusal().isEmpty());

    // What it can't read: refused, the point where it was, and why, in the curve's corner.
    CHECK_FALSE (curve.setPointLevels (1, "-12"));
    CHECK (curve.getRefusal().contains ("in and out"));
    CHECK (curve.getReadout() == curve.getRefusal());
    CHECK_FALSE (curve.setPointLevels (1, "loud, -12"));
    CHECK (curve.getRefusal().contains ("\"loud\" isn't a level"));
    CHECK_FALSE (curve.setPointLevels (last, "-3, -4"));
    CHECK (curve.getRefusal().contains ("level out alone"));

    // A number alone, its sign, a decimal point or comma, and "dB": "1e3" isn't +13 dB, nor "abc5" 5 dB.
    for (const auto* text : { "1e3, -12", "abc5, -12", "-18, 5x", "--18, -12", "-1.8.5, -12" })
    {
        CAPTURE (text);
        CHECK_FALSE (curve.setPointLevels (1, text));
        CHECK (curve.getRefusal().contains ("isn't a level"));
    }

    // The refusal shows until the next edit or move of the pointer: a key press is one.
    curve.keyPressed (juce::KeyPress ('a'));
    CHECK (curve.getRefusal().isEmpty());
    CHECK (curve.getReadout().isEmpty());
    CHECK (decibelsOf ("point2X") == doctest::Approx (-21.0f).epsilon (1.0e-4));
    REQUIRE (curve.setPointLevels (1, "-18, -18"));
    CHECK (curve.getRefusal().isEmpty());
}

TEST_CASE ("Every level the compressor's curve shows types back into Type Values as the same level, its unit as shown")
{
    namespace levels = phazite::text::ui::devices::dynamicsCurve::levels;
    namespace units = phazite::text::units;
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    const auto decibelsOf = [&song] (const char* id) { return juce::Decibels::gainToDecibels (curves::fromAxis (song.valueOf (id))); };
    const auto last = curve.getCount() - 1;
    REQUIRE (last == 2);

    // The corner's levels (describePoint()): each a number to a tenth and the unit, or silence; typed back, in the case shown
    // and in lower case, they are the levels again.
    struct Levels
    {
        const char *in, *out;
        float inDecibels, outDecibels;
    };

    for (const auto& typed : { Levels { "-21.0", "-15.0", -21.0f, -15.0f }, Levels { "-3.5", "-0.5", -3.5f, -0.5f },
                               Levels { "-40.0", "-59.9", -40.0f, -59.9f } })
    {
        CAPTURE (typed.in);
        REQUIRE (curve.setPointLevels (1, juce::String (typed.in) + ", " + typed.out));
        const juce::String shownIn (units::decibels (std::string_view (typed.in)));
        const juce::String shownOut (units::decibels (std::string_view (typed.out)));
        REQUIRE (curve.describePoint (1) == juce::String (levels::inAndOut (shownIn, shownOut)));

        for (const auto& back : { shownIn + ", " + shownOut, (shownIn + ", " + shownOut).toLowerCase() })
        {
            CAPTURE (back);
            REQUIRE (curve.setPointLevels (1, "-30, -30"));
            REQUIRE (curve.setPointLevels (1, back));
            CHECK (decibelsOf ("point2X") == doctest::Approx (typed.inDecibels).epsilon (1.0e-3));
            CHECK (decibelsOf ("point2Y") == doctest::Approx (typed.outDecibels).epsilon (1.0e-3));
        }
    }

    // Silence out, as the corner shows it.
    REQUIRE (curve.setPointLevels (1, "-30, silence"));
    const juce::String silence (levels::silence);
    const juce::String shownIn (units::decibels (std::string_view ("-30.0")));
    REQUIRE (curve.describePoint (1) == juce::String (levels::inAndOut (shownIn, silence)));
    REQUIRE (curve.setPointLevels (1, "-30, -30"));
    REQUIRE (curve.setPointLevels (1, shownIn + ", " + silence));
    CHECK (song.valueOf ("point2Y") == 0.0f);

    // The levels a handle's tooltip shows (graph::formatDecibels(), "+3.0 dB", "-18 dB"), typed at the curve's end.
    for (const auto decibels : { -18.0f, -3.5f, 0.0f })
    {
        CAPTURE (decibels);
        const auto shown = phazite::ui::graph::formatDecibels (decibels);
        REQUIRE (curve.setPointLevels (last, "-30"));
        REQUIRE (curve.setPointLevels (last, shown));
        CHECK (decibelsOf ("point3Y") == doctest::Approx (decibels).epsilon (1.0e-3));
    }
}

TEST_CASE ("The Attack and the Release say what they do: compressing, to a gate, which closes at one and opens at the other")
{
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    const auto tooltipOf = [&editor] (const char* id)
    {
        auto* client = dynamic_cast<juce::SettableTooltipClient*> (editor.findControlForTests (id));
        REQUIRE (client != nullptr);
        return client->getTooltip();
    };

    // Word for word: what each does (the parameter's help) before its range.
    const juce::String howToTurn ("Drag up or down, or click it and type a value; double-click for where it started, or right-click to "
                                  "automate or modulate it");
    CHECK (tooltipOf ("attack")
           == "Attack: how fast the gain goes down: a compressor gripping, a gate closing. From 0.10 ms to 200 ms, 10.0 ms at first. "
                  + howToTurn);
    CHECK (tooltipOf ("release")
           == "Release: how fast the gain comes back: a compressor letting go, a gate opening. From 0.10 ms to 2.00 s, 120 ms at first. "
                  + howToTurn);
    const auto menu = editor.getCurve().isShowing() ? phazite::ui::DynamicsCurveTools (editor.getCurve()).getMenu() : juce::PopupMenu();
    CHECK (phazite::test::findMenuItem (menu, { "Shapes", "Gates: the Attack closes them, the Release opens them" }) != nullptr);

    // Ducking, the gate isn't drawn: the Attack says its range alone, and the Release what Duck does with a short one.
    clickMode (editor, Compressor::Mode::duck);
    REQUIRE (editor.isDucking());
    CHECK (tooltipOf ("attack") == "Attack: from 0.10 ms to 200 ms, 10.0 ms at first. " + howToTurn);
    CHECK (tooltipOf ("release")
           == "Release: the time the sound takes to come back, 1 ms at least while it ducks (a shorter one, which a gate in Compress "
              "may have, comes back over 1 ms here, so that the whole depth doesn't click back). From 0.10 ms to 2.00 s, "
              "120 ms at first. "
                  + howToTurn);
}

TEST_CASE ("Five notches of the wheel on the Look-Ahead are one undo step and one new plan, after the burst ends (known bug 201)")
{
    // The Look-Ahead's latency is the plan's: a plan at each notch remade the compressor at each, a gap in the sound each time.
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto* knob = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("lookahead"));
    REQUIRE (knob != nullptr);
    REQUIRE (knob->isShowing());

    // A value set by hand already: the first adds the device's values, a plan of its own (PerformanceGateTests.cpp).
    song.getDevice().getParameter ("attack").setValue (20.0f);
    song.song->getHistory().clear();
    phazite::test::PlanCounter plans (song.context);
    plans.take();
    phazite::test::UndoCheck undo (*song.song);
    const auto before = song.valueOf ("lookahead");

    undo.check ("five notches of the wheel",
                [&]
                {
                    phazite::test::Mouse mouse (*knob);
                    auto last = before;

                    // The value and its text follow each notch at once, and no plan comes while the burst goes on.
                    for (int notch = 0; notch < 5; ++notch)
                    {
                        CAPTURE (notch);
                        mouse.wheel (knob->getLocalBounds().getCentre(), (float) phazite::ui::wheelNotch);
                        const auto now = song.valueOf ("lookahead");
                        CHECK (now > last);
                        CHECK (knob->getValue() == doctest::Approx (now));
                        CHECK (knob->getTextFromValue (knob->getValue()) == knob->getTextFromValue (now));
                        CHECK (plans.take() == 0);
                        last = now;
                    }

                    phazite::ui::WheelBurst::endAll();
                    CHECK_FALSE (phazite::Gesture::isInProgress (*song.song));
                    CHECK (plans.take() == 1);
                });

    CHECK (undo.getNumSteps() == 1);
    CHECK (song.describeUndo() == juce::String ("Undo Change Look-Ahead"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("lookahead") == doctest::Approx (before));
}

TEST_CASE ("The wheel on a knob that joined the curve's run of arrow presses, turned on past the run's end, is a step of its own")
{
    // A reviewer, of setValueSetByHand()'s assertion: a burst of the wheel begun during a run of arrow presses on the curve
    // joins the run's step; the run ended (half a second after its last press, or as another point is chosen), the knob still
    // counted as joined, and what its next notches set went into no step (the assertion; before it, the step made last).
    Song song;
    phazite::ui::CompressorEditor editor ((song.getDevice()));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& curve = editor.getCurve();
    auto* knob = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("lookahead"));
    REQUIRE (knob != nullptr);
    REQUIRE (knob->isShowing());
    const auto before = song.describeUndo();
    const auto pointBefore = song.valueOf ("point2X");
    const auto lookaheadBefore = song.valueOf ("lookahead");
    phazite::test::Mouse mouse (*knob);
    const auto notch = [&] { mouse.wheel (knob->getLocalBounds().getCentre(), (float) phazite::ui::wheelNotch); };

    // The middle point moved by a key, the run open; a notch of the wheel, which joins it.
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    REQUIRE (curve.getChosenPoint() == 1);
    curve.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0));
    const auto pointMoved = song.valueOf ("point2X");
    CHECK (pointMoved > pointBefore);
    notch();
    const auto lookaheadJoined = song.valueOf ("lookahead");
    CHECK (lookaheadJoined > lookaheadBefore);

    // The run ends (another point chosen ends it as its rest does); the wheel turns on, then rests.
    CHECK (curve.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK_FALSE (phazite::Gesture::isInProgress (*song.song));
    notch();
    notch();
    const auto lookaheadAfter = song.valueOf ("lookahead");
    CHECK (lookaheadAfter > lookaheadJoined);
    phazite::ui::WheelBurst::endAll();
    CHECK_FALSE (phazite::Gesture::isInProgress (*song.song));

    // One Undo for each step, each named: the notches after the run's end, then the run with the notch that joined it.
    CHECK (song.describeUndo() == juce::String ("Undo Change Look-Ahead"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("lookahead") == doctest::Approx (lookaheadJoined));
    CHECK (song.valueOf ("point2X") == doctest::Approx (pointMoved));
    CHECK (song.describeUndo() == juce::String ("Undo Move Point"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("lookahead") == doctest::Approx (lookaheadBefore));
    CHECK (song.valueOf ("point2X") == doctest::Approx (pointBefore));
    CHECK (song.describeUndo() == before);
}
