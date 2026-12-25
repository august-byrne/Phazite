// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter's editor (src/ui/devices/LimiterEditor.h), the meters it shows (ui::ValueMeter) with their peaks, and the history
// it shares with the compressor (src/ui/devices/LevelHistoryView.h): its ceiling's line to drag, and its beats and bars; its Main
// whole at the default dock and at 1192 by 398; the peaks reset by a click or from the keyboard, repainted only where their
// numbers read otherwise, and each whole in its column.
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
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ValueText.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/LimiterEditor.h"
#include "ui/devices/ParameterControls.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <utility>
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

    auto* limiter = phazite::findProcessor<Limiter> (device);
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

TEST_CASE ("The limiter's Main shows whole at 552 by 260 and at 1192 by 398: its history taking the width, its three meters "
           "named in full, and under them one untitled group of the Gain and the Ceiling, large, and the Release beside them")
{
    phazite::ui::LookAndFeel lookAndFeel; // whose fonts set the names' widths
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::ui::LimiterEditor editor (phazite::makeDeviceHandle (s, id));
    phazite::test::TestWindow window (editor, 552, 260);
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    auto& display = editor.getDisplay();
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    auto historyWidth = 0;

    // The peaks are drawn, not labels, so the check for cut controls doesn't see them: each column holds the widest a peak
    // reads, whole.
    const auto checkPeaksWhole = [&display]
    {
        const juce::Font font { juce::FontOptions (phazite::ui::TextSize::small) };
        const auto column = display.getPeaksButton().getWidth() / phazite::ui::LimiterDisplay::numMeters;
        CHECK ((float) column >= juce::GlyphArrangement::getStringWidth (font, phazite::ui::formatDecibels (-88.8)));
    };

    for (const auto& [width, height] : { std::pair { 552, 260 }, std::pair { 1192, 398 } })
    {
        CAPTURE (width);
        editor.setSize (width, height);
        auto& layout = editor.getLayout();
        CHECK_FALSE (layout.usesPages());
        CHECK (editor.getMoreButton() == nullptr);
        CHECK (editor.getHeader() == nullptr);

        for (int column = 0; column < layout.getNumColumns(); ++column)
        {
            CHECK_FALSE (layout.usesTabs (column));

            for (int part = 0; part < layout.getNumParts (column); ++part)
                CHECK (layout.getTitle (column, part).isEmpty());
        }

        CHECK (display.isShowing());
        CHECK (phazite::test::findCutControls (editor).isEmpty());
        phazite::test::checkChildrenApart (editor);
        phazite::test::checkChildrenApart (display);

        // The meters, each named in full under it, the name whole, and its peak under its name.
        const char* names[] = { "Input", "Reduction", "Output" };

        for (int meter = 0; meter < phazite::ui::LimiterDisplay::numMeters; ++meter)
        {
            const auto& name = display.getMeterName (meter);
            CHECK (name.getText() == juce::String (names[meter]));
            CHECK ((float) name.getWidth() >= juce::GlyphArrangement::getStringWidth (name.getFont(), name.getText()));
            CHECK (display.getPeaksButton().getBounds().getY() >= name.getBottom());
        }

        checkPeaksWhole();

        // Gain and Ceiling large, Release compact at their right, level with their foot; all under the history, at the right.
        auto* gain = editor.findControlForTests ("gain");
        auto* ceiling = editor.findControlForTests ("ceiling");
        auto* release = editor.findControlForTests ("release");
        REQUIRE (gain != nullptr);
        REQUIRE (ceiling != nullptr);
        REQUIRE (release != nullptr);

        for (auto* control : { gain, ceiling, release })
        {
            CHECK (control->isShowing());
            CHECK (boundsOf (display).getBottom() < boundsOf (*control).getY());
        }

        CHECK (ceiling->getWidth() == gain->getWidth());
        CHECK (release->getWidth() < gain->getWidth());
        CHECK (boundsOf (*release).getX() > boundsOf (*ceiling).getRight());
        CHECK (boundsOf (*release).getBottom() == boundsOf (*ceiling).getBottom());
        CHECK (boundsOf (*release).getRight()
               > width - 2 * phazite::ui::ParameterControls::getCellWidth (phazite::ui::ParameterControls::Size::compact));

        // Wider, the history takes what is to spare: at 1192, most of the editor.
        CHECK (display.getHistory().getWidth() > historyWidth);
        historyWidth = display.getHistory().getWidth();
    }

    CHECK (historyWidth > 1192 - 2 * phazite::ui::LimiterDisplay::getMetersWidth());

    // At a third of the dock, the meters under the history: the peaks whole still.
    editor.setSize (184, 272);
    CHECK (display.isShowing());
    CHECK (phazite::ui::LimiterDisplay::stacksAt (display.getWidth()));
    checkPeaksWhole();
}

TEST_CASE ("The limiter's meters show their peaks under them, held for a second, then what they reach since; a click resets them")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    auto* limiter = phazite::findProcessor<Limiter> (device);
    REQUIRE (limiter != nullptr);
    limiter->prepare (48000.0, 48000);
    phazite::test::HeldClock clock;

    phazite::ui::LimiterEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& display = editor.getDisplay();
    const auto peak = [&display] (int meter) { return display.getPeakText (meter).getFloatValue(); };

    // Shown, as the ticker sees it: a tick while the test lets messages run (the click from the keyboard) refreshes it, and
    // doesn't empty it as one shown again.
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();

    // Nothing played yet: silence in and out, nothing turned down.
    CHECK (display.getPeakText (0) == juce::String ("-inf dB"));
    CHECK (display.getPeakText (1) == juce::String ("0.0 dB"));
    CHECK (display.getPeakText (2) == juce::String ("-inf dB"));

    // A full-scale sine pushed 12 dB: in at +12 dB, turned down 13 dB, out at the ceiling.
    playLoud (*limiter, 4800);
    editor.refresh();
    CHECK (display.getPeakText (0) == juce::String ("+12.0 dB"));
    CHECK (peak (1) == doctest::Approx (-13.0f).epsilon (0.03));
    CHECK (peak (2) == doctest::Approx (-1.0f).epsilon (0.01));

    // Silence after it: the peaks hold for a second, the meters falling meanwhile.
    for (int tick = 0; tick < 4; ++tick)
    {
        clock.advance (200.0);
        editor.refresh();
    }

    CHECK (display.getPeakText (0) == juce::String ("+12.0 dB"));
    CHECK (peak (1) == doctest::Approx (-13.0f).epsilon (0.03));
    CHECK (display.getInputMeter().getValue() < 0.0f);

    // Past the second: the level now, fallen.
    clock.advance (300.0);
    editor.refresh();
    CHECK (peak (0) < 12.0f);
    CHECK (peak (0) > 0.0f);
    CHECK (peak (1) > -13.0f);

    // Loud again, then a few quiet ticks: a click on the peaks takes the levels now, without waiting for the second.
    playLoud (*limiter, 4800);
    editor.refresh();
    CHECK (display.getPeakText (0) == juce::String ("+12.0 dB"));

    for (int tick = 0; tick < 4; ++tick)
        editor.refresh();

    auto& button = display.getPeaksButton();
    CHECK (button.getTooltip().contains ("click to reset"));
    CHECK (button.getDescription().startsWith ("Input +12.0 dB, reduction -1"));
    phazite::test::Mouse mouse (button);
    mouse.click (button.getLocalBounds().getCentre());
    CHECK (peak (0) == doctest::Approx (10.0f));
    CHECK (peak (1) > -13.0f);
    CHECK_FALSE (button.hasKeyboardFocus (false)); // a click leaves the keys where they were, and draws no focus

    // A screen reader reads the three as they are now.
    CHECK (button.getDescription()
           == "Input " + display.getPeakText (0) + ", reduction " + display.getPeakText (1) + ", output " + display.getPeakText (2));

    // From the keyboard: the peaks take the focus, and Return resets them as a click does.
    playLoud (*limiter, 4800);
    editor.refresh();

    for (int tick = 0; tick < 4; ++tick)
        editor.refresh();

    CHECK (display.getPeakText (0) == juce::String ("+12.0 dB"));
    CHECK (button.getWantsKeyboardFocus());
    button.grabKeyboardFocus();
    REQUIRE (button.hasKeyboardFocus (false));
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (phazite::test::dispatchMessagesUntil ([&peak] { return peak (0) < 12.0f; })); // a button's click comes as a message
    // The level then: the four ticks' fall at least, and the ticker's own ticks' too where they came while messages ran (a
    // slow build's do). The held clock never lets the second pass, so a peak under +12 dB is the reset's.
    CHECK (peak (0) <= 10.0f);
    CHECK (button.getDescription().startsWith ("Input " + display.getPeakText (0) + ","));
}

TEST_CASE ("The limiter's peaks repaint only where a number they show reads otherwise: in silence, or while they hold, never")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    auto* limiter = phazite::findProcessor<Limiter> (device);
    REQUIRE (limiter != nullptr);
    limiter->prepare (48000.0, 48000);
    phazite::test::HeldClock clock;

    phazite::ui::LimiterEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    const auto& button = editor.getDisplay().getPeaksButton();
    const auto peaksArea = window.getLocalArea (&button, button.getLocalBounds());
    const auto peaksRepainted = [&window, peaksArea] { return window.takeRepaintedArea().intersectsRectangle (peaksArea); };

    // In silence, at rest: refresh after refresh, the peaks read the same and nothing of them repaints.
    editor.refresh();
    window.takeRepaintedArea();

    for (int tick = 0; tick < 3; ++tick)
    {
        clock.advance (200.0);
        editor.refresh();
    }

    CHECK_FALSE (peaksRepainted());

    // A loud sound: the numbers read otherwise, and repaint.
    playLoud (*limiter, 4800);
    editor.refresh();
    CHECK (peaksRepainted());

    // Silence after it, within the second they hold: the meters fall, but the peaks read the same, and don't repaint.
    clock.advance (200.0);
    editor.refresh();
    window.takeRepaintedArea();
    clock.advance (200.0);
    editor.refresh();
    CHECK_FALSE (peaksRepainted());

    // Past the second, they take the level now, fallen: they repaint.
    clock.advance (700.0);
    editor.refresh();
    CHECK (peaksRepainted());
}

TEST_CASE ("A dynamics history's numbers lie inside it and apart: the ceiling's reading under its line near 0 dB, a dip's number "
           "under its tip where that clears what went out, else at the top, and one that meets the reading under it where that "
           "clears what went out")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, phazite::getMasterID (s), Limiter::typeID);
    REQUIRE (id.isValid());
    phazite::ui::LimiterEditor editor (phazite::makeDeviceHandle (s, id));
    phazite::test::TestWindow window (editor, 1192, 398);
    auto& history = editor.getDisplay().getHistory();
    const auto innerOf = [&history] { return history.getLocalBounds().toFloat().reduced (1.0f); };
    const auto inner = innerOf();

    // Four seconds (two bars at 120), a dip in each third, 2, 6 and 3 dB deep, in its middle (the last third's, or near its
    // end); what went out at a level.
    const auto play = [&history] (float output, bool lastNearEnd = false)
    {
        history.clear();
        constexpr float depths[] = { 2.0f, 6.0f, 3.0f };

        for (int reading = 0; reading <= 400; ++reading)
        {
            const auto third = std::min (2, reading * 3 / 400), within = reading - third * 400 / 3;
            const auto dipAt = third == 2 && lastNearEnd ? 120 : 60;
            const auto reduction = within >= dipAt && within < dipAt + 10 ? depths[third] : 0.0f;
            pushReading (history, 1000.0 + 10.0 * reading, {}, -6.0f, output, reduction);
        }
    };

    // Each label whole inside the graph, and none on another.
    const auto checkApart = [&history, &innerOf]
    {
        const auto labels = history.getLabels();

        for (size_t i = 0; i < labels.size(); ++i)
        {
            CAPTURE (labels[i].text);
            CHECK (innerOf().contains (labels[i].box));

            for (auto j = i + 1; j < labels.size(); ++j)
                CHECK_FALSE (labels[i].box.intersects (labels[j].box));
        }

        return labels;
    };

    // A limiter's: what went out at its ceiling, -1 dB, near the top. The ceiling's reading goes under its line, which leaves
    // no room above it; the dips' numbers, which would sit on what went out under their tips, at the top.
    play (-1.0f);
    auto labels = checkApart();
    REQUIRE (labels.size() == 4);
    CHECK (labels[0].text == juce::String ("Ceiling -1.0 dB"));
    CHECK (labels[0].box.getY() > history.getYForLevel (-1.0f));

    for (size_t dip = 1; dip < labels.size(); ++dip)
        CHECK (labels[dip].box.getY() == doctest::Approx (inner.getY()));

    CHECK (labels[1].text == juce::String ("-2.0"));
    CHECK (labels[2].text == juce::String ("-6.0"));
    CHECK (labels[3].text == juce::String ("-3.0"));

    // The ceiling lower, and what went out far under the dips' tips, as a compressor's often is: the reading above its line,
    // each dip's number under its tip, above what went out.
    auto* ceiling = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("ceiling"));
    REQUIRE (ceiling != nullptr);
    ceiling->setValue (-12.0, juce::sendNotificationSync);
    play (-30.0f);
    labels = checkApart();
    REQUIRE (labels.size() == 4);
    CHECK (labels[0].box.getBottom() < history.getYForLevel (-12.0f));

    for (size_t dip = 1; dip < labels.size(); ++dip)
    {
        CHECK (labels[dip].box.getY() > inner.getY() + 1.0f);
        CHECK (labels[dip].box.getBottom() < history.getYForLevel (-30.0f));
    }

    // At the default dock, the newest dip near the right end, where the ceiling's reading is, under its line near 0 dB. Where
    // what went out is far under them, the dip's number goes just under the reading; where it is at the ceiling, just under
    // the reading would sit on it, and the number gives way.
    ceiling->setValue (-1.0, juce::sendNotificationSync);
    window.setSize (552, 260);
    REQUIRE (history.getWidth() < 600);
    play (-30.0f, true);
    labels = checkApart();
    REQUIRE (labels.size() == 4);
    CHECK (labels[3].text == juce::String ("-3.0"));
    CHECK (labels[3].box.getY() > labels[0].box.getBottom());
    CHECK (labels[3].box.getBottom() < history.getYForLevel (-30.0f));

    play (-1.0f, true);
    labels = checkApart();
    REQUIRE (labels.size() == 3);
    CHECK (labels[2].text == juce::String ("-6.0"));
}

TEST_CASE ("A dynamics history's level numbers stand on the graph's ground over a loud sound, not under its fill")
{
    phazite::ui::LevelHistoryView history ("History", -60.0f, 24.0f);
    phazite::test::TestWindow window (history, 400, 200);
    const phazite::ui::LevelHistoryView::SongTime song {};

    // Full scale across all of it, so that every number has the fill behind it.
    for (int i = 0; i < 400; ++i)
        pushReading (history, 1000.0 + i * 1000.0 / 30.0, song, -1.0f, -1.0f, 0.0f);

    const auto& p = phazite::ui::getPalette (history);
    const auto image = history.createComponentSnapshot (history.getLocalBounds());
    auto numbers = 0;

    for (const auto level : { -12, -24, -36, -48 })
    {
        CAPTURE (level);
        const auto y = 1.0f + (float) -level / 60.0f * (float) (history.getHeight() - 2);
        const auto top = juce::roundToInt (y - phazite::ui::TextSize::small) + 1;
        CHECK (image.getPixelAt (4, top) == p.background);
        CHECK (image.getPixelAt (80, top) != p.background); // beside it, the fill
        ++numbers;
    }

    CHECK (numbers == 4);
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
    auto* limiter = phazite::findProcessor<Limiter> (device);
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
    auto* limiter = phazite::findProcessor<Limiter> (device);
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
