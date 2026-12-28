// SPDX-License-Identifier: AGPL-3.0-or-later
// Pitch's editor (src/ui/devices/PitchEditor.h): a control for each parameter but the mix (the header's), its Mode as buttons in
// its header; its picture dragged up or down for the Pitch, the notes going with the pointer, as one undo step; what the picture
// shows as a voice or a chord plays through the device, the notes that come in and those that go out, and nothing of a device
// that no longer plays; and all of it whole at the default dock's size and wider, and in pages at a third of it.
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/pitch/Pitch.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/PitchEditor.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
using phazite::devices::Pitch;

// The device on a track of a song of its own, open in a context whose session plays it.
struct PitchSong
{
    PitchSong()
    {
        phazite::setSong (context, song.get());
        device = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], Pitch::typeID);
        REQUIRE (device.isValid());
        phazite::getSession (context)->update();
        song->getHistory().clear();
    }

    ~PitchSong() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, device); }
    float valueOf (const char* id) const { return phazite::getValueSetByHand (*song, phazite::ParameterRef { device, id }); }
    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID device;
};

void tick()
{
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
}

// The device a song plays, played here by hand, a display's refresh after each block.
struct Player
{
    static constexpr double rate = 48000.0;
    static constexpr int blockSize = 480;

    Player (const PitchSong& song, Pitch::Mode mode, float semitones)
        : pitch (phazite::findProcessor<Pitch> (song.getDevice()))
    {
        REQUIRE (pitch != nullptr);

        for (const auto& parameter : Pitch::info.parameters)
            values.push_back (parameter.defaultValue);

        values[Pitch::mode] = (float) (int) mode;
        values[Pitch::pitch] = semitones;
        pitch->takeValuesBeforePrepare (values);
        pitch->prepare (rate, blockSize);
    }

    // Tones held together for a while, each with its first so many harmonics, the higher the quieter; none: silence.
    void play (std::initializer_list<double> tones, int harmonics, double seconds)
    {
        for (int done = 0; done < (int) (seconds * rate); done += blockSize)
        {
            for (int i = 0; i < blockSize; ++i, ++played)
            {
                auto sample = 0.0;

                for (const auto hertz : tones)
                    for (int k = 1; k <= harmonics; ++k)
                        sample += 0.1 / k * std::sin (juce::MathConstants<double>::twoPi * k * hertz * played / rate);

                for (int channel = 0; channel < 2; ++channel)
                    buffer.setSample (channel, i, (float) sample);
            }

            phazite::devices::ProcessContext block;
            block.channels = buffer.getArrayOfWritePointers();
            block.numChannels = 2;
            block.numSamples = blockSize;
            block.parameters = values;
            pitch->process (block);
            tick();
        }
    }

    Pitch* pitch;
    std::vector<float> values;
    juce::AudioBuffer<float> buffer { 2, blockSize };
    int played = 0;
};

// How far a pixel's colour is from another's, from 0 to 1.
float getDistance (juce::Colour a, juce::Colour b)
{
    return std::max ({ std::abs (a.getFloatRed() - b.getFloatRed()), std::abs (a.getFloatGreen() - b.getFloatGreen()),
                       std::abs (a.getFloatBlue() - b.getFloatBlue()) });
}
} // namespace

TEST_CASE ("Pitch's editor has a control for each parameter but the mix, and its Mode as three buttons in its header")
{
    PitchSong song;
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::PitchEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::PitchEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    for (const auto& parameter : Pitch::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        const auto* control = editor.findControlForTests (parameter.id);
        CHECK ((control != nullptr) == (parameter.id != phazite::devices::mixParameterID));

        if (control != nullptr)
            CHECK (control->getTitle().isNotEmpty());
    }

    phazite::test::checkChildrenApart (editor);

    // Voice, then Bass by a click on it, one undo step.
    auto* mode = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("mode"));
    REQUIRE (mode != nullptr);
    REQUIRE (editor.getHeader() != nullptr);
    CHECK (editor.getHeader()->isParentOf (mode));
    REQUIRE (mode->getNumButtons() == Pitch::numModes);
    CHECK (mode->getButton (0).getToggleState());
    phazite::test::Mouse click (mode->getButton (1));
    click.click (mode->getButton (1).getLocalBounds().getCentre());
    CHECK (song.valueOf ("mode") == 1.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Mode"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("mode") == 0.0f);
}

TEST_CASE ("A drag up or down anywhere on Pitch's picture moves the Pitch by as many semitones as the notes move, as one undo step")
{
    PitchSong song;
    phazite::ui::PitchEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& notes = editor.getNotes();
    phazite::test::Mouse mouse (notes);
    const auto semitone = editor.getYForNote (60.0) - editor.getYForNote (61.0);
    REQUIRE (semitone > 1.0f);

    // Its cursor and its hint say so.
    const auto from = notes.getLocalBounds().getCentre();
    mouse.moveTo (from);
    CHECK (notes.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    auto* tip = dynamic_cast<juce::TooltipClient*> (&notes);
    REQUIRE (tip != nullptr);
    CHECK (tip->getTooltip().contains ("Drag up or down"));

    // A press alone changes nothing; a drag as far as five semitones are high, five; and past its range, its end.
    mouse.press (from);
    CHECK (song.valueOf ("pitch") == 0.0f);
    mouse.dragTo (from - juce::Point<int> (0, juce::roundToInt (2.0f * semitone)));
    CHECK (song.valueOf ("pitch") == 2.0f);
    mouse.dragTo (from - juce::Point<int> (30, juce::roundToInt (5.0f * semitone)));
    mouse.release();
    CHECK (song.valueOf ("pitch") == 5.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Pitch"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("pitch") == 0.0f);
    CHECK_FALSE (song.song->getHistory().canUndo());

    const auto top = notes.getLocalBounds().getCentre().withY (2);
    mouse.press (top);
    mouse.dragTo (top.withY (notes.getHeight() - 2));
    mouse.release();
    CHECK (song.valueOf ("pitch") == Pitch::info.parameters[Pitch::pitch].minimum);
}

TEST_CASE ("Pitch's picture shows the note a voice sings and the one it is moved to, and neither once the device plays no more")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    PitchSong song;
    phazite::ui::PitchEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    tick();

    // In silence it shows nothing and repaints nothing.
    window.takeRepaintedArea();
    Player player (song, Pitch::Mode::voice, 7.0f);
    player.play ({}, 0, 0.1);
    CHECK (editor.getNotesIn().empty());
    CHECK (editor.getReadout().isEmpty());
    CHECK (window.takeRepaintedArea().isEmpty());

    // A3, up a fifth.
    player.play ({ 220.0 }, 12, 0.6);
    REQUIRE (editor.getNotesIn().size() == 1);
    CHECK (editor.getNotesIn()[0] == doctest::Approx (57.0).epsilon (0.001));
    CHECK (editor.getNotesOut()[0] == doctest::Approx (64.0).epsilon (0.001));
    CHECK (editor.getReadout() == juce::String ("A3 to E4"));
    CHECK (editor.getNumReadingsWithNotes() > 20);
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());

    // Drawn at the right end, where the newest is, once it has sounded for a fifth of a second of the picture's clock: what goes
    // out in the device's colour, what came in fainter, and between them the ground.
    for (const auto start = juce::Time::getMillisecondCounterHiRes(); juce::Time::getMillisecondCounterHiRes() < start + 200.0;)
        player.play ({ 220.0 }, 12, 0.01);

    auto& notes = editor.getNotes();
    const auto drawn = notes.createComponentSnapshot (notes.getLocalBounds(), true, 1.0f);
    const auto x = notes.getWidth() - 4;
    const auto ground = drawn.getPixelAt (x, juce::roundToInt (editor.getYForNote (54.0)));
    const auto findMost = [&] (double note)
    {
        auto most = 0.0f;

        for (int dy = -2; dy <= 2; ++dy)
            most = std::max (most, getDistance (drawn.getPixelAt (x, juce::roundToInt (editor.getYForNote (note)) + dy), ground));

        return most;
    };
    CHECK (findMost (64.0) > 0.25f);
    CHECK (findMost (57.0) > 0.08f);
    CHECK (findMost (64.0) > findMost (57.0));

    // Not moved, the one note is named once.
    player.values[Pitch::pitch] = 0.0f;
    player.play ({ 220.0 }, 12, 0.3);
    CHECK (editor.getReadout() == juce::String ("A3"));

    // The voice stops: no note comes in, and those before scroll on.
    player.play ({}, 0, 0.3);
    CHECK (editor.getNotesIn().empty());
    CHECK (editor.getReadout().isEmpty());
    CHECK (editor.getNumReadingsWithNotes() > 0);

    // A voice held as the device is switched off (no block comes any more): its note doesn't go on.
    player.play ({ 220.0 }, 12, 0.3);
    REQUIRE (editor.getNotesIn().size() == 1);

    for (int i = 0; i < 6; ++i)
        tick();

    CHECK (editor.getNotesIn().empty());
}

TEST_CASE ("Pitch's picture shows a chord's notes, each moved, and names none of them in its corner")
{
    PitchSong song;
    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "mode" }, (float) Pitch::Mode::chords);
    phazite::getSession (song.context)->update();
    phazite::ui::PitchEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    Player player (song, Pitch::Mode::chords, -12.0f);
    player.play ({ 220.0, 261.63, 329.63 }, 1, 0.8);

    const auto in = editor.getNotesIn(), out = editor.getNotesOut();
    REQUIRE (in.size() == 3);

    for (size_t i = 0; i < in.size(); ++i)
    {
        CAPTURE (i);
        const double wanted[] = { 57.0, 60.0, 64.0 };
        CHECK (std::abs (in[i] - wanted[i]) < 0.1);
        CHECK (std::abs (out[i] - (wanted[i] - 12.0)) < 0.1);
    }

    CHECK (editor.getReadout().isEmpty());
}

TEST_CASE ("Pitch's Main shows whole at 552 by 260 and at 1192 by 398, its picture first, taking the width; in pages at a third")
{
    const phazite::test::AppFontLook look; // whose fonts set the names' widths
    PitchSong song;
    phazite::ui::PitchEditor editor (song.getDevice());
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    phazite::test::TestWindow window (editor, 552, 260);
    auto& notes = editor.getNotes();
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    auto pictureWidth = 0;

    for (const auto& [width, height] : { std::pair { 552, 260 }, std::pair { 1192, 398 } })
    {
        CAPTURE (width);
        editor.setSize (width, height);
        auto& layout = editor.getLayout();
        CHECK_FALSE (layout.usesPages());
        CHECK (editor.getMoreButton() == nullptr);

        for (int column = 0; column < layout.getNumColumns(); ++column)
            CHECK_FALSE (layout.usesTabs (column));

        CHECK (notes.isShowing());
        CHECK (editor.getLocalBounds().contains (boundsOf (notes)));
        CHECK (notes.getWidth() >= phazite::ui::GraphTint::minimumWidth);

        for (const auto* id : { "pitch", "fine", "glide", "formant", "keepFormants", "spread", "delay" })
        {
            CAPTURE (id);
            const auto* control = editor.findControlForTests (id);
            REQUIRE (control != nullptr);
            CHECK (control->isShowing());
            CHECK (editor.getLocalBounds().contains (boundsOf (*control)));
            CHECK (boundsOf (notes).getRight() < boundsOf (*control).getX());
        }

        // The Pitch over the Formant, both large, and Spread and Delay last.
        const auto& pitch = *editor.findControlForTests ("pitch");
        const auto& formant = *editor.findControlForTests ("formant");
        const auto& spread = *editor.findControlForTests ("spread");
        CHECK (pitch.getWidth() >= phazite::ui::knobSize);
        CHECK (formant.getWidth() >= phazite::ui::knobSize);
        CHECK (boundsOf (formant).getY() >= boundsOf (pitch).getBottom());
        CHECK (boundsOf (spread).getX() > boundsOf (pitch).getRight());

        CHECK (phazite::test::findCutControls (editor).isEmpty());
        phazite::test::checkChildrenApart (editor);
        CHECK (notes.getWidth() > pictureWidth);
        pictureWidth = notes.getWidth();
    }

    CHECK (pictureWidth > 1192 / 2);

    // At a third of the dock, the picture on a page of its own.
    editor.setSize (184, 272);
    auto& layout = editor.getLayout();
    REQUIRE (layout.usesPages());
    CHECK (layout.getPageName (0) == juce::String ("Notes"));
    CHECK (phazite::test::findCutOnEveryPage (editor, layout).isEmpty());
}
