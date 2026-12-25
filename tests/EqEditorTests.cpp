// SPDX-License-Identifier: AGPL-3.0-or-later
// The EQ's editor (src/ui/devices/EqEditor.h), and the spectrum its analyzer shows (src/devices/core/Spectrum.h).
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/core/Spectrum.h"
#include "devices/eq/Equalizer.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/WheelBurst.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceTint.h"
#include "ui/devices/EqEditor.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
using Eq = phazite::devices::Equalizer;

// An EQ after the song's first track's effects, which the song's session plays.
phazite::DeviceID addEq (phazite::test::TestSong& song)
{
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Eq::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    return id;
}

float valueOf (const phazite::Song& song, phazite::DeviceID eq, const char* id)
{
    return phazite::getValueSetByHand (song, phazite::ParameterRef { eq, id });
}

// The value a knob shows, by its title; NaN without such a knob.
double knobValue (juce::Component& root, const juce::String& title)
{
    for (auto* knob : phazite::test::findAll<phazite::ui::Knob> (root))
        if (knob->getTitle() == title)
            return knob->getValue();

    return std::nan ("");
}

juce::String knobText (juce::Component& root, const juce::String& title, double value)
{
    for (auto* knob : phazite::test::findAll<phazite::ui::Knob> (root))
        if (knob->getTitle() == title)
            return knob->getTextFromValue (value);

    return {};
}

template <typename Control>
Control* findControl (juce::Component& root, const juce::String& title)
{
    for (auto* control : phazite::test::findAll<Control> (root))
        if (control->getTitle() == title)
            return control;

    return nullptr;
}

int countDifferentPixels (const juce::Image& a, const juce::Image& b)
{
    auto differ = 0;

    for (int y = 0; y < std::min (a.getHeight(), b.getHeight()); ++y)
        for (int x = 0; x < std::min (a.getWidth(), b.getWidth()); ++x)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                ++differ;

    return differ;
}

void setValue (phazite::test::TestSong& song, phazite::DeviceID eq, const char* id, float value)
{
    phazite::test::setValueAsControl (*phazite::findSong (song.context), phazite::ParameterRef { eq, id }, value);
}
} // namespace

TEST_CASE ("A spectrum shows a sine at its frequency and level, and falls slowly when it stops")
{
    phazite::devices::Spectrum spectrum;
    spectrum.setSampleRate (48000.0);
    CHECK (spectrum.getSize() == 2048); // about 43 ms
    std::vector<float> sound (4096);

    // 1.5 kHz falls on a bin: 1500 * 2048 / 48000 = 64.
    for (size_t i = 0; i < sound.size(); ++i)
        sound[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1500.0 * (double) i / 48000.0);

    spectrum.add (sound.data(), (int) sound.size());
    spectrum.update (100.0f);
    CHECK (spectrum.getLevelAt (1500.0) == doctest::Approx (-6.02).epsilon (0.02));
    CHECK (spectrum.getLevelAt (6000.0) < -60.0f);

    // Silence: the frames that still hold some of the sine, then frames of silence alone, under which the level falls by as
    // much as an update lets it.
    std::fill (sound.begin(), sound.end(), 0.0f);
    spectrum.add (sound.data(), (int) sound.size());
    spectrum.update (3.0f);
    const auto fading = spectrum.getLevelAt (1500.0);
    spectrum.add (sound.data(), (int) sound.size());
    spectrum.update (3.0f);
    CHECK (spectrum.getLevelAt (1500.0) == doctest::Approx (fading - 3.0f).epsilon (0.01));

    // At 96 kHz, frames as long: twice the samples.
    spectrum.setSampleRate (96000.0);
    CHECK (spectrum.getSize() == 4096);
}

TEST_CASE ("A spectrum shows a sub's sine as a narrow peak at its level, every sine at its level, and the lows without flicker")
{
    // The owner, 2026-11-13: a 40 Hz sine showed as a block 50 Hz wide, in levels 23 Hz apart. The lows come from longer frames
    // of the sound at about 12 kHz, their levels about 3 Hz apart, each frame an eighth of one after the last.
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        CAPTURE (rate);
        phazite::devices::Spectrum spectrum;
        spectrum.setSampleRate (rate);
        CHECK (spectrum.getLowsSpacing() > 2.5);
        CHECK (spectrum.getLowsSpacing() < 3.2);
        const auto refresh = (int) (rate / 30.0); // the samples between two of the display's refreshes

        // A second of a sine at -6 dB, as the display's refreshes take it in; the levels at each of the last refreshes.
        const auto play = [&spectrum, rate, refresh] (double hertz, std::vector<float>* lastLevels = nullptr)
        {
            std::vector<float> sound ((size_t) rate);

            for (size_t i = 0; i < sound.size(); ++i)
                sound[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * hertz * (double) i / rate);

            for (size_t at = 0; at + (size_t) refresh <= sound.size(); at += (size_t) refresh)
            {
                spectrum.add (sound.data() + at, refresh);
                spectrum.update (40.0f / 30.0f);

                if (lastLevels != nullptr && at >= sound.size() / 2)
                    lastLevels->push_back (spectrum.getLevelAt (hertz));
            }
        };

        // A sub: at its level, held steady from refresh to refresh, and narrow: 20 Hz from it, far under it.
        std::vector<float> levels;
        play (40.0, &levels);
        CHECK (spectrum.getLevelAt (40.0) == doctest::Approx (-6.02).epsilon (0.1));
        CHECK (*std::max_element (levels.begin(), levels.end()) - *std::min_element (levels.begin(), levels.end()) < 0.3f);
        CHECK (spectrum.getLevelAt (20.0) < spectrum.getLevelAt (40.0) - 25.0f);
        CHECK (spectrum.getLevelAt (60.0) < spectrum.getLevelAt (40.0) - 25.0f);

        // Every sine at its level, in the lows, where the two are blended and in the highs (a sine between two of the highs'
        // levels reads up to 1.4 dB low, as a Hann window's does).
        for (const auto hertz : { 100.0, 150.0, 212.0, 300.0, 1000.0 })
        {
            CAPTURE (hertz);
            phazite::devices::Spectrum fresh;
            fresh.setSampleRate (rate);
            std::swap (spectrum, fresh);
            play (hertz);
            CHECK (spectrum.getLevelAt (hertz) > -7.6f);
            CHECK (spectrum.getLevelAt (hertz) < -5.9f);
        }
    }

    // What would fold down onto the lows as the rate is divided stays out: a sine just under 12 kHz, at 48 kHz, which a
    // quarter of the rate would put at 50 Hz.
    phazite::devices::Spectrum spectrum;
    spectrum.setSampleRate (48000.0);
    std::vector<float> high (48000);

    for (size_t i = 0; i < high.size(); ++i)
        high[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 11950.0 * (double) i / 48000.0);

    // Its second second alone, once the frames that held its start, a step that spreads over every frequency, have gone.
    spectrum.add (high.data(), (int) high.size());
    spectrum.update (100.0f);
    spectrum.add (high.data(), (int) high.size());
    spectrum.update (200.0f);
    CHECK (spectrum.getLevelAt (11950.0) > -8.0f);
    CHECK (spectrum.getLevelOver (20.0, 140.0) < -80.0f);
}

TEST_CASE ("A spectrum shows a short sound that comes and goes between two refreshes near its level, wherever it falls")
{
    // The owner, 2026-11-10: the EQ didn't show short sounds such as claps. A frame of the newest samples was read at each
    // refresh alone: a sound between two refreshes was read at a frame's edge, where its window all but hides it, or in part,
    // 9 to 12 dB under a steady sine's level; frames a quarter of a frame apart, the loudest of them shown, read it within 5.
    for (const auto before : { 0, 400, 800, 1200 })
    {
        CAPTURE (before);
        phazite::devices::Spectrum spectrum;
        spectrum.setSampleRate (48000.0);
        constexpr int refresh = 1600; // samples between two of the display's refreshes, at 30 a second

        // Silence, then 15 ms of a 1.5 kHz sine at -6 dB (a steady one reads -6 dB), ending so long before a refresh.
        std::vector<float> sound (4 * refresh, 0.0f);
        const auto end = 3 * refresh - before;

        for (auto i = end - 720; i < end; ++i)
            sound[(size_t) i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1500.0 * (double) i / 48000.0);

        auto loudest = phazite::devices::Spectrum::floorDecibels;

        for (int at = 0; at < (int) sound.size(); at += refresh)
        {
            spectrum.add (sound.data() + at, refresh);
            spectrum.update (1.5f);
            loudest = std::max (loudest, spectrum.getLevelAt (1500.0));
        }

        CHECK (loudest > -12.0f);
        CHECK (loudest < -6.0f);
    }
}

TEST_CASE ("The EQ's editor shows the selected band's controls, and its analyzer listens while it is open")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    const auto device = phazite::makeDeviceHandle (s, eq);
    REQUIRE (phazite::findProcessor<Eq> (device) != nullptr);
    auto& tap = phazite::findProcessor<Eq> (device)->getOutputTap();

    {
        phazite::ui::EqEditor editor (device);
        CHECK (editor.getSelectedBand() == 2);
        CHECK (tap.isListening());
        CHECK (knobValue (editor, "Band 3 Frequency") == doctest::Approx (250.0));

        editor.selectBand (5);
        CHECK (knobValue (editor, "Band 6 Frequency") == doctest::Approx (6000.0));
        CHECK (knobText (editor, "Band 6 Gain", 0.0) == juce::String ("0.0 dB"));

        phazite::test::checkChildrenApart (editor);
    }

    CHECK_FALSE (tap.isListening());
    CHECK (dynamic_cast<phazite::ui::EqEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);
}

TEST_CASE ("The EQ's selected band's knobs are in the band's colour, as its dot and its tab's line are, reading 3:1 in every theme")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    phazite::test::TestSong song;
    const auto device = phazite::makeDeviceHandle (*phazite::findSong (song.context), addEq (song));
    phazite::ui::EqEditor editor (device);
    phazite::test::TestWindow window (editor, 1192, 398);

    for (const auto theme :
         { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
           phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark, phazite::ui::ThemeName::slateLight })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        editor.sendLookAndFeelChange();
        const auto& p = phazite::ui::getPalette (editor);
        std::set<juce::uint32> colours;

        for (int band = 0; band < Eq::numBands; ++band)
        {
            CAPTURE (band);
            editor.selectBand (band);
            auto* knob = findControl<phazite::ui::Knob> (editor, "Band " + juce::String (band + 1) + " Frequency");
            REQUIRE (knob != nullptr);
            const auto colour = knob->findColour (juce::Slider::rotarySliderFillColourId, true);
            CHECK (phazite::ui::getContrastRatio (colour, p.surface) >= 3.0);
            colours.insert (colour.getARGB());

            // Its own hue, deepened in the light mode at most.
            if (! phazite::ui::isLightTheme (theme))
                CHECK (colour == juce::Colour (phazite::ui::partColours[(size_t) band]));

            // The whole EQ's Output keeps the device's.
            auto* output = findControl<phazite::ui::Knob> (editor, "Output");
            REQUIRE (output != nullptr);
            CHECK (output->findColour (juce::Slider::rotarySliderFillColourId, true) == phazite::ui::getDeviceTint (editor));
        }

        CHECK (colours.size() == (size_t) Eq::numBands);
    }
}

TEST_CASE ("Another EQ band chosen draws every one of its row's knobs again, those whose values are the same too")
{
    // They take the band's colour from the row, which JUCE repaints nothing for: the Gain at 0 dB and the Q at 1 of a new EQ's
    // bands kept the colour of the band before until the pointer was over them.
    struct Repaints : public juce::CachedComponentImage
    {
        void paint (juce::Graphics&) override {}

        bool invalidateAll() override
        {
            areas.addWithoutMerging (juce::Rectangle<int> (100000, 100000));
            return true;
        }

        bool invalidate (const juce::Rectangle<int>& area) override
        {
            areas.addWithoutMerging (area);
            return true;
        }

        void releaseResources() override {}

        juce::RectangleList<int> areas;
    };

    phazite::test::TestSong song;
    const auto device = phazite::makeDeviceHandle (*phazite::findSong (song.context), addEq (song));
    phazite::ui::EqEditor editor (device);
    phazite::test::TestWindow window (editor, 1192, 398);
    editor.selectBand (2);
    auto* gain = findControl<phazite::ui::Knob> (editor, "Band 3 Gain");
    REQUIRE (gain != nullptr);
    const auto before = gain->getValue();

    auto counted = std::make_unique<Repaints>();
    auto* repaints = counted.get();
    editor.setCachedComponentImage (counted.release()); // the editor takes it, all of it drawn afresh
    repaints->areas.clear();
    editor.selectBand (3);
    REQUIRE (findControl<phazite::ui::Knob> (editor, "Band 4 Gain") == gain); // the same knob, at the same value
    REQUIRE (gain->getValue() == doctest::Approx (before));

    for (const auto* name : { "Band 4 Frequency", "Band 4 Gain", "Band 4 Q" })
    {
        CAPTURE (std::string (name));
        auto* knob = findControl<phazite::ui::Knob> (editor, name);
        REQUIRE (knob != nullptr);
        CHECK (repaints->areas.containsRectangle (editor.getLocalArea (knob, knob->getLocalBounds())));
    }

    editor.setCachedComponentImage (nullptr);
}

TEST_CASE ("Dragging an EQ band's dot moves its frequency and gain as one undo step; a double-click and the wheel work too")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    s.getHistory().clear();

    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::test::Mouse mouse (editor.getGraph());

    // Band 4: a bell at 800 Hz, flat.
    const auto dot = editor.getDotPosition (3).roundToInt();
    mouse.press (dot);
    mouse.dragTo (dot + juce::Point<int> (60, -40));
    mouse.release();
    CHECK (editor.getSelectedBand() == 3);
    CHECK (valueOf (s, eq, "band4Frequency") > 900.0f);
    CHECK (valueOf (s, eq, "band4Gain") > 3.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Move Band 4"));

    phazite::undo (s);
    editor.refresh();
    CHECK (valueOf (s, eq, "band4Frequency") == doctest::Approx (800.0f));
    CHECK (valueOf (s, eq, "band4Gain") == doctest::Approx (0.0f));

    // The wheel narrows or widens it.
    mouse.pause();
    mouse.wheel (editor.getDotPosition (3).roundToInt(), 0.5f);
    CHECK (valueOf (s, eq, "band4Q") == doctest::Approx (2.0f));
    phazite::ui::WheelBurst::endAll();

    // A double-click puts back its frequency, gain and Q, exactly, as one undo step named as its drag is; the band stays on
    // (on and off are its menu's and its switch's, since S6.9).
    mouse.press (editor.getDotPosition (3).roundToInt());
    mouse.dragTo (editor.getDotPosition (3).roundToInt() + juce::Point<int> (40, -30));
    mouse.release();
    mouse.pause();
    editor.refresh();
    REQUIRE (valueOf (s, eq, "band4Frequency") > 900.0f);
    mouse.doubleClick (editor.getDotPosition (3).roundToInt());

    for (const auto* id : { "band4Frequency", "band4Gain", "band4Q" })
    {
        CAPTURE (id);
        CHECK (valueOf (s, eq, id) == *phazite::makeDeviceHandle (s, eq).getParameter (id).getDefaultValue());
    }

    CHECK (valueOf (s, eq, "band4On") == 1.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Move Band 4"));
    phazite::undo (s);
    editor.refresh();
    CHECK (valueOf (s, eq, "band4Frequency") > 900.0f);
    CHECK (valueOf (s, eq, "band4Q") == doctest::Approx (2.0f));
}

TEST_CASE ("The EQ's graph runs from 20 Hz to 20 kHz evenly by octaves across, and from -24 to +24 dB up it, 0 dB in the middle")
{
    // The axes as the graph says it draws them, apart from its code: a drag of band 4's dot toward the pixel nearest 1 kHz and
    // +6 dB, then toward the one nearest 5 kHz and -12 dB, moves the dot as far as the pointer went (from where the dot was, not
    // from the pixel pressed: known bug 116) and lands on the values where the dot is drawn then.
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& graph = editor.getGraph();
    const auto width = (double) graph.getWidth(), height = (double) graph.getHeight();

    for (const auto& [hz, decibels] : { std::pair (1000.0, 6.0), std::pair (5000.0, -12.0) })
    {
        CAPTURE (hz);
        const juce::Point<int> target (juce::roundToInt (std::log (hz / 20.0) / std::log (1000.0) * width),
                                       juce::roundToInt ((0.5 - decibels / 48.0) * height));
        phazite::test::Mouse mouse (graph);
        const auto dot = editor.getDotPosition (3);
        const auto pressed = dot.roundToInt();
        mouse.press (pressed);
        mouse.dragTo (target);
        mouse.release();
        mouse.pause();
        const auto landed = dot + (target - pressed).toFloat();

        CHECK (valueOf (s, eq, "band4Frequency") == doctest::Approx (20.0 * std::pow (1000.0, landed.x / width)).epsilon (0.002));
        CHECK (valueOf (s, eq, "band4Frequency") == doctest::Approx (hz).epsilon (0.03)); // a pixel is under 3 % of a frequency
        CHECK (valueOf (s, eq, "band4Gain") == doctest::Approx ((0.5 - landed.y / height) * 48.0).epsilon (0.002));
        CHECK (std::abs (valueOf (s, eq, "band4Gain") - decibels) < 48.0 / height); // within a pixel's decibels
        CHECK (editor.getDotPosition (3).getDistanceFrom (landed) < 0.05f);
    }
}

TEST_CASE ("The pointer over an EQ band's dot shows it can be grabbed, and the dot lights up")
{
    // The owner, 2026-11-10: over what a drag moves in a device's graph, the pointer didn't change, so it wasn't plain that
    // it could be dragged.
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& graph = editor.getGraph();
    phazite::test::Mouse mouse (graph);

    // Away from every dot: the plain pointer.
    mouse.moveTo ({ 2, 2 });
    CHECK (graph.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::NormalCursor));

    // Over band 4's dot: the hand, and a ring a pixel further out than the dot's own, which lights pixels around the dot that
    // were the graph's (counted around it: one pixel may be the curve's line, which crosses a flat band's dot).
    const auto dot = editor.getDotPosition (3).roundToInt();
    const auto reach = juce::roundToInt (phazite::ui::GraphTint::dotRadius) + 4;
    const auto before = graph.createComponentSnapshot (graph.getLocalBounds());
    mouse.moveTo (dot);
    CHECK (graph.getMouseCursor() == juce::MouseCursor (juce::MouseCursor::DraggingHandCursor));
    const auto after = graph.createComponentSnapshot (graph.getLocalBounds());
    auto lit = 0;

    for (auto y = dot.y - reach; y <= dot.y + reach; ++y)
        for (auto x = dot.x - reach; x <= dot.x + reach; ++x)
            if (after.getPixelAt (x, y) != before.getPixelAt (x, y))
                ++lit;

    CHECK (lit > 8);
}

TEST_CASE ("The EQ's editor has the selected band's Placement, and its Dynamic switch, whose Amount and Threshold show while it is on")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    auto* placement = findControl<juce::ComboBox> (editor, "Band 3 Placement");
    auto* dynamic = findControl<phazite::ui::Knob> (editor, "Band 3 Dynamic");
    auto* threshold = findControl<phazite::ui::Knob> (editor, "Band 3 Threshold");
    auto& dynamicSwitch = editor.getDynamicSwitch();
    REQUIRE (placement != nullptr);
    REQUIRE (dynamic != nullptr);
    REQUIRE (threshold != nullptr);
    CHECK (placement->getNumItems() == 5);
    CHECK (placement->getText() == juce::String ("Stereo"));
    CHECK (dynamic->getValue() == doctest::Approx (0.0));
    CHECK (threshold->getValue() == doctest::Approx (-24.0));

    // Off, the switch dark and its knobs hidden.
    CHECK_FALSE (dynamicSwitch.getToggleState());
    CHECK (dynamicSwitch.isEnabled());
    CHECK_FALSE (editor.showsDynamicKnobs());
    CHECK_FALSE (dynamic->isShowing());
    CHECK_FALSE (threshold->isShowing());
    phazite::test::checkChildrenApart (editor);

    // Picking a placement sets the band's, as one undo step.
    s.getHistory().clear();
    placement->setSelectedItemIndex (1, juce::sendNotificationSync);
    CHECK (valueOf (s, eq, "band3Placement") == doctest::Approx (1.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Band 3 Placement"));

    // The switch makes the band dynamic, as one undo step: lit, its Amount and Threshold showing, whole.
    dynamicSwitch.triggerClick();
    phazite::test::dispatchPendingMessages();
    editor.refresh();
    CHECK (valueOf (s, eq, "band3Dynamic") == doctest::Approx (-6.0f));
    CHECK (dynamicSwitch.getToggleState());
    CHECK (editor.showsDynamicKnobs());
    CHECK (dynamic->isShowing());
    CHECK (threshold->isShowing());
    CHECK (phazite::test::findCutControls (editor).isEmpty());
    phazite::test::checkChildrenApart (editor);

    // Its Undo takes them away again.
    phazite::undo (s);
    editor.refresh();
    CHECK (valueOf (s, eq, "band3Dynamic") == doctest::Approx (0.0f));
    CHECK_FALSE (dynamicSwitch.getToggleState());
    CHECK_FALSE (dynamic->isShowing());

    // Clicked again while dynamic, the band's Dynamic goes back to 0, as one undo step.
    setValue (song, eq, "band3Dynamic", -9.0f);
    editor.refresh();
    s.getHistory().clear();
    dynamicSwitch.triggerClick();
    phazite::test::dispatchPendingMessages();
    editor.refresh();
    CHECK (valueOf (s, eq, "band3Dynamic") == doctest::Approx (0.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Band 3 Not Dynamic"));

    // A cut has no gain to move: the switch faint and still, the placement not.
    editor.selectBand (0);
    editor.refresh();
    CHECK (editor.isDynamicSwitchStill());
    CHECK (dynamicSwitch.getAlpha() < 1.0f);
    CHECK (placement->isEnabled());
    CHECK (juce::exactlyEqual (placement->getAlpha(), 1.0f));
}

TEST_CASE ("A cut band's Dynamic switch is faint and still: a click or a key changes nothing, and a right-click still shows its "
           "menu")
{
    const phazite::test::ScopedDisplay display;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& dynamic = editor.getDynamicSwitch();

    // The first band, a low cut.
    editor.selectBand (0);
    editor.refresh();
    REQUIRE (editor.isDynamicSwitchStill());
    CHECK (dynamic.isShowing());
    CHECK (dynamic.getAlpha() < 1.0f);
    CHECK_FALSE (dynamic.getWantsKeyboardFocus());
    CHECK (dynamic.isEnabled()); // still, not disabled: a disabled switch would take no right-click, and show no menu
    s.getHistory().clear();

    // A click: nothing changes.
    const auto centre = editor.getLocalArea (&dynamic, dynamic.getLocalBounds()).getCentre();
    phazite::test::Mouse mouse (editor);
    mouse.click (centre);
    phazite::test::dispatchPendingMessages();
    CHECK (valueOf (s, eq, "band1Dynamic") == doctest::Approx (0.0f));
    CHECK_FALSE (s.getHistory().canUndo());

    // A right-click: its band's Dynamic's menu opens, as over any control that does nothing as the band is set.
    mouse.pause();
    mouse.click (centre, juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (s.getHistory().canUndo());

    // A bell again: as strong as the rest, and a click makes it dynamic.
    editor.selectBand (2);
    editor.refresh();
    CHECK_FALSE (editor.isDynamicSwitchStill());
    CHECK (juce::exactlyEqual (dynamic.getAlpha(), 1.0f));
    mouse.pause();
    mouse.click (editor.getLocalArea (&dynamic, dynamic.getLocalBounds()).getCentre());
    CHECK (std::abs (valueOf (s, eq, "band3Dynamic")) > 0.0f);
}

TEST_CASE ("The EQ's band row shows a cut's Slope in its Gain's cell, a stepped knob, and a notch's Gain faint and still")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // A bell: its Gain, as strong as the rest; no Slope shows.
    auto* gain = findControl<phazite::ui::Knob> (editor, "Band 3 Gain");
    auto* slope = findControl<phazite::ui::Knob> (editor, "Band 3 Slope");
    REQUIRE (gain != nullptr);
    REQUIRE (slope != nullptr);
    CHECK (gain->isShowing());
    CHECK (juce::exactlyEqual (gain->getAlpha(), 1.0f));
    CHECK_FALSE (slope->isShowing());
    const auto buttons = phazite::test::findAll<phazite::ui::ChoiceButtons> (editor);
    CHECK (std::count_if (buttons.begin(), buttons.end(), [] (auto* each) { return each->isShowing(); }) == 1); // the Phase's alone

    // A low cut: its Slope in the Gain's place, a knob that steps through 12, 24, 36 and 48 dB an octave, which turns it as
    // one undo step.
    setValue (song, eq, "band3Type", (float) Eq::BandType::lowCut);
    editor.refresh();
    CHECK (slope->isShowing());
    CHECK_FALSE (gain->isShowing());
    CHECK (slope->getBounds().getCentre() == gain->getBounds().getCentre());
    CHECK (slope->getTextFromValue (slope->getMaximum()) == juce::String ("48 dB/oct"));
    s.getHistory().clear();
    slope->setValue (slope->getMaximum(), juce::sendNotificationSync);
    CHECK (valueOf (s, eq, "band3Slope") == doctest::Approx (3.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Band 3 Slope"));
    phazite::test::checkChildrenApart (editor);

    // Another band's cut: the same cell shows that band's Slope.
    setValue (song, eq, "band1Type", (float) Eq::BandType::highCut);
    editor.selectBand (0);
    editor.refresh();
    CHECK (findControl<phazite::ui::Knob> (editor, "Band 1 Slope") == slope);
    CHECK (slope->isShowing());

    // A notch: its Gain back in the cell, faint and still, as it has none.
    editor.selectBand (2);
    setValue (song, eq, "band3Type", (float) Eq::BandType::notch);
    editor.refresh();
    CHECK (gain->isShowing());
    CHECK_FALSE (slope->isShowing());
    CHECK (gain->getAlpha() < 1.0f);
    CHECK_FALSE (gain->getWantsKeyboardFocus());

    // A click on its value under it types none, so that nothing changes its Gain.
    auto* readout = gain->getValueReadout();
    REQUIRE (readout != nullptr);
    const auto valueLine = editor.getLocalArea (readout, readout->getLocalBounds()).getCentre();
    s.getHistory().clear();
    phazite::test::Mouse mouse (editor);
    mouse.click (valueLine);
    CHECK (gain->getValueField() == nullptr);
    CHECK_FALSE (s.getHistory().canUndo());

    // A bell again, and its Gain dragged: the Type made a cut in the middle of the drag (an undo, automation) leaves the Gain
    // in view, turning, until the release; then the Slope takes its place.
    setValue (song, eq, "band3Type", (float) Eq::BandType::bell);
    editor.refresh();
    REQUIRE_FALSE (gain->getAlpha() < 1.0f);
    const auto knob = editor.getLocalArea (gain, gain->getLocalBounds()).getCentre();
    const auto before = valueOf (s, eq, "band3Gain");
    mouse.pause();
    mouse.press (knob);
    mouse.dragTo (knob.translated (0, -20));
    setValue (song, eq, "band3Type", (float) Eq::BandType::lowCut);
    editor.refresh();
    CHECK (gain->isShowing());
    CHECK_FALSE (slope->isShowing());
    mouse.dragTo (knob.translated (0, -40));
    mouse.release();
    CHECK (valueOf (s, eq, "band3Gain") > before);
    editor.refresh();
    CHECK_FALSE (gain->isShowing());
    CHECK (slope->isShowing());
}

TEST_CASE ("The EQ's Dynamic switch is titled with its band's Dynamic, and a right-click shows its menu, changing nothing")
{
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& dynamic = editor.getDynamicSwitch();
    CHECK (dynamic.getTitle() == juce::String ("Band 3 Dynamic"));
    REQUIRE_FALSE (dynamic.getToggleState());

    // A right-click: its band's Dynamic's menu, and no change.
    s.getHistory().clear();
    const auto centre = editor.getLocalArea (&dynamic, dynamic.getLocalBounds()).getCentre();
    CHECK (phazite::ui::ParameterMenuClicks::getMenuOf (dynamic).getNumItems() > 0);
    phazite::test::Mouse mouse (editor);
    mouse.click (centre, juce::ModifierKeys::rightButtonModifier);
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    CHECK (valueOf (s, eq, "band3Dynamic") == doctest::Approx (0.0f));
    CHECK_FALSE (s.getHistory().canUndo());
    CHECK_FALSE (dynamic.getToggleState());

    // A left click makes it dynamic; another band's switch is titled with that band's.
    mouse.click (centre);
    CHECK (std::abs (valueOf (s, eq, "band3Dynamic")) > 0.0f);
    editor.selectBand (0);
    CHECK (dynamic.getTitle() == juce::String ("Band 1 Dynamic"));
}

TEST_CASE ("The EQ's editor picks its Phase with two buttons, and shows the latency Linear plays at")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    auto* minimum = findControl<juce::Button> (editor, "Phase: Minimum");
    auto* linear = findControl<juce::Button> (editor, "Phase: Linear");
    REQUIRE (minimum != nullptr);
    REQUIRE (linear != nullptr);
    CHECK (minimum->getToggleState());
    CHECK (editor.getLatencyText().isEmpty());
    phazite::test::checkChildrenApart (editor);

    // Linear, as one undo step: the device made anew at its latency, which shows beside the choice.
    s.getHistory().clear();
    linear->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (valueOf (s, eq, "phase") == doctest::Approx (1.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Phase"));
    phazite::getSession (song.context)->update();
    editor.refresh();
    const auto handle = phazite::makeDeviceHandle (s, eq);
    auto* processor = phazite::findProcessor<Eq> (handle);
    REQUIRE (processor != nullptr);
    REQUIRE (processor->isLinear());
    const auto expected = juce::String (juce::roundToInt (1000.0 * processor->getLatencySamples() / processor->getSampleRate())) + " ms";
    CHECK (editor.getLatencyText() == expected);
    CHECK (linear->getToggleState());

    // Back to Minimum: no latency, nothing shown.
    phazite::undo (s);
    phazite::getSession (song.context)->update();
    editor.refresh();
    CHECK (editor.getLatencyText().isEmpty());
}

TEST_CASE ("An EQ band off Stereo shows its placement's letter in its dot, and the graph draws the curves of the ways through the EQ")
{
    using Placement = Eq::Placement;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // Every band on Stereo: one curve, and the numbers alone.
    CHECK (editor.getCurvesShown() == std::vector { Placement::stereo });
    CHECK (editor.getDotText (2) == juce::String ("3"));
    const auto paint = [&editor]
    {
        auto& graph = editor.getGraph();
        return graph.createComponentSnapshot (graph.getLocalBounds());
    };

    const auto oneCurve = paint();
    const auto workedOut = editor.getCurvesWorkedOut();

    // A band on Mid: the middle's curve and the side's, and an M in its dot.
    setValue (song, eq, "band3Gain", 6.0f);
    setValue (song, eq, "band3Placement", (float) Placement::mid);
    editor.refresh();
    CHECK (editor.getCurvesShown() == std::vector { Placement::mid, Placement::side });
    CHECK (editor.getDotText (2) == juce::String ("3M"));
    const auto twoCurves = paint();
    CHECK (editor.getCurvesWorkedOut() > workedOut);
    CHECK (countDifferentPixels (oneCurve, twoCurves) > 100);

    // And one on Left: the left's and the right's too; one on Side, Right: S, R.
    setValue (song, eq, "band5Placement", (float) Placement::left);
    setValue (song, eq, "band6Placement", (float) Placement::side);
    setValue (song, eq, "band7Placement", (float) Placement::right);
    editor.refresh();
    CHECK (editor.getCurvesShown() == std::vector { Placement::mid, Placement::side, Placement::left, Placement::right });
    CHECK (editor.getDotText (4) == juce::String ("5L"));
    CHECK (editor.getDotText (5) == juce::String ("6S"));
    CHECK (editor.getDotText (6) == juce::String ("7R"));

    // A band that is off counts for none.
    for (const auto* on : { "band3On", "band6On" })
        setValue (song, eq, on, 0.0f);

    editor.refresh();
    CHECK (editor.getCurvesShown() == std::vector { Placement::left, Placement::right });
}

TEST_CASE ("The EQ's analyzer shows a trace for each way whose curve it draws, in its curve's colour, each of that way's sound alone")
{
    using Placement = Eq::Placement;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto* processor = phazite::findProcessor<Eq> (phazite::makeDeviceHandle (s, eq));
    REQUIRE (processor != nullptr);
    ticker.tickNow(); // it listens

    // What the EQ plays, as the audio thread taps it, at its rate: a 1 kHz sine on each side, alike (the middle alone) or
    // opposite (the side).
    const auto rate = processor->getSampleRate();
    const auto play = [&] (float left, float right)
    {
        std::vector<float> lefts (8192), rights (8192);

        for (size_t i = 0; i < lefts.size(); ++i)
        {
            const auto sine = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * (double) i / rate);
            lefts[i] = left * sine;
            rights[i] = right * sine;
        }

        processor->getOutputTap().push (lefts.data(), rights.data(), (int) lefts.size());
        ticker.tickNow();
    };
    const auto shows = [&editor] (Placement way) { return editor.getSpectrumLevel (way, 1000.0) > -20.0f; };
    const auto showsNothing = [&editor] (Placement way) { return editor.getSpectrumLevel (way, 1000.0) < -80.0f; };

    // A band on Side: the middle's and the side's curves, and a trace for each, in its curve's colour.
    setValue (song, eq, "band3Placement", (float) Placement::side);
    ticker.tickNow();
    REQUIRE (editor.getCurvesShown() == std::vector { Placement::mid, Placement::side });

    for (const auto way : { Placement::mid, Placement::side })
        CHECK (editor.getSpectrumColour (way) == editor.getCurveColour (way));

    CHECK (editor.getCurveColour (Placement::mid) != editor.getCurveColour (Placement::side));

    // A sound in the middle alone shows in the middle's trace and not the side's; one on the side alone, the reverse.
    play (1.0f, 1.0f);
    CHECK (shows (Placement::mid));
    CHECK (showsNothing (Placement::side));

    editor.setVisible (false); // afresh, as when it shows again
    ticker.tickNow();
    editor.setVisible (true);
    ticker.tickNow();
    play (1.0f, -1.0f);
    CHECK (shows (Placement::side));
    CHECK (showsNothing (Placement::mid));

    // A band on Left: the left's and the right's traces as well; a sound on the left alone in the left's.
    setValue (song, eq, "band3Placement", (float) Placement::left);
    ticker.tickNow();
    REQUIRE (editor.getCurvesShown() == std::vector { Placement::left, Placement::right });
    CHECK (editor.getSpectrumColour (Placement::left) == editor.getCurveColour (Placement::left));
    CHECK (editor.getSpectrumColour (Placement::right) == editor.getCurveColour (Placement::right));
    editor.setVisible (false);
    ticker.tickNow();
    editor.setVisible (true);
    ticker.tickNow();
    play (1.0f, 0.0f);
    CHECK (shows (Placement::left));
    CHECK (showsNothing (Placement::right));
    play (0.0f, 1.0f);
    CHECK (shows (Placement::right));

    // Every band on Stereo: one trace, the louder of the two sides, in the device's colour.
    setValue (song, eq, "band3Placement", (float) Placement::stereo);
    ticker.tickNow();
    REQUIRE (editor.getCurvesShown() == std::vector { Placement::stereo });
    CHECK (shows (Placement::stereo));
}

TEST_CASE ("The EQ's analyzer, hidden while a loud sound plays and shown again in silence, shows the silence now")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto* processor = phazite::findProcessor<Eq> (phazite::makeDeviceHandle (s, eq));
    REQUIRE (processor != nullptr);
    ticker.tickNow();

    std::vector<float> sine (8192);

    for (size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * (double) i / processor->getSampleRate());

    processor->getOutputTap().push (sine.data(), sine.data(), (int) sine.size());
    ticker.tickNow();
    CHECK (editor.getSpectrumLevel (Eq::Placement::stereo, 1000.0) > -20.0f);

    editor.setVisible (false);
    ticker.tickNow();
    processor->getOutputTap().push (sine.data(), sine.data(), (int) sine.size());
    editor.setVisible (true);
    ticker.tickNow();
    CHECK (editor.getSpectrumLevel (Eq::Placement::stereo, 1000.0) < -100.0f);
}

TEST_CASE ("The EQ's curves are what is heard at its Mix: a cut half filled in at 50 %, the middle's and the side's alike")
{
    using Placement = Eq::Placement;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // A bell 12 dB down at 1 kHz on the side: the side's curve dips 12 dB at 100 %, and at 50 % to what is heard, -4.1 dB in
    // Minimum (the dry sound half, the bell's phase none at its middle), the middle's flat.
    setValue (song, eq, "band3Type", (float) Eq::BandType::bell);
    setValue (song, eq, "band3Frequency", 1000.0f);
    setValue (song, eq, "band3Gain", -12.0f);
    setValue (song, eq, "band3Placement", (float) Placement::side);
    editor.refresh();
    CHECK (editor.getCurveDecibels (Placement::side, 1000.0) == doctest::Approx (-12.0f).epsilon (0.01));

    setValue (song, eq, "mix", 0.5f);
    editor.refresh();
    const auto expected = (float) (20.0 * std::log10 (0.5 * (1.0 + std::pow (10.0, -12.0 / 20.0))));
    CHECK (editor.getCurveDecibels (Placement::side, 1000.0) == doctest::Approx (expected).epsilon (0.01));
    CHECK (editor.getCurveDecibels (Placement::mid, 1000.0) == doctest::Approx (0.0f).scale (1.0f).epsilon (0.01));

    // Each point of each way as Eq::getHeardMagnitude() says, which a sine through it measures (EqualizerTests.cpp), in Linear too.
    for (const auto phase : { 0.0f, 1.0f })
    {
        setValue (song, eq, "phase", phase);
        editor.refresh();
        std::vector<float> values;

        for (const auto& parameter : Eq::info.parameters)
            values.push_back (valueOf (s, eq, parameter.id.data()));

        for (const auto way : { Placement::mid, Placement::side })
            for (const auto hertz : { 300.0, 900.0, 1100.0, 5000.0 })
                CHECK (editor.getCurveDecibels (way, hertz)
                       == doctest::Approx (20.0 * std::log10 (Eq::getHeardMagnitude (values, hertz, 48000.0, way))).epsilon (0.01));
    }
}

TEST_CASE ("A dynamic EQ band's handle drags its Dynamic as one undo step, and its mark and the curve follow its gain as it plays")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    const auto device = phazite::makeDeviceHandle (s, eq);
    phazite::ui::EqEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // No handle until the band is dynamic; then one where its gain goes at its whole Dynamic, under its dot.
    CHECK_FALSE (editor.getDynamicHandlePosition (3).has_value());
    setValue (song, eq, "band4Gain", 3.0f);
    setValue (song, eq, "band4Dynamic", -9.0f);
    editor.refresh();
    const auto handle = editor.getDynamicHandlePosition (3);
    REQUIRE (handle.has_value());
    const auto height = (double) editor.getGraph().getHeight();
    CHECK (handle->x == doctest::Approx (editor.getDotPosition (3).x));
    CHECK (handle->y == doctest::Approx ((0.5 - (3.0 - 9.0) / 48.0) * height));

    // Dragged up 30 pixels: the Dynamic up by as many decibels, the band's frequency and gain as they were, one undo step.
    s.getHistory().clear();
    phazite::test::Mouse mouse (editor.getGraph());
    mouse.moveTo (handle->roundToInt());
    CHECK (editor.getGraph().getMouseCursor() == juce::MouseCursor (juce::MouseCursor::UpDownResizeCursor));
    mouse.press (handle->roundToInt());
    mouse.dragTo (handle->roundToInt() + juce::Point<int> (0, -30));
    mouse.release();
    mouse.pause();
    CHECK (valueOf (s, eq, "band4Dynamic") == doctest::Approx (-9.0 + 30.0 * 48.0 / height).epsilon (0.01));
    CHECK (valueOf (s, eq, "band4Gain") == doctest::Approx (3.0f));
    CHECK (valueOf (s, eq, "band4Frequency") == doctest::Approx (800.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Band 4 Dynamic"));
    phazite::undo (s);
    CHECK (valueOf (s, eq, "band4Dynamic") == doctest::Approx (-9.0f));
    editor.refresh();

    // A loud sound in the band: the gain it plays goes down, and the curve with it.
    auto* processor = phazite::findProcessor<Eq> (device);
    REQUIRE (processor != nullptr);
    processor->prepare (48000.0, 480);
    std::vector<float> values;

    for (const auto& parameter : Eq::info.parameters)
        values.push_back (valueOf (s, eq, parameter.id.data())); // the IDs are literals

    const auto before = editor.getCurvesWorkedOut();
    CHECK (editor.getShownGain (3) == doctest::Approx (3.0f));
    juce::AudioBuffer<float> buffer (2, 480);

    for (int block = 0; block < 50; ++block)
    {
        for (int i = 0; i < 480; ++i)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i,
                                  0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 800.0 * (block * 480 + i) / 48000.0));

        phazite::devices::ProcessContext context;
        context.channels = buffer.getArrayOfWritePointers();
        context.numChannels = 2;
        context.numSamples = buffer.getNumSamples();
        context.parameters = values;
        processor->process (context);
    }

    editor.refresh();
    editor.getGraph().createComponentSnapshot (editor.getGraph().getLocalBounds()); // paints, working the curves out
    CHECK (editor.getShownGain (3) == doctest::Approx (-6.0f).epsilon (0.02));
    CHECK (editor.getCurvesWorkedOut() > before);
}

TEST_CASE ("A small Dynamic's handle, within a dot's reach, is taken where it is pressed; and Make Dynamic gives a band one")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // Make Dynamic, as the dot's right-click menu offers it: -6 dB, one undo step.
    s.getHistory().clear();
    editor.makeDynamic (3);
    CHECK (valueOf (s, eq, "band4Dynamic") == doctest::Approx (-6.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Make Band 4 Dynamic"));

    // A Dynamic of -2 dB: its handle about 12 pixels under the dot, within the dot's reach. Pressed on the handle, the drag
    // moves the Dynamic; pressed on the dot, the band.
    setValue (song, eq, "band4Dynamic", -2.0f);
    editor.refresh();
    const auto dot = editor.getDotPosition (3);
    const auto handle = editor.getDynamicHandlePosition (3);
    REQUIRE (handle.has_value());
    CHECK (handle->getDistanceFrom (dot) < phazite::ui::GraphTint::dotRadius * 1.5f);

    phazite::test::Mouse mouse (editor.getGraph());
    mouse.press (handle->roundToInt());
    mouse.dragTo (handle->roundToInt() + juce::Point<int> (0, 20));
    mouse.release();
    mouse.pause();
    CHECK (valueOf (s, eq, "band4Dynamic") < -3.0f);
    CHECK (valueOf (s, eq, "band4Frequency") == doctest::Approx (800.0f));
    CHECK (valueOf (s, eq, "band4Gain") == doctest::Approx (0.0f));

    mouse.press (dot.roundToInt());
    mouse.dragTo (dot.roundToInt() + juce::Point<int> (0, -20));
    mouse.release();
    CHECK (valueOf (s, eq, "band4Gain") > 2.0f);
}

TEST_CASE ("The EQ's band tabs fit in one row in the default dock, each its number after its Type's picture in its colour: faint "
           "while off, the selected band's line under it")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, 552, 268); // the default dock

    // One row, side by side, each whole inside the editor.
    for (int band = 0; band < Eq::numBands; ++band)
    {
        CAPTURE (band);
        auto& tab = editor.getBandTab (band);
        CHECK (tab.isShowing());
        CHECK (editor.getLocalBounds().contains (tab.getBoundsInParent()));
        CHECK (tab.getY() == editor.getBandTab (0).getY());

        if (band > 0)
            CHECK (tab.getX() >= editor.getBandTab (band - 1).getRight());

        CHECK (editor.isBandTabOn (band) == (valueOf (s, eq, ("band" + std::to_string (band + 1) + "On").c_str()) > 0.5f));
    }

    CHECK (phazite::test::findCutControls (editor).isEmpty());

    const auto p = phazite::ui::getPalette (editor);
    const auto paint = [&p] (juce::Button& tab)
    {
        juce::Image image (juce::Image::ARGB, tab.getWidth(), tab.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (p.surface);
        tab.paintEntireComponent (g, false);
        return image;
    };
    // How far its pixels stand from the surface, all told, in the rows from a top to a bottom.
    const auto countInk = [&p] (const juce::Image& image, int top, int bottom)
    {
        auto ink = 0;

        for (int y = std::max (0, top); y < std::min (bottom, image.getHeight()); ++y)
        {
            for (int x = 0; x < image.getWidth(); ++x)
            {
                const auto pixel = image.getPixelAt (x, y);
                ink += std::abs (pixel.getRed() - p.surface.getRed()) + std::abs (pixel.getGreen() - p.surface.getGreen())
                       + std::abs (pixel.getBlue() - p.surface.getBlue());
            }
        }

        return ink;
    };

    // A band switched off: its curve and number faint, standing less from the surface; on again, as strong again.
    constexpr int band = 0;
    const auto on = valueOf (s, eq, "band1On") > 0.5f;
    editor.selectBand (3);
    const auto before = paint (editor.getBandTab (band));
    setValue (song, eq, "band1On", on ? 0.0f : 1.0f);
    editor.refresh();
    CHECK (editor.isBandTabOn (band) == ! on);
    const auto after = paint (editor.getBandTab (band));
    const auto all = std::numeric_limits<int>::max();
    CHECK ((countInk (on ? before : after, 0, all) > countInk (on ? after : before, 0, all)));

    // The selected band's line under its number, at the tab's foot; none under another's.
    auto& selected = editor.getBandTab (3);
    const auto foot = paint (selected);
    const auto footRows = phazite::ui::Space::xs;
    CHECK (countInk (foot, foot.getHeight() - footRows, all) > 0);
    CHECK (countInk (before, before.getHeight() - footRows, all) == 0);
}

TEST_CASE ("An EQ band's key heads its row: a click takes the band out of the sound, its row and tab faint, and its Undo brings it back")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    s.getHistory().clear();
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, 552, 268); // the default dock
    editor.selectBand (2);

    // The key, a PowerSwitch, at the head of the band's row, under the graph, left of the band's Type, lit while it is on.
    auto& key = editor.getBandSwitch();
    REQUIRE (dynamic_cast<phazite::ui::PowerSwitch*> (&key) != nullptr);
    REQUIRE (key.isShowing());
    CHECK (key.getTitle() == juce::String ("Band 3 On"));
    CHECK (key.getToggleState() == (valueOf (s, eq, "band3On") > 0.5f));
    const auto keyBounds = editor.getLocalArea (&key, key.getLocalBounds());
    auto* type = findControl<phazite::ui::PictureChoice> (editor, "Band 3 Type"); // its buttons, or its list
    REQUIRE (type != nullptr);
    CHECK (keyBounds.getRight() + phazite::ui::Space::xs < editor.getLocalArea (type, type->getLocalBounds()).getX());
    CHECK (keyBounds.getY() >= editor.getLocalArea (&editor.getGraph(), editor.getGraph().getLocalBounds()).getBottom());
    CHECK (phazite::test::findCutControls (editor).isEmpty());
    phazite::test::checkChildrenApart (editor);

    // At its title's right end, after the band's name (the owner, 2026-12-21: every switch at its element's right end), in
    // one place whichever band is selected.
    auto& title = *key.getParentComponent();
    CHECK (key.getRight() == title.getWidth());
    CHECK (key.getX() > phazite::ui::Space::xs);
    const auto nameInk = [&title, &key]
    {
        juce::Image image (juce::Image::ARGB, title.getWidth(), title.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        title.paint (g); // the name alone, not the key
        auto left = 0, right = 0;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                if (image.getPixelAt (x, y).getAlpha() > 0)
                    ++(x < key.getX() ? left : right);

        return std::pair (left, right);
    };
    CHECK (nameInk().first > 0);
    CHECK (nameInk().second == 0);

    for (int band = 0; band < Eq::numBands; ++band)
    {
        CAPTURE (band);
        editor.selectBand (band);
        CHECK (editor.getLocalArea (&key, key.getLocalBounds()) == keyBounds);
    }

    editor.selectBand (2);

    // How faint a control is drawn: its alpha and every parent's up to the editor.
    const auto shownAlpha = [&editor] (juce::Component& control)
    {
        auto alpha = 1.0f;

        for (auto* c = &control; c != nullptr && c != &editor; c = c->getParentComponent())
            alpha *= c->getAlpha();

        return alpha;
    };

    // Off by a click, one undo step: the curve's band out, its tab and its row faint; Undo brings it back.
    REQUIRE (key.getToggleState());
    phazite::test::Mouse mouse (key);
    mouse.click (key.getLocalBounds().getCentre());
    CHECK (valueOf (s, eq, "band3On") == doctest::Approx (0.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Band 3 On"));
    editor.refresh();
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK_FALSE (key.getToggleState());
    CHECK_FALSE (editor.isBandTabOn (2));
    CHECK (shownAlpha (*type) < 1.0f);
    CHECK (shownAlpha (key) == 1.0f); // the key itself stays whole, to be clicked again

    phazite::undo (s);
    editor.refresh();
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (key.getToggleState());
    CHECK (editor.isBandTabOn (2));
    CHECK (shownAlpha (*type) == 1.0f);

    // Another band selected: the same key, now that band's.
    setValue (song, eq, "band5On", 0.0f);
    editor.selectBand (4);
    CHECK (key.getTitle() == juce::String ("Band 5 On"));
    CHECK_FALSE (key.getToggleState());
}

TEST_CASE ("An EQ band type has one picture: its Type's list draws what its band's tab draws, a bell or a shelf turned over on "
           "its tab while it cuts")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto eq = addEq (song);
    phazite::ui::EqEditor editor ((phazite::makeDeviceHandle (s, eq)));
    phazite::test::TestWindow window (editor, 552, 268); // the default dock

    const auto choices = phazite::test::findAll<phazite::ui::PictureChoice> (editor);
    REQUIRE (choices.size() == 1);
    const auto& pictures = choices.getFirst()->getList().getOptionPictures();
    REQUIRE (pictures != nullptr);
    const juce::Rectangle<float> box { 2.0f, 3.0f, (float) phazite::ui::Space::xl, phazite::ui::TextSize::small };

    for (int type = 0; type <= (int) Eq::BandType::highCut; ++type)
    {
        CAPTURE (type);
        CHECK (pictures (type, box).toString() == phazite::ui::EqEditor::makeBandPicture (type, false, box).toString());

        const auto hasGain =
            type == (int) Eq::BandType::bell || type == (int) Eq::BandType::lowShelf || type == (int) Eq::BandType::highShelf;
        CHECK ((phazite::ui::EqEditor::makeBandPicture (type, true, box).toString()
                == phazite::ui::EqEditor::makeBandPicture (type, false, box).toString())
               == ! hasGain);
    }

    // The tab draws its band's picture: another type, another picture; a bell's turned over as its gain goes below 0 dB, a
    // cut's not.
    const auto p = phazite::ui::getPalette (editor);
    const auto paint = [&p, &editor]
    {
        auto& tab = editor.getBandTab (0);
        juce::Image image (juce::Image::ARGB, tab.getWidth(), tab.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (p.surface);
        tab.paintEntireComponent (g, false);
        return image;
    };
    const auto paintWith = [&] (Eq::BandType type, float gain)
    {
        setValue (song, eq, "band1On", 1.0f);
        setValue (song, eq, "band1Type", (float) type);
        setValue (song, eq, "band1Gain", gain);
        editor.refresh();
        return paint();
    };
    const auto same = [] (const juce::Image& a, const juce::Image& b)
    {
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    return false;

        return true;
    };

    const auto bellUp = paintWith (Eq::BandType::bell, 6.0f);
    const auto bellDown = paintWith (Eq::BandType::bell, -6.0f);
    const auto shelfUp = paintWith (Eq::BandType::lowShelf, 6.0f);
    const auto cutUp = paintWith (Eq::BandType::lowCut, 6.0f);
    const auto cutDown = paintWith (Eq::BandType::lowCut, -6.0f);
    CHECK (! same (bellUp, bellDown));
    CHECK (! same (bellUp, shelfUp));
    CHECK (same (cutUp, cutDown));
}
