// SPDX-License-Identifier: AGPL-3.0-or-later
// The drum sampler's editor (src/ui/devices/DrumSamplerEditor.h): its pads, sixteen of 128 at a time, which play and select,
// the map of them all, which shows others, the selected pad's controls, its sound drawn with its envelope's handles, and
// sounds dropped on pads; its Main whole at the default dock with More beside it wider, its layers' words whole at every
// width, the kit's name in the header on every page, the Kit Level a knob alone, the pads' names without their kit's words
// (another kit's sound whole), and the filter's controls faint while it is off, the selected pad's read as it is selected.
#include "GoldenFiles.h"
#include "HostedDevice.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/drums/FactoryDrums.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PowerSwitch.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace
{
using phazite::devices::DrumSampler;
using Field = DrumSampler::Field;

// What the sampler plays in its next tenth of a second, at its defaults: its loudest sample.
float playNext (DrumSampler& sampler)
{
    std::vector<float> values;

    for (const auto& parameter : DrumSampler::info.parameters)
        values.push_back (parameter.defaultValue);

    juce::AudioBuffer<float> buffer (2, 4800);
    buffer.clear();
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    sampler.process (block);
    return buffer.getMagnitude (0, 0, buffer.getNumSamples());
}

// A drum sampler as the song's first track's instrument, which the song's session plays.
phazite::DeviceID addSampler (phazite::test::TestSong& song)
{
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::setOwnInstrument (s, song.firstTrack, DrumSampler::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    return id;
}

// The component under an editor that a screen reader reads by a title (the kit's name in the header), or none.
juce::Component* findTitled (juce::Component& parent, const juce::String& title)
{
    for (auto* child : parent.getChildren())
    {
        if (child->getTitle() == title)
            return child;

        if (auto* found = findTitled (*child, title))
            return found;
    }

    return nullptr;
}

juce::Button& getShownPad (phazite::ui::DrumSamplerEditor& editor, int pad)
{
    auto* button = editor.getPad (pad);
    REQUIRE (button != nullptr);
    return *button;
}

void writeNoise (const juce::File& file)
{
    juce::AudioBuffer<float> noise (1, 4410);

    for (int i = 0; i < noise.getNumSamples(); ++i)
        noise.setSample (0, i, (float) ((i * 7919) % 200 - 100) / 200.0f);

    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (16));
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (noise, 0, noise.getNumSamples()));
}
} // namespace

TEST_CASE ("The drum sampler's editor plays and selects its pads, and drops sounds on them")
{
    phazite::test::TemporaryFolder elsewhere;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);

    const auto device = phazite::makeDeviceHandle (s, id);
    CHECK (dynamic_cast<phazite::ui::DrumSamplerEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);
    auto* sampler = phazite::findProcessor<DrumSampler> (device);
    REQUIRE (sampler != nullptr);
    sampler->prepare (48000.0, 4800);

    phazite::ui::DrumSamplerEditor editor (device);
    phazite::test::TestWindow window (editor, 1192, 398); // Main and More side by side
    editor.setSize (1192, 398);
    REQUIRE (editor.areViewsSideBySide());
    phazite::test::checkChildrenApart (editor);
    CHECK (editor.getSelectedPad() == 36);
    CHECK (editor.getFirstShownPad() == 36);
    CHECK (getShownPad (editor, 36).getDescription() == juce::String ("Kick"));
    CHECK (getShownPad (editor, 36).getTitle() == juce::String ("Pad 36 (C2)"));
    CHECK (editor.getPad (35) == nullptr);
    CHECK (editor.getPad (52) == nullptr);

    // The lowest at the bottom left, the highest at the top right.
    CHECK (getShownPad (editor, 36).getY() > getShownPad (editor, 48).getY());
    CHECK (getShownPad (editor, 36).getX() < getShownPad (editor, 39).getX());

    // Clicking the snare's pad plays it and shows its controls, which change its parameters.
    phazite::test::Mouse mouse (getShownPad (editor, 38));
    mouse.click (getShownPad (editor, 38).getLocalBounds().getCentre());
    CHECK (editor.getSelectedPad() == 38);
    CHECK (playNext (*sampler) > 0.1f);
    CHECK (editor.findControlForTests ("pad36Level") == nullptr);
    REQUIRE (editor.findControlForTests ("pad38Level") != nullptr);
    CHECK (editor.findControlForTests ("pad38Cutoff") != nullptr);
    CHECK (editor.findControlForTests ("pad38FilterOn") != nullptr); // its filter's switch, moved to it
    CHECK (editor.findControlForTests ("output") != nullptr);

    auto* level = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("pad38Level"));
    REQUIRE (level != nullptr);
    CHECK (level->getTitle() == juce::String ("Pad 38 Level"));
    level->setValue (-12.0, juce::sendNotificationSync);
    CHECK (phazite::getValueSetByHand (s, phazite::ParameterRef { id, "pad38Level" }) == doctest::Approx (-12.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 38 Level"));

    // Its key, at the left of its name: a click mutes it, as one undo step, and a click plays it again.
    const auto valueOf = [&s, id] (const char* parameter)
    { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, parameter }); };
    auto& key = editor.getPadSwitch();
    REQUIRE (key.isShowing());
    CHECK (key.getTitle().contains ("38"));
    phazite::test::Mouse keyMouse (key);
    const auto middle = key.getLocalBounds().getCentre();
    keyMouse.click (middle);
    CHECK (valueOf ("pad38Mute") == doctest::Approx (1.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 38 Mute"));
    keyMouse.click (middle);
    CHECK (valueOf ("pad38Mute") == doctest::Approx (0.0f));

    // A right-click solos it alone, one undo step, and again takes the solo off; Ctrl+right-click adds it to the pads soloed.
    const auto right = juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier);
    keyMouse.click (middle, right);
    CHECK (valueOf ("pad38Solo") == doctest::Approx (1.0f));
    editor.selectPad (36);
    phazite::test::Mouse kickMouse (editor.getPadSwitch());
    kickMouse.click (middle, right.withFlags (juce::ModifierKeys::commandModifier));
    CHECK (valueOf ("pad36Solo") == doctest::Approx (1.0f));
    CHECK (valueOf ("pad38Solo") == doctest::Approx (1.0f));
    kickMouse.click (middle, right); // alone: the snare's solo off
    CHECK (valueOf ("pad36Solo") == doctest::Approx (1.0f));
    CHECK (valueOf ("pad38Solo") == doctest::Approx (0.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Solo"));
    kickMouse.click (middle, right); // on alone already: every solo off
    CHECK (valueOf ("pad36Solo") == doctest::Approx (0.0f));
    editor.selectPad (38);

    // A right-click on its name, beside the key, shows its mute's and its solo's parameter menus, to automate or
    // MIDI-learn them; it follows the pad selected.
    const auto submenuHeaders = [&editor]
    {
        juce::StringArray found;
        const auto menu = phazite::ui::ParameterMenuClicks::getMenuOf (editor.getPadName());

        for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
            if (const auto* submenu = item.getItem().subMenu.get(); submenu != nullptr)
            {
                juce::PopupMenu::MenuItemIterator first (*submenu);
                found.add (item.getItem().text + ": " + (first.next() ? first.getItem().text : juce::String()));
            }

        return found;
    };
    CHECK (submenuHeaders() == juce::StringArray { "Mute: Pad 38 Mute", "Solo: Pad 38 Solo" });
    editor.selectPad (36);
    CHECK (submenuHeaders() == juce::StringArray { "Mute: Pad 36 Mute", "Solo: Pad 36 Solo" });
    editor.selectPad (38);

    // A sound dropped on a pad plays there, named after its file.
    const auto file = elsewhere.folder.getChildFile ("Shaker.wav");
    writeNoise (file);

    CHECK (editor.dropFile (50, file));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    editor.refresh();                  // as the devices view refreshes it once the song changed
    CHECK (editor.getSelectedPad() == 50);
    CHECK (getShownPad (editor, 50).getDescription() == juce::String ("Shaker"));
    CHECK (device.hasPadSound (50));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Put Shaker on Pad 50"));

    phazite::undo (s);
    editor.refresh();
    CHECK (getShownPad (editor, 50).getDescription() == juce::String ("High Tom 2"));

    // On the snare's second layer: its place names it, the pad counts it, and Clear takes it off.
    editor.selectPad (38);
    CHECK (editor.dropFile (38, file, 1));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    editor.refresh();                  // as the devices view refreshes it once the song changed
    CHECK (editor.getLayerSlot (1).getDescription() == juce::String ("Shaker"));
    CHECK (editor.getLayerSlot (0).getDescription() == juce::String ("Snare"));
    CHECK (getShownPad (editor, 38).getDescription() == juce::String ("Snare +1"));
    CHECK (editor.findControlForTests ("pad38LayerMode") != nullptr);
    CHECK (editor.findControlForTests ("pad38Layer2Level") != nullptr);
    const auto buttons = phazite::test::findAll<juce::Button> (editor.getLayerSlot (1));
    REQUIRE (buttons.size() == 1);
    auto* clear = buttons.getFirst();
    REQUIRE (clear->isVisible());
    phazite::test::Mouse clearMouse (*clear);
    clearMouse.click (clear->getLocalBounds().getCentre());
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Clear Pad 38's Layer 2"));
    CHECK (editor.getLayerSlot (1).getDescription() == juce::String ("Empty")); // as the slot says it
    CHECK (getShownPad (editor, 38).getDescription() == juce::String ("Snare"));

    // Others shown from the map: its top shows the highest sixteen, its bottom the lowest; the wheel over the pads, a row.
    auto& map = editor.getPadMap();
    phazite::test::Mouse mapMouse (map);
    mapMouse.click ({ map.getWidth() / 2, 1 });
    CHECK (editor.getFirstShownPad() == 112);
    mapMouse.pause();
    mapMouse.click ({ map.getWidth() / 2, map.getHeight() - 2 });
    CHECK (editor.getFirstShownPad() == 0);
    CHECK (editor.getPad (0) != nullptr);
    CHECK (editor.getPad (36) == nullptr);

    editor.showPadsFrom (60);
    CHECK (editor.getFirstShownPad() == 60);
    phazite::test::Mouse wheelMouse (getShownPad (editor, 60));
    wheelMouse.wheel (getShownPad (editor, 60).getLocalBounds().getCentre(), (float) phazite::ui::wheelNotch);
    CHECK (editor.getFirstShownPad() == 64);
    wheelMouse.wheel (getShownPad (editor, 64).getLocalBounds().getCentre(), -2.0f * (float) phazite::ui::wheelNotch);
    CHECK (editor.getFirstShownPad() == 56);

    // An empty pad shows nothing of its own, and plays a sound dropped on it.
    CHECK (getShownPad (editor, 60).getDescription().isEmpty());
    CHECK (device.isPadEmpty (60));
    CHECK (editor.dropFile (60, file));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    editor.refresh();                  // as the devices view refreshes it once the song changed
    CHECK (getShownPad (editor, 60).getDescription() == juce::String ("Shaker"));
    CHECK_FALSE (device.isPadEmpty (60));

    // Own Track gives the selected pad a track of its own, and takes it away, each one undo step.
    editor.selectPad (38);
    auto& ownTrack = editor.getOwnTrackButton();
    CHECK_FALSE (ownTrack.getToggleState());
    phazite::test::Mouse ownTrackMouse (ownTrack);
    ownTrackMouse.click (ownTrack.getLocalBounds().getCentre());
    CHECK (device.getPadTrack (38).isValid());
    CHECK (ownTrack.getToggleState());
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Give Pad 38 Its Own Track"));
    ownTrackMouse.pause();
    ownTrackMouse.click (ownTrack.getLocalBounds().getCentre());
    CHECK_FALSE (device.getPadTrack (38).isValid());
    CHECK_FALSE (ownTrack.getToggleState());
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Bring Pad 38 Back"));

    // Selecting a pad out of view shows it.
    editor.selectPad (100);
    CHECK (editor.getPad (100) != nullptr);
    CHECK (editor.findControlForTests ("pad100Level") != nullptr);
}

TEST_CASE ("The drum sampler's editor draws the pad's sound, with its start and envelope to drag, and where it plays")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    s.getHistory().clear();

    const auto device = phazite::makeDeviceHandle (s, id);
    auto* sampler = phazite::findProcessor<DrumSampler> (device);
    REQUIRE (sampler != nullptr);
    sampler->prepare (48000.0, 4800);

    phazite::ui::DrumSamplerEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& waveform = editor.getWaveform();
    const auto valueOf = [&s, id] (const char* parameter)
    { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, parameter }); };

    // As tall as the dock is short, the pads still fit.
    CHECK (editor.getMinimumHeight() <= 235);
    window.setSize (editor.getWidthForHeight (editor.getMinimumHeight()), editor.getMinimumHeight());
    phazite::test::checkChildrenApart (editor);
    CHECK (getShownPad (editor, 36).getWidth() >= 44);
    CHECK (getShownPad (editor, 36).getHeight() >= 36);
    window.setSize (editor.getWidthForHeight (300), 300);

    // The hold, from the whole sound, dragged to the middle: the kick holds half of itself, then decays, one undo step.
    phazite::test::Mouse mouse (waveform);
    const auto y = waveform.getHeight() / 2;
    CHECK (editor.getHandleX (Field::hold) > (float) waveform.getWidth() - 4.0f);
    mouse.press ({ juce::roundToInt (editor.getHandleX (Field::hold)) - 3, 4 }); // pressed beside it: nothing (known bug 116)
    mouse.release();
    mouse.pause();
    CHECK (valueOf ("pad36Hold") == DrumSampler::wholeSound);
    CHECK_FALSE (s.getHistory().canUndo());
    mouse.press ({ juce::roundToInt (editor.getHandleX (Field::hold)) - 1, 4 });
    mouse.dragTo ({ waveform.getWidth() / 2, 4 });
    mouse.release();
    CHECK (valueOf ("pad36Hold") < DrumSampler::wholeSound);
    CHECK (valueOf ("pad36Hold") > 10.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Hold"));

    // The decay's handle, after it, dragged right: a longer decay.
    mouse.pause();
    const auto decayX = juce::roundToInt (editor.getHandleX (Field::decay));
    const auto decayBefore = valueOf ("pad36Decay");
    mouse.press ({ decayX, waveform.getHeight() - 4 });
    mouse.dragTo ({ decayX + 20, waveform.getHeight() - 4 });
    mouse.release();
    CHECK (valueOf ("pad36Decay") > decayBefore + 1.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Decay"));

    // The attack's ramp, dragged right: a longer attack.
    mouse.pause();
    const auto attackX = juce::roundToInt (editor.getHandleX (Field::attack));
    mouse.press ({ attackX, 4 });
    mouse.dragTo ({ attackX + 20, 4 });
    mouse.release();
    CHECK (valueOf ("pad36Attack") > 0.5f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Attack"));

    // The start, a line down the middle, dragged right: it starts later in its sound.
    mouse.pause();
    const auto startX = juce::roundToInt (editor.getHandleX (Field::start));
    mouse.press ({ startX, y });
    mouse.dragTo ({ startX + 10, y });
    mouse.release();
    CHECK (valueOf ("pad36Start") > 0.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Start"));

    // A press beside the start's line changes nothing (known bug 116); a drag of it, then Escape, puts it back, leaving
    // nothing to redo (known bug 140).
    mouse.pause();
    const auto start = valueOf ("pad36Start");
    const auto startAt = juce::roundToInt (editor.getHandleX (Field::start));
    mouse.press ({ startAt + 3, y });
    mouse.release();
    mouse.pause();
    CHECK (valueOf ("pad36Start") == start);
    mouse.press ({ startAt + 3, y });
    mouse.dragTo ({ startAt + 30, y });
    CHECK (valueOf ("pad36Start") > start);
    window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.dragTo ({ startAt + 40, y });
    mouse.release();
    mouse.pause();
    CHECK (valueOf ("pad36Start") == start);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Start"));
    CHECK_FALSE (s.getHistory().canRedo());

    // As it plays, its playhead moves along it (by a clock held still, so that the audition can't wait too long for its block).
    const phazite::test::HeldClock clock;
    sampler->audition (36, 1.0f);
    playNext (*sampler);
    CHECK (sampler->getPlayhead (36).get() > 0.0f);
    CHECK (sampler->getPlayhead (37).get() < 0.0f);
}

TEST_CASE ("A pad clicked in the drum sampler's editor sounds at once, however long the sampler was silent")
{
    // The sampler sleeps once it has been silent a while (engine/nodes/DeviceRunner.h): a click then waited in it unheard,
    // and every click since sounded at once when the song's first note woke it. (An instrument has no switch of its own
    // since 2026-11-01, so it is never off: DevicesViewTests.cpp.)
    phazite::test::HostedDevice output;
    phazite::test::TestSong song;
    const auto drums = song.setInstrument (song.firstTrack, DrumSampler::typeID);
    phazite::test::dispatchPendingMessages(); // the song, with the sampler, handed to the engine for its next block
    const phazite::test::HeldClock clock;     // which a click can't wait too long for its block by

    phazite::ui::DrumSamplerEditor editor (phazite::getDeviceHandle (song.context, drums));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& snare = getShownPad (editor, 38);
    phazite::test::Mouse mouse (snare);
    const auto clickSnare = [&] { mouse.click (snare.getLocalBounds().getCentre()); };

    // While the song is stopped, after a second of silence each time: in the next block.
    for (int i = 0; i < 3; ++i)
    {
        output.process (100);
        clickSnare();
        const auto samples = output.samplesToFirstSound();
        CHECK (samples >= 0);
        CHECK (samples < phazite::test::HostedDevice::blockSize);
    }
}

TEST_CASE ("A drum pad sounds as it is pressed, harder the higher on it, and at 80 % from the keyboard (S6.9)")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    const auto device = phazite::makeDeviceHandle (s, id);
    auto* sampler = phazite::findProcessor<DrumSampler> (device);
    REQUIRE (sampler != nullptr);
    sampler->prepare (48000.0, 4800);
    const phazite::test::HeldClock clock; // which a press can't wait too long for its block by

    phazite::ui::DrumSamplerEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& kick = getShownPad (editor, 36);
    phazite::test::Mouse mouse (kick);
    sampler->getPadMeter (36).take();

    // Told to play as the press comes, not as the mouse goes up; and only once.
    const auto pressAt = [&] (int y)
    {
        mouse.press ({ kick.getWidth() / 2, y });
        CHECK (sampler->isWaitingToPlay());
        playNext (*sampler);
        const auto hit = sampler->getPadMeter (36).take();
        mouse.release();
        mouse.pause();
        CHECK_FALSE (sampler->isWaitingToPlay());
        return hit;
    };

    const auto low = pressAt (kick.getHeight() - 1), high = pressAt (0);
    CHECK (low >= 0.25f);
    CHECK (low < 0.3f);
    CHECK (high == doctest::Approx (1.0f));
    CHECK (pressAt (kick.getHeight() / 2) == doctest::Approx (0.25f + 0.75f * 0.5f).epsilon (0.02));

    // Enter on the pad that has the keys (juce::Button clicks at it): at 80 %.
    kick.grabKeyboardFocus();
    REQUIRE (kick.hasKeyboardFocus (false));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    REQUIRE (phazite::test::dispatchMessagesUntil ([sampler] { return sampler->isWaitingToPlay(); }));
    playNext (*sampler);
    CHECK (sampler->getPadMeter (36).take() == doctest::Approx (0.8f));
}

TEST_CASE ("The drum sampler's pads and layers refuse an SFZ instrument, from the browser or Explorer, and take a sound")
{
    // An instrument is a Sampler's (SamplerInstrumentModel.h: isInstrumentFile()); a pad would read it as no sound.
    phazite::test::TemporaryFolder elsewhere;
    phazite::test::TestSong song;
    const auto id = addSampler (song);
    phazite::ui::DrumSamplerEditor editor (phazite::makeDeviceHandle (*phazite::findSong (song.context), id));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    const auto instrument = elsewhere.folder.getChildFile ("Grand/Grand.sfz");
    const auto sound = elsewhere.folder.getChildFile ("Shaker.wav");
    const auto dragOf = [] (const juce::File& file, phazite::LibraryItem::Kind kind)
    {
        phazite::LibraryItem item;
        item.kind = kind;
        item.name = file.getFileNameWithoutExtension();
        item.file = file;
        return juce::DragAndDropTarget::SourceDetails { phazite::ui::toDragDescription (item), nullptr, {} };
    };

    for (auto* part :
         { static_cast<juce::Component*> (&getShownPad (editor, 36)), static_cast<juce::Component*> (&editor.getLayerSlot (1)) })
    {
        CAPTURE (part->getTitle().toStdString());
        auto* target = dynamic_cast<juce::DragAndDropTarget*> (part);
        auto* files = dynamic_cast<juce::FileDragAndDropTarget*> (part);
        REQUIRE (target != nullptr);
        REQUIRE (files != nullptr);
        CHECK_FALSE (target->isInterestedInDragSource (dragOf (instrument, phazite::LibraryItem::Kind::instrumentFile)));
        CHECK_FALSE (files->isInterestedInFileDrag ({ instrument.getFullPathName() }));
        CHECK (target->isInterestedInDragSource (dragOf (sound, phazite::LibraryItem::Kind::sound)));
        CHECK (files->isInterestedInFileDrag ({ sound.getFullPathName() }));
    }
}

TEST_CASE ("The drum sampler's Main shows the pads and the selected pad's whole panel at the default dock, and More beside it wider")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::DrumSamplerEditor editor (device);
    editor.onSwap = [] (int) {};
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    const auto showing = [&editor] (const char* parameterID)
    {
        const auto* control = editor.findControlForTests (parameterID);
        REQUIRE (control != nullptr);
        return control->isShowing();
    };

    // At the default dock, on one screen, no pages or tabs: the pads with the kit named over them, the map, and everything a kick
    // needs: its name with Reverse, Swap and Reset, its sound, its start, envelope and mode, its tuning, level, pan and choke.
    constexpr int dockWidth = 552, dockHeight = 260;
    REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
    window.setSize (dockWidth, dockHeight);
    editor.setSize (dockWidth, dockHeight);
    editor.refresh();
    auto& layout = editor.getLayout();
    CHECK_FALSE (layout.usesPages());

    for (int column = 0; column < layout.getNumColumns(); ++column)
        CHECK_FALSE (layout.usesTabs (column));

    CHECK (editor.getShownKitName() == juce::String ("Default Kit"));
    CHECK (getShownPad (editor, 36).isShowing());
    CHECK (getShownPad (editor, 51).isShowing());
    CHECK (editor.getPadMap().isShowing());
    CHECK (editor.getWaveform().isShowing());
    CHECK (editor.getSwapButton().isShowing());

    for (const auto* parameterID : { "pad36Start", "pad36Attack", "pad36Hold", "pad36Decay", "pad36Mode", "pad36Tune", "pad36Fine",
                                     "pad36Level", "pad36Pan", "pad36Choke" })
    {
        CAPTURE (parameterID);
        CHECK (showing (parameterID));
    }

    for (const auto* parameterID : { "pad36Cutoff", "pad36Sweep", "pad36LayerMode", "pad36Velocity", "pad36CutItself", "output" })
    {
        CAPTURE (parameterID);
        CHECK_FALSE (showing (parameterID)); // on More
    }

    phazite::test::checkChildrenApart (editor);
    CHECK (phazite::test::findCutOnEveryPage (editor, layout).joinIntoString (", ") == juce::String());

    // The sample mode's Trigger over its Gate in a knob's cell, Pan's beside it, each as tall as a button; a click on Gate
    // chooses it, a named step.
    {
        auto* mode = editor.findControlForTests ("pad36Mode");
        auto* pan = editor.findControlForTests ("pad36Pan");
        REQUIRE (mode != nullptr);
        REQUIRE (pan != nullptr);
        juce::Array<juce::Button*> buttons;

        for (auto* child : mode->getChildren())
            if (auto* button = dynamic_cast<juce::Button*> (child))
                buttons.add (button);

        REQUIRE (buttons.size() == 2);
        CHECK (buttons[0]->getButtonText() == juce::String ("Trigger"));
        CHECK (buttons[1]->getButtonText() == juce::String ("Gate"));
        CHECK (buttons[0]->getX() == buttons[1]->getX());
        CHECK (buttons[1]->getY() == buttons[0]->getBottom());
        CHECK (buttons[0]->getHeight() == phazite::ui::controlHeight);
        CHECK (buttons[1]->getHeight() == phazite::ui::controlHeight);
        const auto modeArea = editor.getLocalArea (mode, mode->getLocalBounds());
        const auto panArea = editor.getLocalArea (pan, pan->getLocalBounds());
        CHECK (modeArea.getY() == panArea.getY());
        CHECK (modeArea.getX() >= panArea.getRight());
        CHECK (buttons[0]->getToggleState());
        phazite::test::Mouse gateMouse (*buttons[1]);
        gateMouse.click (buttons[1]->getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
        CHECK (buttons[1]->getToggleState());
        CHECK_FALSE (buttons[0]->getToggleState());
        CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pad 36 Mode"));
    }

    // Wider and taller, More beside Main: the filter, the sweep, the layers, the pad's own settings with Own Track, the kit's
    // level.
    window.setSize (1192, 398);
    editor.setSize (1192, 398);
    CHECK (editor.areViewsSideBySide());

    for (const auto* parameterID : { "pad36Start", "pad36Choke", "pad36Filter", "pad36Cutoff", "pad36VelocityToCutoff", "pad36Sweep",
                                     "pad36SweepTime", "pad36LayerMode", "pad36Velocity", "pad36CutItself", "pad36FilterOn", "output" })
    {
        CAPTURE (parameterID);
        CHECK (showing (parameterID));
    }

    CHECK (editor.getOwnTrackButton().isShowing());
    phazite::test::checkChildrenApart (editor);
}

TEST_CASE ("A drum pad's layers show what each plays, or Empty, whole at the default dock, wider and at a third of it")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::DrumSamplerEditor editor (device);
    editor.onSwap = [] (int) {};
    phazite::test::TestWindow window (editor, 1192, 398);

    // More shown, beside Main or by its button.
    const auto showMore = [&editor]
    {
        if (editor.areViewsSideBySide() || editor.isMoreView (editor.getShownView()))
            return;

        auto* more = editor.getMoreButton();
        REQUIRE (more != nullptr);
        phazite::test::Mouse (*more).click (more->getLocalBounds().getCentre());
        REQUIRE (editor.isMoreView (editor.getShownView()));
    };

    // The kick's first layer names it and the three others say they are empty, each in words whole in its slot (an empty one
    // said "Drop..." at every width) and as its description, on every page and under every tab where the slots show; the
    // slots seen.
    const auto checkSlots = [&editor]
    {
        auto seen = 0;
        phazite::test::forEveryPage (editor.getLayout(),
                                     [&editor, &seen]
                                     {
                                         for (int layer = 0; layer < DrumSampler::numLayers; ++layer)
                                         {
                                             auto& slot = editor.getLayerSlot (layer);

                                             if (! slot.isShowing())
                                                 continue;

                                             CAPTURE (layer);
                                             ++seen;
                                             const auto labels = phazite::test::findAll<juce::Label> (slot);
                                             REQUIRE (labels.size() == 1);
                                             const juce::String words (layer == 0 ? "Kick" : "Empty");
                                             CHECK (labels.getFirst()->getText() == words);
                                             CHECK (slot.getDescription() == words); // the same to a screen reader
                                             CHECK (phazite::test::findCutWords (slot).joinIntoString (", ") == juce::String());

                                             // How to fill it, where the slot no longer says it.
                                             auto* tooltip = dynamic_cast<juce::TooltipClient*> (&slot);
                                             REQUIRE (tooltip != nullptr);
                                             CHECK (tooltip->getTooltip().contains ("drop a sound"));
                                         }
                                     });
        return seen;
    };

    for (const auto& [width, height] : { std::pair { 1192, 398 }, std::pair { 552, 260 }, std::pair { 184, 260 } })
    {
        CAPTURE (width);
        window.setSize (width, height);
        editor.setSize (width, height);
        editor.refresh();
        showMore();
        CHECK (checkSlots() >= DrumSampler::numLayers);
    }
}

TEST_CASE ("A drum pad shows its sound's name without its kit's shared words, and whole where they would leave nothing")
{
    using phazite::devices::getFactoryKitWords;
    using phazite::devices::getNameWithinKit;
    using phazite::ui::DrumSamplerEditor;
    CHECK (getFactoryKitWords (0).empty()); // the default kit's "Kick", "Snare"
    CHECK (getFactoryKitWords (1) == "Acoustic");
    CHECK (getFactoryKitWords (-1).empty());
    CHECK (getNameWithinKit ("808 Kick", "808") == "Kick");
    CHECK (getNameWithinKit ("Dark Synthwave Snare 2", "Dark Synthwave") == "Snare 2");
    CHECK (getNameWithinKit ("Trap", "Trap") == "Trap");       // nothing left: whole
    CHECK (getNameWithinKit ("Trapeze", "Trap") == "Trapeze"); // not its words
    CHECK (getNameWithinKit ("Kick", {}) == "Kick");           // a kit with none
    CHECK (phazite::devices::getFactoryKitOf (-1) == -1);
    CHECK (phazite::devices::getFactoryKitOf ((int) phazite::devices::getFactoryDrumNames().size()) == -1);
    CHECK (phazite::devices::getFirstSoundOfKit ((int) phazite::devices::getFactoryKitNames().size()) == -1);

    for (size_t kit = 0; kit < phazite::devices::getFactoryKitNames().size(); ++kit)
    {
        // Every kit's words leave each of its sounds a name; its sixteen sounds in a row, from its first.
        const auto words = getFactoryKitWords ((int) kit);
        CAPTURE (std::string (words));
        const auto first = phazite::devices::getFirstSoundOfKit ((int) kit);
        CHECK (first == (int) kit * DrumSampler::kitPads);
        CHECK (phazite::devices::getFactoryKitOf (first) == (int) kit);
        CHECK (phazite::devices::getFactoryKitOf (first + DrumSampler::kitPads - 1) == (int) kit);

        for (int each = 0; each < DrumSampler::kitPads; ++each)
        {
            const auto name = phazite::devices::getFactoryDrumNames()[kit * (size_t) DrumSampler::kitPads + (size_t) each];
            CHECK_FALSE (getNameWithinKit (name, words).empty());
            CHECK (name.ends_with (getNameWithinKit (name, words)));
            CHECK ((words.empty() || getNameWithinKit (name, words).size() < name.size())); // each starts with them
        }
    }

    // On the editor: the 808 kit's pads as "Kick" and "Cowbell" under "808 Kit"; a file keeps its whole name, and so does a
    // sound of another kit than the one shown.
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    const auto device = phazite::makeDeviceHandle (s, id);
    DrumSamplerEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    const auto kits = phazite::test::getFactoryPresetsFolder().getChildFile ("Drum Sampler").getChildFile ("Kits");
    REQUIRE (phazite::loadPresetInto (song.context, id, kits.getChildFile ("808 Kit.phazitepreset")));
    phazite::getSession (song.context)->update();
    editor.refresh();
    CHECK (editor.getShownKitName() == juce::String ("808 Kit"));
    CHECK (getShownPad (editor, 36).getDescription() == juce::String ("Kick"));
    CHECK (getShownPad (editor, 51).getDescription() == juce::String ("Cowbell"));
    CHECK (device.getPadName (36) == juce::String ("808 Kick")); // how it shows, not what is kept

    // The piano roll's drum rows name the pads as the pads do: with the kit's word on each, the longer names of a kit were cut
    // to the same few letters in the rows' narrow column ("Lo-Fi Mid ..." twice).
    const auto nameOfRow = [&s, &song] (int note)
    {
        const auto rows = phazite::getSamplerSounds (s, song.firstTrack);
        REQUIRE (rows.has_value());
        const auto row = std::find_if (rows->begin(), rows->end(), [note] (const phazite::DrumRow& each) { return each.note == note; });
        return row != rows->end() ? row->name : juce::String();
    };
    CHECK (nameOfRow (36) == juce::String ("Kick"));
    CHECK (nameOfRow (51) == juce::String ("Cowbell"));

    // Another kit's sound on a pad keeps its whole name, the kit's sounds theirs without its words.
    const auto house = phazite::devices::getFirstSoundOfKit (3);
    REQUIRE (house >= 0);
    const auto houseKick = phazite::toString (phazite::devices::getFactoryDrumNames()[(size_t) house]);
    REQUIRE (houseKick.startsWith (phazite::toString (getFactoryKitWords (3)) + " "));
    phazite::test::writeDeviceSoundByHand (s, id, phazite::schema::getPadSound (38), houseKick);
    phazite::getSession (song.context)->update();
    editor.refresh();
    CHECK (editor.getShownKitName() == juce::String ("808 Kit"));
    CHECK (getShownPad (editor, 38).getDescription() == houseKick);
    CHECK (getShownPad (editor, 36).getDescription() == juce::String ("Kick"));
    CHECK (nameOfRow (38) == houseKick);
    CHECK (nameOfRow (36) == juce::String ("Kick"));

    phazite::test::TemporaryFolder elsewhere;
    const auto file = elsewhere.folder.getChildFile ("808 Boom.wav");
    writeNoise (file);
    REQUIRE (editor.dropFile (36, file));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    phazite::getSession (song.context)->update();
    editor.refresh();
    CHECK (getShownPad (editor, 36).getDescription() == juce::String ("808 Boom"));
    CHECK (editor.getShownKitName() == juce::String ("808 Kit"));
    CHECK (nameOfRow (36) == juce::String ("808 Boom"));

    // Undone, the kit's own sound again, by its short name.
    phazite::undo (s);
    phazite::getSession (song.context)->update();
    editor.refresh();
    CHECK (getShownPad (editor, 36).getDescription() == juce::String ("Kick"));
}

TEST_CASE ("A drum pad's filter is switched at its part's title, its controls faint while it is off, and again after the Undo")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    s.getHistory().clear();
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::DrumSamplerEditor editor (device);
    phazite::test::TestWindow window (editor, 1192, 398);
    editor.setSize (1192, 398);
    editor.refresh();

    // How faint a control is drawn: its alpha and every parent's up to the editor.
    const auto shownAlpha = [&editor] (const char* parameter)
    {
        auto alpha = 1.0f;

        for (auto* c = editor.findControlForTests (parameter); c != nullptr && c != &editor; c = c->getParentComponent())
            alpha *= c->getAlpha();

        return alpha;
    };

    // Its Type has no Off: the switch, a PowerSwitch at the Filter part's title, takes the filter out of the sound.
    const auto& typeInfo = DrumSampler::info.parameters[(size_t) DrumSampler::getParameterIndex (36, Field::filter)];
    CHECK (std::find (typeInfo.choiceIDs.begin(), typeInfo.choiceIDs.end(), "Off") == typeInfo.choiceIDs.end());
    auto* filterSwitch = dynamic_cast<phazite::ui::PowerSwitch*> (editor.findControlForTests ("pad36FilterOn"));
    REQUIRE (filterSwitch != nullptr);
    CHECK_FALSE (filterSwitch->getToggleState());
    CHECK (shownAlpha ("pad36Cutoff") < 1.0f);
    CHECK (shownAlpha ("pad36Filter") < 1.0f);

    phazite::test::Mouse mouse (*filterSwitch);
    mouse.click (filterSwitch->getLocalBounds().getCentre());
    CHECK (phazite::getValueSetByHand (s, phazite::ParameterRef { id, "pad36FilterOn" }) == doctest::Approx (1.0f));
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (filterSwitch->getToggleState());
    CHECK (shownAlpha ("pad36Cutoff") == 1.0f);

    phazite::undo (s);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK_FALSE (filterSwitch->getToggleState());
    CHECK (shownAlpha ("pad36Cutoff") < 1.0f);

    // Another pad's: the switch moves to it as it is selected, showing its own, so that no frame shows the pad before's.
    phazite::test::setValueAsControl (s, phazite::ParameterRef { id, "pad38FilterOn" }, 1.0f);
    editor.selectPad (38);
    CHECK (editor.findControlForTests ("pad38FilterOn") == filterSwitch);
    CHECK (editor.findControlForTests ("pad36FilterOn") == nullptr);
    CHECK (filterSwitch->getToggleState());
    CHECK (shownAlpha ("pad38Cutoff") == 1.0f);
    editor.selectPad (36);
    CHECK_FALSE (filterSwitch->getToggleState());
}

TEST_CASE ("The drum sampler's kit is named in the header on every page and while More shows, and its level is the Kit Level")
{
    auto seenLevel = false;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = addSampler (song);
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::DrumSamplerEditor editor (device);
    editor.onSwap = [] (int) {};
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto* kit = findTitled (editor, "Default Kit");
    REQUIRE (kit != nullptr);
    CHECK (kit->getTitle() == editor.getShownKitName());

    // At the default dock, over the pads and the panel, which take no row of their own for it.
    window.setSize (552, 260);
    editor.setSize (552, 260);
    CHECK (kit->isShowing());
    auto& topPad = getShownPad (editor, 51);
    CHECK (editor.getLocalArea (kit, kit->getLocalBounds()).getBottom() <= editor.getLocalArea (&topPad, topPad.getLocalBounds()).getY());

    // At a third of the dock, on every page, the pads' and the panel's, and with More shown.
    window.setSize (184, 260);
    editor.setSize (184, 260);
    REQUIRE (editor.getLayout().usesPages());
    phazite::test::forEveryPage (editor.getLayout(), [&] { CHECK (kit->isShowing()); });
    auto* more = editor.getMoreButton();
    REQUIRE (more != nullptr);
    phazite::test::Mouse (*more).click (more->getLocalBounds().getCentre());
    REQUIRE (editor.isMoreView (editor.getShownView()));
    CHECK (kit->isShowing());

    // The kit's level, a knob alone on More, named for what it sets ("Kit Level": tests/golden/editors/controls.txt).
    const auto* level = editor.findControlForTests ("output");
    REQUIRE (level != nullptr);
    phazite::test::forEveryPage (editor.getLayout(), [&] { seenLevel = seenLevel || level->isShowing(); });
    CHECK (seenLevel);
}
