// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter's editor (src/ui/devices/LimiterEditor.h), the meters it shows (ui::ValueMeter), and the history it shares with the
// compressor (src/ui/devices/LevelHistoryView.h): its ceiling's line to drag, and its beats and bars.
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/dynamics/Limiter.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/LimiterEditor.h"

#include <vector>

namespace
{
using phazite::devices::Limiter;

// Plays a full-scale sine through the limiter's DSP, pushed 12 dB, as the audio thread would.
void playLoud (Limiter& limiter, int numSamples)
{
    std::vector<float> values;

    for (const auto& parameter : Limiter::info.parameters)
        values.push_back (parameter.defaultValue);

    values[Limiter::gain] = 12.0f;
    juce::AudioBuffer<float> buffer (2, numSamples);

    for (int i = 0; i < numSamples; ++i)
        for (int channel = 0; channel < 2; ++channel)
            buffer.setSample (channel, i, (float) std::sin (juce::MathConstants<double>::twoPi * 997.0 * i / 48000.0));

    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = numSamples;
    block.parameters = values;
    limiter.process (block);
}

// A reading pushed alone, in decibels, as a tick of a device's editor would push one.
void pushReading (phazite::ui::LevelHistoryView& history, double milliseconds, const phazite::ui::LevelHistoryView::SongTime& song,
                  float input, float output, float reduction, float key = -200.0f)
{
    const phazite::ui::LevelHistoryView::Levels levels[] = { { input, output, reduction, key } };
    history.push (milliseconds, song, levels);
}
} // namespace

TEST_CASE ("A value meter jumps up and falls back smoothly, and screen readers read it")
{
    phazite::ui::ValueMeter level ("Output", -48.0f, 0.0f, phazite::ui::ValueMeter::Fill::fromBottom);
    CHECK (level.getValue() == doctest::Approx (-48.0f));

    level.update (-6.0f);
    CHECK (level.getValue() == doctest::Approx (-6.0f));
    level.update (-120.0f); // nothing came
    CHECK (level.getValue() == doctest::Approx (-6.5f));
    level.update (12.0f); // over the top stays at the top
    CHECK (level.getValue() == doctest::Approx (0.0f));

    phazite::ui::ValueMeter reduction ("Gain Reduction", 0.0f, 24.0f, phazite::ui::ValueMeter::Fill::fromTop);
    reduction.update (4.0f);
    CHECK (reduction.getValueText() == juce::String ("-4.0 dB"));
    CHECK (level.getValueText() == juce::String ("0.0 dB"));
}

TEST_CASE ("The limiter's editor shows its knobs, meters and history, with the ceiling a line to drag")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto ceiling = [&s, id] { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, "ceiling" }); };

    const auto device = phazite::makeDeviceHandle (s, id);
    CHECK (dynamic_cast<phazite::ui::LimiterEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    auto* limiter = device.getProcessor<Limiter>();
    REQUIRE (limiter != nullptr);
    limiter->prepare (48000.0, 48000);

    phazite::ui::LimiterEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // A knob for each parameter: it has no mix, which would let peaks past its ceiling.
    CHECK (phazite::test::findAll<phazite::ui::Knob> (editor).size() == Limiter::info.parameters.size());
    CHECK (editor.findControlForTests ("mix") == nullptr);
    phazite::test::checkChildrenApart (editor);
    phazite::test::checkChildrenApart (editor.getDisplay());

    // A full-scale sine pushed 12 dB comes in at +12 dB, over the meter's top, goes down 13 dB, and out at the ceiling; the
    // history shows how far it went down.
    playLoud (*limiter, 48000);
    editor.refresh();
    const auto& display = editor.getDisplay();
    CHECK (display.getInputMeter().getValue() == doctest::Approx (0.0f));
    CHECK (display.getReductionMeter().getValue() == doctest::Approx (13.0f).epsilon (0.03));
    CHECK (display.getOutputMeter().getValue() == doctest::Approx (-1.0f).epsilon (0.01));
    CHECK (editor.getDisplay().getHistory().getNewestReduction() == doctest::Approx (13.0f).epsilon (0.03));

    // Turning a knob is an undo step the model names.
    auto* ceilingKnob = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("ceiling"));
    REQUIRE (ceilingKnob != nullptr);
    ceilingKnob->setValue (-3.0, juce::sendNotificationSync);
    CHECK (ceiling() == doctest::Approx (-3.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Ceiling"));

    // Dragging the ceiling's line down in the history lowers it, as one undo step; a double-click puts it back.
    auto& history = editor.getDisplay().getHistory();
    const auto y = juce::roundToInt (history.getYForLevel (-3.0f));
    phazite::test::Mouse mouse (history);
    mouse.press ({ 40, y });
    mouse.dragTo ({ 40, y + 10 });
    mouse.dragTo ({ 40, y + 20 });
    mouse.release();
    const auto lowered = ceiling();
    CHECK (lowered < -4.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Ceiling"));
    phazite::undo (s);
    CHECK (ceiling() == doctest::Approx (-3.0f));

    mouse.pause();
    mouse.doubleClick ({ 40, y });
    CHECK (ceiling() == doctest::Approx (-1.0f));
}

TEST_CASE ("A dynamics history draws each reading across the time since the one before: a late tick as wide as it lasted")
{
    phazite::ui::LevelHistoryView history ("History", -48.0f, 24.0f);
    phazite::test::TestWindow window (history, 400, 160);
    const phazite::ui::LevelHistoryView::SongTime song {};

    // Readings a tick apart (a 30th of a second), then one that came three ticks late, loud: it covers the whole time since
    // the one before, three times as wide as a tick's.
    constexpr double tick = 1000.0 / 30.0;
    pushReading (history, 1000.0, song, -48.0f, -48.0f, 0.0f);
    pushReading (history, 1000.0 + tick, song, -48.0f, -48.0f, 0.0f);
    pushReading (history, 1000.0 + 2.0 * tick, song, -48.0f, -48.0f, 0.0f);
    pushReading (history, 1000.0 + 5.0 * tick, song, -6.0f, -9.0f, 3.0f);
    REQUIRE (history.getNumReadings() == 4);

    const auto perMillisecond = (float) (history.getWidth() - 2) / (float) history.getSpanMilliseconds();
    CHECK (history.getReadingSpan (2).getLength() == doctest::Approx (tick * perMillisecond).epsilon (0.001));
    CHECK (history.getReadingSpan (3).getLength() == doctest::Approx (3.0 * tick * perMillisecond).epsilon (0.001));
    CHECK (history.getReadingSpan (3).getStart() == doctest::Approx (history.getReadingSpan (2).getEnd()));
    CHECK (history.getReadingSpan (3).getEnd() == doctest::Approx ((float) (history.getWidth() - 1)));

    // Emptied, as an editor shown again empties it: nothing drawn until the next reading, which starts afresh.
    history.clear();
    CHECK (history.getNumReadings() == 0);
    pushReading (history, 1000.0 + 60.0 * tick, song, -48.0f, -48.0f, 0.0f);
    CHECK (history.getNumReadings() == 1);
    CHECK (history.getReadingSpan (0).getLength() == doctest::Approx (0.0f));
}

TEST_CASE ("The limiter's history shows a short hit between two ticks at its depth, and after it was hidden starts from the sound now")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    auto* limiter = device.getProcessor<Limiter>();
    REQUIRE (limiter != nullptr);
    limiter->prepare (48000.0, 48000);

    phazite::ui::LimiterEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    ticker.tickNow();

    // A hit 5 ms long, all of it between two ticks: the next reading is its deepest reduction.
    playLoud (*limiter, 240);
    ticker.tickNow();
    auto& history = editor.getDisplay().getHistory();
    CHECK (history.getNewestReduction() > 6.0f);

    // Hidden (another device shown) while a loud sound plays, then shown again in silence: the history starts empty and its
    // first reading is the silence now.
    ticker.tickNow();
    editor.setVisible (false);
    ticker.tickNow();
    playLoud (*limiter, 4800);
    editor.setVisible (true);
    ticker.tickNow();
    CHECK (history.getNumReadings() == 1);
    CHECK (history.getNewestReduction() == doctest::Approx (0.0f));
    CHECK (history.getNewestInput() < -100.0f);
}

TEST_CASE ("The limiter's editor draws its history from the limiter's trail, a reading every half millisecond, while it is open")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    auto* limiter = device.getProcessor<Limiter>();
    REQUIRE (limiter != nullptr);
    limiter->prepare (48000.0, 48000);
    std::vector<phazite::devices::LevelReading> readings ((size_t) phazite::devices::LevelTrail::capacity);

    {
        phazite::ui::LimiterEditor editor (device);
        phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
        CHECK (limiter->getTrail().isListening()); // from when it opens

        // A loud sound: the history takes every reading of it, as far down as the limiter turned it, and leaves none.
        playLoud (*limiter, 4800);
        editor.refresh();
        CHECK (editor.getDisplay().getHistory().getNewestReduction() == doctest::Approx (13.0f).epsilon (0.03));
        CHECK (limiter->getTrail().pull (readings.data(), (int) readings.size()) == 0);
    }

    CHECK_FALSE (limiter->getTrail().isListening()); // closed, it takes no readings
}

TEST_CASE (
    "The ceiling's line shows it can be dragged: near it an up-and-down arrow, the line lit, the hint saying so; a press away moves nothing")
{
    // The owner (2026-11-10): "it should be obvious that you are able to do this gesture".
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto ceiling = [&s, id] { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, "ceiling" }); };

    phazite::ui::LimiterEditor editor (phazite::makeDeviceHandle (s, id));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& history = editor.getDisplay().getHistory();
    phazite::test::Mouse mouse (history);
    const auto y = juce::roundToInt (history.getYForLevel (ceiling()));

    // Away from the line: nothing to drag, and what the history shows is what the hint bar says.
    mouse.moveTo ({ 60, history.getHeight() - 10 });
    CHECK_FALSE (history.isLineLit());
    CHECK (history.getMouseCursor() == juce::MouseCursor::NormalCursor);
    CHECK (history.getTooltip().isEmpty());

    // On it: an up-and-down arrow, the line lit, and the drag said.
    mouse.moveTo ({ 60, y + 3 });
    CHECK (history.isLineLit());
    CHECK (history.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor);
    CHECK (history.getTooltip().contains ("Drag up or down to move the ceiling"));

    // Off it again, and a drag that starts away from it moves nothing.
    mouse.moveTo ({ 60, history.getHeight() - 10 });
    CHECK_FALSE (history.isLineLit());
    mouse.press ({ 60, history.getHeight() - 10 });
    mouse.dragTo ({ 60, history.getHeight() - 40 });
    mouse.release();
    CHECK (ceiling() == doctest::Approx (-1.0f));
    CHECK_FALSE (history.isLineLit());
}

TEST_CASE ("A dynamics history's beat and bar lines are where the song passed them, and move with what it shows")
{
    // At 120 in 4/4, a reading every 50 ms (a tenth of a beat), loud on each beat, as a kick on every beat would be heard.
    phazite::ui::LevelHistoryView history ("History", -48.0f, 24.0f);
    phazite::test::TestWindow window (history, 400, 160);
    phazite::ui::LevelHistoryView::SongTime song { .beat = 0.0, .playing = true, .bpm = 120.0 };
    const auto push = [&history, &song] (int reading)
    {
        song.beat = 0.1 * reading;
        song.barStart = 4.0 * std::floor (song.beat / 4.0 + 1.0e-9);
        const auto onBeat = reading % 10 == 0;
        pushReading (history, 1000.0 + 50.0 * reading, song, onBeat ? -6.0f : -48.0f, -48.0f, 0.0f);
    };

    for (int reading = 0; reading <= 50; ++reading)
        push (reading);

    // Two bars at 120: four seconds across. A line at each beat the song passed, at the moment of the kick on it, the fourth
    // beat a bar's.
    CHECK (history.getSpanMilliseconds() == doctest::Approx (4000.0));
    auto lines = history.getLines();
    REQUIRE (lines.size() == 5);

    for (size_t n = 0; n < lines.size(); ++n)
    {
        CAPTURE (n);
        CHECK (lines[n].milliseconds == doctest::Approx (1500.0 + 500.0 * (double) n));
        CHECK (lines[n].bar == (n == 3));
    }

    // Each at the right edge's distance from the newest reading, two bars across the width; and half a second on, every line,
    // as each kick, half a second further left.
    const auto before = history.getXForTime (lines[1].milliseconds);
    const auto perMillisecond = (float) (history.getWidth() - 2) / 4000.0f;
    CHECK (before == doctest::Approx ((float) (history.getWidth() - 1) - (3500.0f - 2000.0f) * perMillisecond).epsilon (0.001));

    for (int reading = 51; reading <= 60; ++reading)
        push (reading);

    CHECK (history.getXForTime (lines[1].milliseconds) == doctest::Approx (before - 500.0f * perMillisecond).epsilon (0.001));
    lines = history.getLines();
    REQUIRE (lines.size() == 6);
    CHECK (lines.back().milliseconds == doctest::Approx (4000.0)); // the second bar's third beat

    // A loop going round, back to the first bar: a bar's line where the song came back to its start.
    song.beat = 0.04;
    song.barStart = 0.0;
    pushReading (history, 1000.0 + 50.0 * 61, song, -48.0f, -48.0f, 0.0f);
    lines = history.getLines();
    REQUIRE (lines.size() == 7);
    CHECK (lines.back().bar);
    CHECK (lines.back().milliseconds == doctest::Approx (1000.0 + 50.0 * 61 - 20.0));

    // Stopped, the song passes no beats: the lines scroll on, but none comes.
    song.playing = false;
    pushReading (history, 1000.0 + 50.0 * 62, song, -48.0f, -48.0f, 0.0f);
    CHECK (history.getLines().size() == 7);
}

TEST_CASE ("Listening to a key, a dynamics history shows the sound's dips under what came in and the key as a line, not a mirror")
{
    // The owner (2026-11-11): the key, filled, with how far it turned down hanging from the top, "just shows the duck envelope
    // mirrored". A bass at -12 dB, ducked 14 dB for half a second in the middle of four, under a kick at -6 dB then.
    phazite::ui::LevelHistoryView history ("History", -60.0f, 24.0f);
    phazite::test::TestWindow window (history, 400, 160);
    const phazite::ui::LevelHistoryView::SongTime song {};
    const auto keyColour = phazite::TrackColourKey::bluishGreen; // no red in it: red is how far it turned down

    for (int reading = 0; reading <= 80; ++reading)
    {
        const auto ducked = reading >= 35 && reading < 45;
        pushReading (history, 1000.0 + 50.0 * reading, song, -12.0f, ducked ? -26.0f : -12.0f, ducked ? 14.0f : 0.0f,
                     ducked ? -6.0f : -40.0f);
    }

    // Red, as the palette's danger colour (how far it turned down) is: far more red in a pixel than green or blue.
    const auto countRed = [] (const juce::Image& image)
    {
        auto count = 0;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                if (const auto c = image.getPixelAt (x, y); (int) c.getRed() - (int) std::max (c.getGreen(), c.getBlue()) > 40)
                    ++count;

        return count;
    };

    // Without a key, how far it turned down hangs from the top, in red.
    CHECK (history.showsReduction());
    CHECK (countRed (window.paintEverything()) > 50);

    // With one: no red; the key's line in its colour where the kick was; and in the dip, between what went out and what came
    // in, a bite that isn't what went out.
    history.setKey ("Kick", keyColour);
    CHECK_FALSE (history.showsReduction());
    CHECK (history.getDescription().contains ("Kick, what it listens to"));
    const auto image = window.paintEverything();
    CHECK (countRed (image) == 0);

    const auto dipX = juce::roundToInt (history.getXForTime (1000.0 + 50.0 * 40)),
               flatX = juce::roundToInt (history.getXForTime (1000.0 + 50.0 * 20));
    const auto keyY = juce::roundToInt (history.getYForLevel (-6.0f)), biteY = juce::roundToInt (history.getYForLevel (-19.0f));
    auto keyShows = false;

    // The key's bluish green (009e73 in Classic): far more green in a pixel than red, and more than blue, even where the
    // line's soft edge mixes it with the ground, which is grey there, above what came in.
    const auto isKey = [] (juce::Colour c) { return (int) c.getGreen() - (int) c.getRed() > 80 && c.getGreen() > c.getBlue(); };

    for (int y = keyY - 2; y <= keyY + 2; ++y)
        keyShows = keyShows || isKey (image.getPixelAt (dipX, y));

    CHECK (keyShows);
    CHECK (image.getPixelAt (dipX, biteY) != image.getPixelAt (flatX, biteY));
}
