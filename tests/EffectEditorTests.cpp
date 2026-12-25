// SPDX-License-Identifier: AGPL-3.0-or-later
// The Filter's, the saturator's, Age's, the delay's, Stereo's and the vocoder's editors
// (src/ui/devices/): a control for each parameter but the mix (the header's), what their pictures show, and the drags on
// them, each one undo step; the Filter's types on its response, and what does nothing as it is set shown faint. Motion's
// editor is in MotionTests.cpp.
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/age/Age.h"
#include "devices/delay/Delay.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/vocoder/Vocoder.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/WheelBurst.h"
#include "ui/devices/AgeEditor.h"
#include "ui/devices/DelayEditor.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceGraph.h"
#include "ui/devices/DeviceWindowContent.h"
#include "ui/devices/FilterEditor.h"
#include "ui/devices/GraphChoice.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/SaturatorEditor.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/devices/StereoEditor.h"
#include "ui/devices/VocoderEditor.h"
#include "ui/theme/LookAndFeel.h"

#include <cstdlib>
#include <functional>
#include <optional>
#include <set>
#include <utility>

namespace
{
using phazite::devices::Delay;
using phazite::devices::FilterEffect;
using phazite::devices::Saturator;

// A device on a track of its own song, open in a context of its own whose session plays it.
struct Song
{
    explicit Song (const char* typeID)
    {
        phazite::setSong (context, song.get());
        device = phazite::test::addOwnDevice (*song, phazite::getTrackIDs (*song)[0], typeID);
        REQUIRE (device.isValid());
        phazite::getSession (context)->update();
        song->getHistory().clear();
    }

    ~Song() { phazite::setSong (context, nullptr); }

    phazite::DeviceHandle getDevice() const { return phazite::makeDeviceHandle (*song, device); }
    float valueOf (const char* id) const { return phazite::getValueSetByHand (*song, phazite::ParameterRef { device, id }); }
    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID device;
};

void checkEveryParameterButMixHasAControl (const phazite::ui::DeviceEditorBase& editor, const phazite::devices::DeviceInfo& info)
{
    for (const auto& parameter : info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        CHECK ((editor.findControlForTests (parameter.id) != nullptr) == (parameter.id != phazite::devices::mixParameterID));
    }
}

// The area the Filter's curve is drawn in: inside its frame's pixel, under the row its types sit on at its top.
juce::Rectangle<float> getFilterCurveArea (const juce::Component& graph)
{
    return graph.getLocalBounds().toFloat().reduced (1.0f).withTrimmedTop (
        (float) (phazite::ui::Space::xs + phazite::ui::GraphChoice::rowHeight));
}
} // namespace

TEST_CASE ("The Filter's editor has a control for each parameter but the mix, and its dot drags the cutoff and resonance as one undo step")
{
    Song song (FilterEffect::typeID);
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::FilterEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::FilterEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    checkEveryParameterButMixHasAControl (editor, FilterEffect::info);
    phazite::test::checkChildrenApart (editor);

    // From fully open, a drag to the middle and up: a lower cutoff and more resonance, one step named after the cutoff.
    auto& graph = editor.getGraph();
    phazite::test::Mouse mouse (graph);
    const auto middle = graph.getLocalBounds().getCentre();
    const auto pressed = editor.getDotPosition().roundToInt();
    mouse.press (pressed);
    mouse.dragTo (middle);
    mouse.dragTo ({ middle.x, pressed.y - juce::roundToInt (0.6f * getFilterCurveArea (graph).getHeight()) });
    mouse.release();
    CHECK (song.valueOf ("cutoff") < 2000.0f);
    CHECK (song.valueOf ("cutoff") > 200.0f);
    CHECK (song.valueOf ("resonance") > 0.6f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Cutoff"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("cutoff") == doctest::Approx (FilterEffect::info.parameters[FilterEffect::cutoff].defaultValue));
    CHECK (song.valueOf ("resonance") == doctest::Approx (0.1f));

    // The wheel turns the drive.
    mouse.wheel (middle, 0.5f);
    CHECK (song.valueOf ("drive") > 0.5f);
}

TEST_CASE ("The Filter's graph runs from 20 Hz to 20 kHz evenly by octaves across, and a drag moves the resonance from none to all up it")
{
    // The axes as the graph says it draws them, apart from its own code: its curve inside its edge's pixel and under its
    // types, 20 Hz at the left, 20 kHz at the right, each octave as wide as the next; a drag up moves the resonance from 0 at
    // the bottom to 1 at the top, though the dot rides the curve.
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto& graph = editor.getGraph();
    const auto area = getFilterCurveArea (graph);
    const auto frequencyAt = [area] (int x) { return 20.0 * std::pow (1000.0, ((double) x - area.getX()) / area.getWidth()); };
    const auto resonanceAt = [area] (int y) { return (area.getBottom() - (double) y) / area.getHeight(); };

    // A drag from the dot by as far as 1 kHz at half the resonance is from where the values put it, and one to 100 Hz near
    // the top: each moves the values as far as the pointer went (from where they were: known bug 116), and lands on the
    // values there. A press away from the dot moves nothing.
    for (const auto& [hz, resonance] : { std::pair (1000.0, 0.5), std::pair (100.0, 0.9) })
    {
        CAPTURE (hz);
        const juce::Point<float> wanted ((float) (area.getX() + std::log (hz / 20.0) / std::log (1000.0) * area.getWidth()),
                                         (float) (area.getBottom() - resonance * area.getHeight()));
        phazite::test::Mouse mouse (graph);
        const juce::Point<float> before (
            (float) (area.getX() + std::log (song.valueOf ("cutoff") / 20.0) / std::log (1000.0) * area.getWidth()),
            area.getBottom() - song.valueOf ("resonance") * area.getHeight());
        const auto pressed = editor.getDotPosition().roundToInt();
        const auto target = pressed + (wanted - before).roundToInt();
        mouse.press (pressed);
        mouse.dragTo (target);
        mouse.release();
        mouse.pause();
        ticker.tickNow();
        const auto landed = before + (target - pressed).toFloat();

        CHECK (song.valueOf ("cutoff")
               == doctest::Approx (20.0 * std::pow (1000.0, (landed.x - area.getX()) / area.getWidth())).epsilon (0.002));
        CHECK (song.valueOf ("cutoff") == doctest::Approx (hz).epsilon (0.03)); // a pixel is under 3 % of a frequency
        CHECK (song.valueOf ("resonance") == doctest::Approx (resonance).epsilon (0.03));
        CHECK (song.valueOf ("resonance") == doctest::Approx ((area.getBottom() - landed.y) / area.getHeight()).epsilon (0.002));
        // The dot at the cutoff, on the curve there.
        const phazite::ui::graph::LevelAxis levels { area, -48.0f, 24.0f };
        CHECK (editor.getDotPosition().x == doctest::Approx (landed.x).epsilon (0.002));
        CHECK (editor.getDotPosition().y
               == doctest::Approx (juce::jlimit (area.getY() + phazite::ui::GraphTint::dotRadius,
                                                 area.getBottom() - phazite::ui::GraphTint::dotRadius,
                                                 levels.yFor (editor.getCurveDecibels (song.valueOf ("cutoff")))))
                      .epsilon (0.002));

        // Pressed away from it, and let go: nothing moves (since S6.9 a press beside the dot no longer puts it there).
        const juce::Point<int> away (juce::roundToInt (area.getX() + area.getWidth() * 0.2f),
                                     juce::roundToInt (area.getBottom() - area.getHeight() * 0.3f));
        const auto cutoff = song.valueOf ("cutoff"), resonanceBefore = song.valueOf ("resonance");
        REQUIRE (std::abs (song.valueOf ("cutoff") - frequencyAt (away.x)) > 1.0);
        mouse.press (away);
        mouse.release();
        mouse.pause();
        CHECK (song.valueOf ("cutoff") == cutoff);
        CHECK (song.valueOf ("resonance") == resonanceBefore);
        CHECK (resonanceAt (away.y) > 0.0); // the place pressed is inside the graph
    }
}

TEST_CASE ("The Filter's Character is two buttons, Clean and Driven, a click picking one as one undo step; its Quality three")
{
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto* characters = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("character"));
    REQUIRE (characters != nullptr);
    REQUIRE (characters->getNumButtons() == 2);
    CHECK (characters->getButton (0).getToggleState());
    CHECK (characters->getButton (1).getTitle() == juce::String ("Character: Driven"));
    auto* quality = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("quality"));
    REQUIRE (quality != nullptr);
    CHECK (quality->getNumButtons() == 3);
    CHECK (quality->getButton (2).getButtonText() == juce::String ("8x"));

    phazite::test::Mouse mouse (characters->getButton (1));
    mouse.click (characters->getButton (1).getLocalBounds().getCentre());
    CHECK (song.valueOf ("character") == doctest::Approx (1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Character"));
    CHECK (characters->getButton (1).getToggleState());
    phazite::undo (*song.song);
    CHECK (song.valueOf ("character") == doctest::Approx (0.0f));

    // Its graph draws Driven's response to a quiet sound: at the top of the Resonance, a peak far off its top.
    std::vector<float> values;

    for (const auto& parameter : FilterEffect::info.parameters)
        values.push_back (parameter.defaultValue);

    values[FilterEffect::cutoff] = 1000.0f;
    values[FilterEffect::resonance] = 1.0f;
    values[FilterEffect::character] = 1.0f;
    CHECK (FilterEffect::getMagnitude (values, 1000.0, 48000.0) > 100.0);
    values[FilterEffect::character] = 0.0f;
    CHECK (FilterEffect::getMagnitude (values, 1000.0, 48000.0) < 30.0);
}

TEST_CASE ("The Filter's curve is what is heard at its Mix: the cut filled in under 100 %, and Sample & Hold says its Mix instead")
{
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto set = [&song] (const char* id, float value)
    {
        auto parameter = song.getDevice().getParameter (id);
        parameter.setValue (value);
    };

    // A 24 dB low-pass at 1 kHz: three octaves above it, far down at 100 %; at 50 %, what came in fills it to half, -6 dB.
    set ("cutoff", 1000.0f);
    ticker.tickNow();
    CHECK (editor.getCurveDecibels (8000.0) < -40.0f);
    CHECK_FALSE (editor.getReadout().contains ("Mix"));

    set ("mix", 0.5f);
    ticker.tickNow();
    CHECK (editor.getCurveDecibels (8000.0) == doctest::Approx (-6.0f).epsilon (0.02));
    CHECK (std::abs (editor.getCurveDecibels (100.0)) < 0.1f); // the low-pass's phase there takes a little off
    CHECK_FALSE (editor.getReadout().contains ("Mix"));

    // Sample & Hold has no single response to draw at a Mix: its readout says it.
    set ("filterType", (float) phazite::devices::dsp::FilterMode::sampleAndHold);
    ticker.tickNow();
    CHECK (editor.getReadout().contains ("Mix 50%"));
    set ("mix", 1.0f);
    ticker.tickNow();
    CHECK_FALSE (editor.getReadout().contains ("Mix"));
}

TEST_CASE ("The Filter's types sit on its response at its top left, its readout after them: buttons where they fit whole, a click "
           "picking one as one undo step; else their list with pictures")
{
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 1192, 398);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto& graph = editor.getGraph();
    auto& types = editor.getTypeChoice();
    const auto numTypes = (int) std::size (phazite::devices::dsp::filterModeIDs);
    const auto checkLit = [&] (int type)
    {
        for (int each = 0; each < numTypes; ++each)
        {
            CAPTURE (each);
            CHECK (editor.getTypeButton (each).getToggleState() == (each == type));
        }
    };

    // Inside the response's frame, Space::xs from its top and left edges; the readout after them on their row or under it,
    // and the curve (with its dot) under them: nothing under the pictures.
    const auto checkPlaced = [&]
    {
        ticker.tickNow();
        const auto frame = graph.getLocalBounds().reduced (1);
        const auto shown = graph.getLocalArea (&types, types.getLocalBounds());
        CHECK (graph.isParentOf (&types));
        CHECK (types.isShowing());
        CHECK (shown.getX() == frame.getX() + phazite::ui::Space::xs);
        CHECK (shown.getY() == frame.getY() + phazite::ui::Space::xs);
        CHECK (shown.getRight() <= frame.getRight() - phazite::ui::Space::xs);
        for (const auto& words : { editor.getReadoutBox(), editor.getLegendBox() })
        {
            if (words.isEmpty())
                continue;

            CHECK_FALSE (words.intersects (shown.toFloat()));
            CHECK ((words.getX() >= (float) shown.getRight() || words.getY() >= (float) shown.getBottom()));
            CHECK (words.getRight() <= (float) frame.getRight());
        }

        CHECK_FALSE (editor.getReadoutBox().intersects (editor.getLegendBox()));
        CHECK (editor.getDotPosition().y - phazite::ui::GraphTint::dotRadius >= (float) shown.getBottom());

        // Its axes' numbers clear of the readout and the legend, on the types' row or under it.
        const auto* axes = dynamic_cast<const phazite::ui::graph::AxisLabels*> (&graph);
        REQUIRE (axes != nullptr);
        CHECK_FALSE (axes->getAxisLabels().empty());

        for (const auto& label : axes->getAxisLabels())
        {
            CAPTURE (label.text);
            CHECK_FALSE (label.box.intersects (editor.getReadoutBox()));
            CHECK_FALSE (label.box.intersects (editor.getLegendBox()));
        }
    };

    // Wide, the nine buttons, each named in its tooltip and its title, drawn rather than written; Low Pass lit at first.
    REQUIRE (graph.getWidth() - 2 - 2 * phazite::ui::Space::xs >= types.getButtonsWidth());
    checkPlaced();
    CHECK (types.showsButtons());
    CHECK_FALSE (editor.getReadoutBox().isEmpty());
    CHECK_FALSE (editor.getLegendBox().isEmpty());
    CHECK (editor.getReadoutBox().getY() < (float) graph.getLocalArea (&types, types.getLocalBounds()).getBottom()); // on their row

    for (int type = 0; type < numTypes; ++type)
    {
        CAPTURE (type);
        auto& button = editor.getTypeButton (type);
        CHECK (button.isShowing());
        CHECK (graph.isParentOf (&button));
        CHECK ((editor.getHeader() == nullptr || ! editor.getHeader()->isParentOf (&button)));
        const auto name = phazite::toString (FilterEffect::info.parameters[FilterEffect::filterType].choices[(size_t) type]);
        CHECK (button.getTooltip() == name);
        CHECK (button.getTitle().contains (name));
    }

    checkLit (0);

    // Comb +: a click, one undo step, and its button lit alone.
    auto& comb = editor.getTypeButton ((int) phazite::devices::dsp::FilterMode::combPlus);
    phazite::test::Mouse mouse (comb);
    mouse.click (comb.getLocalBounds().getCentre());
    CHECK (song.valueOf ("filterType") == doctest::Approx ((float) phazite::devices::dsp::FilterMode::combPlus));
    CHECK (song.describeUndo() == juce::String ("Undo Change Type"));
    ticker.tickNow();
    checkLit ((int) phazite::devices::dsp::FilterMode::combPlus);
    CHECK (editor.getReadout().startsWith ("Comb +"));

    // Undone, Low Pass lit again; the Phaser set elsewhere (automation, a preset), the Phaser lit.
    phazite::undo (*song.song);
    ticker.tickNow();
    checkLit (0);
    auto type = song.getDevice().getParameter ("filterType");
    type.setValue ((float) phazite::devices::dsp::FilterMode::phaser);
    ticker.tickNow();
    checkLit ((int) phazite::devices::dsp::FilterMode::phaser);

    // At the default dock, and at a third of it: the buttons where the response's row has room for each picture whole (at
    // their own width, or narrower down to their least: GraphChoice), else the list, as wide as its names or the room,
    // showing the type set; placed the same.
    for (const auto& size : { juce::Point<int> (552, 260), juce::Point<int> (552 / 3, 272) })
    {
        CAPTURE (size.x);
        editor.setSize (size.x, size.y);

        for (int page = 0; page < editor.getLayout().getNumPages() && ! graph.isShowing(); ++page)
            editor.getLayout().showPage (page);

        REQUIRE (graph.isShowing());
        checkPlaced();

        // At the default dock the readout drops to the row under the types (checkPlaced() kept the numbers clear of it there).
        if (size.x == 552)
        {
            CHECK_FALSE (editor.getReadoutBox().isEmpty());
            CHECK (editor.getReadoutBox().getY() >= (float) graph.getLocalArea (&types, types.getLocalBounds()).getBottom());
        }

        const auto room = graph.getWidth() - 2 - 2 * phazite::ui::Space::xs;
        CHECK (types.showsButtons() == (room >= types.getLeastButtonsWidth()));

        if (! types.showsButtons())
        {
            CHECK (types.getList().isShowing());
            CHECK (types.getWidth() == std::min (types.getListWidth(), room));
            CHECK (types.getList().getSelectedItemIndex() == (int) phazite::devices::dsp::FilterMode::phaser);
        }
    }
}

TEST_CASE ("The Filter's editor shows whole at 552 by 260, its response first, taking the width; wider, the response wider")
{
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    auto& layout = editor.getLayout();
    auto& graph = editor.getGraph();
    const auto check = [&]
    {
        CHECK_FALSE (layout.usesPages());

        for (int column = 0; column < layout.getNumColumns(); ++column)
        {
            CAPTURE (column);
            CHECK_FALSE (layout.usesTabs (column));
        }

        CHECK (editor.getMoreButton() == nullptr);
        CHECK (phazite::test::findCutControls (editor).isEmpty());
        phazite::test::checkChildrenApart (editor);
        CHECK (graph.isShowing());

        for (const auto* id : { "cutoff", "resonance", "filterSlope", "character", "drive", "quality" })
        {
            CAPTURE (id);
            const auto* control = editor.findControlForTests (id);
            REQUIRE (control != nullptr);
            CHECK (control->isShowing());
            CHECK (editor.getLocalArea (&graph, graph.getLocalBounds()).getRight()
                   < editor.getLocalArea (control, control->getLocalBounds()).getX());
        }

        // Slope two buttons, Quality three; Cutoff and Resonance the large knobs.
        CHECK (dynamic_cast<const phazite::ui::ChoiceButtons*> (editor.findControlForTests ("filterSlope")) != nullptr);
        CHECK (dynamic_cast<const phazite::ui::ChoiceButtons*> (editor.findControlForTests ("quality")) != nullptr);
        CHECK (editor.findControlForTests ("cutoff")->getWidth() >= phazite::ui::knobSize);
    };

    check();
    CHECK (graph.getWidth() >= phazite::ui::GraphTint::minimumWidth);
    const auto narrow = graph.getWidth();

    editor.setSize (1192, 398);
    check();
    CHECK (graph.getWidth() > narrow);
    CHECK (graph.getWidth() > editor.getWidth() / 2);
}

TEST_CASE ("What does nothing as the Filter is set shows faint and still, its menu opening: the Slope and Clean or Driven on a comb, "
           "the Quality while it plays Clean undriven; an Undo brings them back")
{
    const phazite::test::ScopedDisplay display;
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto* slope = editor.findControlForTests ("filterSlope");
    auto* character = editor.findControlForTests ("character");
    auto* drive = editor.findControlForTests ("drive");
    auto* quality = editor.findControlForTests ("quality");
    REQUIRE (slope != nullptr);
    REQUIRE (character != nullptr);
    REQUIRE (drive != nullptr);
    REQUIRE (quality != nullptr);
    const auto set = [&song] (const char* id, float value)
    {
        auto parameter = song.getDevice().getParameter (id);
        parameter.setValue (value);
    };
    const auto check = [&] (bool slopeActs, bool characterActs, bool qualityActs)
    {
        ticker.tickNow();
        CHECK ((slope->getAlpha() < 1.0f) != slopeActs);
        CHECK ((character->getAlpha() < 1.0f) != characterActs);
        CHECK ((quality->getAlpha() < 1.0f) != qualityActs);
        CHECK (juce::exactlyEqual (drive->getAlpha(), 1.0f)); // Clean saturates what goes into every type

        // Still, not disabled: a disabled control would take no right-click, and so show no menu.
        for (auto* control : { slope, character, quality })
        {
            CHECK (control->isEnabled());

            if (auto* choice = dynamic_cast<phazite::ui::ChoiceButtons*> (control))
                for (int i = 0; i < choice->getNumButtons(); ++i)
                    CHECK (choice->getButton (i).isEnabled());
        }
    };

    // A low-pass, Clean, its Drive at 0 dB: the sound passes at its own rate, whatever the Quality.
    check (true, true, false);

    // A click on the Quality's 8x changes nothing; a right-click there still opens its menu.
    auto* buttons = dynamic_cast<phazite::ui::ChoiceButtons*> (quality);
    REQUIRE (buttons != nullptr);
    auto& eight = buttons->getButton (2);
    const auto centre = editor.getLocalArea (&eight, eight.getLocalBounds()).getCentre();
    phazite::test::Mouse mouse (editor);
    mouse.click (centre);
    CHECK (song.valueOf ("quality") == doctest::Approx (0.0f));
    CHECK_FALSE (song.song->getHistory().canUndo());
    mouse.pause();
    mouse.click (centre, juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();

    // Driven, or Clean with the Drive up: the Quality acts.
    set ("drive", 6.0f);
    check (true, true, true);
    set ("drive", 0.0f);
    set ("character", 1.0f);
    check (true, true, true);

    // A comb (picked in the types' list on the response, which the default dock's graph shows rather than the nine
    // pictures: one undo step): no Slope, no Driven filter, so it plays Clean undriven.
    song.song->getHistory().clear();
    auto& types = editor.getTypeChoice();
    REQUIRE_FALSE (types.showsButtons());
    types.getList().setSelectedItemIndex ((int) phazite::devices::dsp::FilterMode::combPlus, juce::sendNotificationSync);
    REQUIRE (song.valueOf ("filterType") == doctest::Approx ((float) phazite::devices::dsp::FilterMode::combPlus));
    check (false, false, false);

    // Undone, a low-pass Driven again.
    phazite::undo (*song.song);
    check (true, true, true);
}

TEST_CASE ("The wheel over the Filter's response turns its Drive, which its readout names while it turns, at 0 dB too")
{
    Song song (FilterEffect::typeID);
    phazite::ui::FilterEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto& graph = editor.getGraph();
    ticker.tickNow();
    CHECK (editor.getRightReadout().isEmpty()); // no drive

    // A notch down at 0 dB turns nothing, and the readout names the Drive while the wheel turns it.
    phazite::test::Mouse mouse (graph);
    const auto middle = graph.getLocalBounds().getCentre();
    mouse.wheel (middle, -0.5f);
    CHECK (song.valueOf ("drive") == doctest::Approx (0.0f));
    CHECK (editor.getRightReadout().contains ("Drive"));
    CHECK (editor.getRightReadout().contains ("0.0 dB"));

    // Up a notch: the Drive turned, its readout saying so; once the wheel rests, the readout goes, and the graph repaints.
    mouse.wheel (middle, 0.5f);
    CHECK (song.valueOf ("drive") > 0.5f);
    CHECK (editor.getRightReadout().contains ("Drive"));
    mouse.wheel (middle, -0.5f);
    CHECK (song.valueOf ("drive") == doctest::Approx (0.0f));
    ticker.tickNow();
    window.takeRepaintedArea();
    phazite::ui::WheelBurst::endAll();
    CHECK (editor.getRightReadout().isEmpty());
    ticker.tickNow();
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());
}

TEST_CASE ("The saturator's editor picks its shape with pictures of their curves on its curve, and a drag up the curve turns the "
           "drive")
{
    Song song (Saturator::typeID);
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::SaturatorEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::SaturatorEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    checkEveryParameterButMixHasAControl (editor, Saturator::info);
    phazite::test::checkChildrenApart (editor);

    // Each shape on the curve, inside its frame, drawn rather than written, its tooltip saying how it sounds; Soft lit at
    // first; none in the header.
    const auto frame = editor.getCurveFrame();
    for (int shape = 0; shape < 6; ++shape)
    {
        CAPTURE (shape);
        auto& button = editor.getShapeButton (shape);
        const auto name = phazite::toString (Saturator::info.parameters[Saturator::shape].choices[(size_t) shape]);
        CHECK (button.isShowing());
        CHECK (editor.getCurve().isParentOf (&button));
        CHECK_FALSE (editor.getHeader()->isParentOf (&button));
        CHECK (frame.contains (editor.getCurve().getLocalArea (&button, button.getLocalBounds()).toFloat()));
        CHECK (button.getButtonText().isEmpty());
        CHECK (button.getTitle().contains (name));
        CHECK (button.getTooltip().startsWith (name + ": "));
        CHECK (button.getTooltip().length() > name.length() + 10);
    }

    // A click on Fold picks it, as one undo step.
    CHECK (editor.getShapeButton (0).getToggleState());
    CHECK (editor.getShapeButton (4).getTooltip().startsWith ("Fold: "));
    phazite::test::Mouse mouse (editor.getShapeButton (4));
    mouse.click (editor.getShapeButton (4).getLocalBounds().getCentre());
    CHECK (song.valueOf ("shape") == doctest::Approx (4.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Shape"));
    CHECK (editor.getShapeButton (4).getToggleState());
    CHECK_FALSE (editor.getShapeButton (0).getToggleState());

    // Return on a shape picks it, as one undo step too.
    CHECK (editor.getShapeButton (2).getWantsKeyboardFocus());
    static_cast<juce::Component&> (editor.getShapeButton (2)).keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (song.valueOf ("shape") == doctest::Approx (2.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Shape"));
    CHECK (editor.getShapeButton (2).getToggleState());

    // A drag up the curve turns the drive up.
    auto& curve = editor.getCurve();
    phazite::test::Mouse curveMouse (curve);
    const auto centre = curve.getLocalBounds().getCentre();
    curveMouse.press (centre);
    curveMouse.dragTo (centre - juce::Point<int> (0, 10));
    curveMouse.dragTo (centre - juce::Point<int> (0, 30));
    curveMouse.release();
    CHECK (song.valueOf ("drive") > 6.5f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Drive"));

    // Six shapes, Crush last.
    CHECK (editor.getShapeButton (5).getTooltip().startsWith ("Crush: "));
    phazite::test::Mouse crushMouse (editor.getShapeButton (5));
    crushMouse.click (editor.getShapeButton (5).getLocalBounds().getCentre());
    CHECK (song.valueOf ("shape") == doctest::Approx (5.0f));
}

TEST_CASE ("The saturator's editor switches its Band by its button over Listen, drags the band's edges, and listens to the band "
           "while it shows")
{
    Song song (Saturator::typeID);
    const auto device = song.getDevice();
    phazite::ui::SaturatorEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();

    // The Band's button, over Listen at the cuts' right: off at first, a click turns it on as one undo step.
    auto* bandSwitch = dynamic_cast<juce::Button*> (editor.findControlForTests ("band"));
    REQUIRE (bandSwitch != nullptr);
    CHECK_FALSE (bandSwitch->getToggleState());
    phazite::test::Mouse switchMouse (*bandSwitch);
    switchMouse.click (bandSwitch->getLocalBounds().getCentre());
    CHECK (song.valueOf ("band") == doctest::Approx (1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Band"));

    // Its picture shows the band from 3 kHz to the top: its low edge dragged left lowers the Low Cut alone, as one undo step,
    // and its high edge, at the right, dragged left lowers the High Cut.
    auto& view = editor.getBandView();
    const auto y = view.getHeight() / 2;
    phazite::test::Mouse mouse (view);
    const juce::Point<int> from (juce::roundToInt (editor.getEdgeX (false)), y), to (juce::roundToInt (editor.getEdgeX (true)) - 1, y);
    CHECK (view.getLocalBounds().contains (from));
    CHECK (view.getLocalBounds().contains (to));
    mouse.press (from);
    mouse.dragTo (from - juce::Point<int> (15, 0));
    mouse.dragTo (from - juce::Point<int> (30, 0));
    mouse.release();
    CHECK (song.valueOf ("bandLow") < 2500.0f);
    CHECK (song.valueOf ("bandLow") > 500.0f);
    CHECK (song.valueOf ("bandHigh") == doctest::Approx (20000.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Band Low Cut"));
    ticker.tickNow();
    CHECK (editor.getEdgeX (false) == doctest::Approx ((float) from.x - 30.0f).epsilon (0.02));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("bandLow") == doctest::Approx (3000.0f));

    mouse.pause();
    mouse.press (to);
    mouse.dragTo (to - juce::Point<int> (40, 0));
    mouse.release();
    CHECK (song.valueOf ("bandHigh") < 15000.0f);
    CHECK (song.valueOf ("bandLow") == doctest::Approx (3000.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Band High Cut"));
    phazite::undo (*song.song);

    // The High Cut set under an octave above the Low Cut plays an octave above it, where its edge is drawn: a drag of that
    // edge starts there, not from the knob's value, and stops an octave above the Low Cut; after it, the High Cut's knob shows
    // what plays.
    const auto setByHand = [&] (const char* id, float value)
    {
        phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, id }, value);
        ticker.tickNow();
    };

    setByHand ("bandHigh", 300.0f);
    const auto drawnTo = editor.getEdgeX (true);
    CHECK (drawnTo > editor.getEdgeX (false) + 10.0f); // 6 kHz, an octave above the Low Cut
    const juce::Point<int> toEdge (juce::roundToInt (drawnTo) - 1, y);
    mouse.pause();
    mouse.press (toEdge);
    mouse.dragTo (toEdge + juce::Point<int> (5, 0));
    mouse.dragTo (toEdge + juce::Point<int> (10, 0));
    mouse.release();
    CHECK (song.valueOf ("bandHigh") > 6000.0f);
    CHECK (song.valueOf ("bandHigh") < 12000.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Band High Cut"));
    ticker.tickNow();
    CHECK (editor.getEdgeX (true) == doctest::Approx (drawnTo + 10.0f).epsilon (0.02));

    mouse.pause();
    const juce::Point<int> raisedTo (juce::roundToInt (editor.getEdgeX (true)) - 1, y);
    mouse.press (raisedTo);
    mouse.dragTo (raisedTo - juce::Point<int> (100, 0));
    mouse.dragTo (raisedTo - juce::Point<int> (200, 0));
    mouse.release();
    CHECK (song.valueOf ("bandHigh") == doctest::Approx (6000.0f));

    // A drag of the Low Cut up pushes the High Cut ahead of it, an octave above, in the same undo step; brought back down in
    // the same drag, the Low Cut lets the High Cut back to where it was.
    setByHand ("bandHigh", 8000.0f);
    const juce::Point<int> fromEdge (juce::roundToInt (editor.getEdgeX (false)), y);
    mouse.pause();
    mouse.press (fromEdge);
    mouse.dragTo (fromEdge + juce::Point<int> (40, 0));
    mouse.dragTo (fromEdge + juce::Point<int> (80, 0));
    CHECK (song.valueOf ("bandLow") > 4000.0f);
    CHECK (song.valueOf ("bandHigh") == doctest::Approx (2.0f * song.valueOf ("bandLow")));
    mouse.dragTo (fromEdge + juce::Point<int> (4, 0));
    mouse.release();
    CHECK (song.valueOf ("bandLow") < 4000.0f);
    CHECK (song.valueOf ("bandHigh") == doctest::Approx (8000.0f));

    mouse.pause();
    const juce::Point<int> movedFrom (juce::roundToInt (editor.getEdgeX (false)), y);
    mouse.press (movedFrom);
    mouse.dragTo (movedFrom + juce::Point<int> (40, 0));
    mouse.dragTo (movedFrom + juce::Point<int> (80, 0));
    mouse.release();
    const auto pushedFrom = song.valueOf ("bandLow");
    CHECK (pushedFrom > 4000.0f);
    CHECK (song.valueOf ("bandHigh") == doctest::Approx (2.0f * pushedFrom));
    CHECK (song.describeUndo() == juce::String ("Undo Change Band Low Cut"));
    phazite::undo (*song.song); // both, as one step
    CHECK (song.valueOf ("bandLow") < 4000.0f);
    CHECK (song.valueOf ("bandHigh") == doctest::Approx (8000.0f));

    // Its picture listens to what goes in and out.
    REQUIRE (phazite::findScope (device) != nullptr);
    ticker.tickNow();
    CHECK (phazite::findScope (device)->isListening());

    // Listen: only while it is on, and the editor shows, does the saturator play the band alone; hidden, the editor asks no
    // more, and the sound comes back half a second later.
    auto* saturator = phazite::findProcessor<Saturator> (device);
    REQUIRE (saturator != nullptr);
    phazite::test::HeldClock clock;
    auto& listen = editor.getListenButton();
    CHECK (listen.getTitle() == juce::String ("Listen"));
    ticker.tickNow();
    CHECK_FALSE (saturator->isPlayingBand());
    phazite::test::Mouse listenMouse (listen);
    listenMouse.click (listen.getLocalBounds().getCentre());
    CHECK (listen.getToggleState());
    ticker.tickNow();
    CHECK (saturator->isPlayingBand());

    editor.setVisible (false);
    clock.advance (501.0);
    ticker.tickNow();
    CHECK_FALSE (saturator->isPlayingBand());
}

TEST_CASE ("Age's editor shows the record or the tape under two tabs, switches each part, and drags for the wow")
{
    using phazite::devices::Age;
    Song song (Age::typeID);
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::AgeEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::AgeEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    checkEveryParameterButMixHasAControl (editor, Age::info);
    phazite::test::checkChildrenApart (editor);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto size = editor.getBounds();

    // Two tabs, Record and Tape, the record's first.
    auto* tabs = editor.getModeTabs();
    REQUIRE (tabs != nullptr);
    REQUIRE (tabs->getNumTabs() == 2);
    CHECK (tabs->getTab (0).getButtonText() == juce::String ("Record"));
    CHECK (tabs->getTab (1).getButtonText() == juce::String ("Tape"));
    CHECK (tabs->getTab (0).getTooltip().startsWith ("Record: "));
    CHECK (editor.getShownMode() == 0);
    CHECK_FALSE (editor.showsTape());

    const auto shows = [&editor] (const char* id)
    {
        const auto* control = editor.findControlForTests (id);
        return control != nullptr && control->isShowing();
    };

    for (const auto* id : { "wow", "wowRate", "flutter", "hiss", "crackle", "density", "distortion", "width", "bassMono", "lowCut",
                            "highCut", "wobble", "noise", "drive", "stereo", "band" })
    {
        CAPTURE (id);
        CHECK (shows (id));
    }

    CHECK_FALSE (shows ("dropouts"));
    CHECK_FALSE (shows ("headBump"));

    // The record: a drag up it, more wow, one step named after it.
    auto& record = editor.getRecord();
    CHECK (record.getTitle() == juce::String ("Age"));
    phazite::test::checkChildrenApart (record);
    phazite::test::Mouse mouse (record);
    const auto centre = editor.getRecordCentre().roundToInt();
    CHECK (record.getLocalBounds().contains (centre));
    mouse.press (centre);
    mouse.dragTo (centre - juce::Point<int> (0, 10));
    mouse.dragTo (centre - juce::Point<int> (0, 40));
    mouse.release();
    CHECK (song.valueOf ("wow") > 8.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Wow"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("wow") == doctest::Approx (4.0f));

    // The wheel turns the record faster.
    mouse.pause();
    mouse.wheel (centre, 0.5f);
    CHECK (song.valueOf ("wowRate") > 0.56f);

    // A drag up the pitch's strip, under the record, is the wow too.
    mouse.pause();
    const auto strip = editor.getPitchArea();
    CHECK (strip.getY() > centre.y);
    const auto wowBefore = song.valueOf ("wow");
    mouse.press (strip.getCentre());
    mouse.dragTo (strip.getCentre() - juce::Point<int> (0, 10));
    mouse.dragTo (strip.getCentre() - juce::Point<int> (0, 30));
    mouse.release();
    CHECK (song.valueOf ("wow") > wowBefore);
    CHECK (song.describeUndo() == juce::String ("Undo Change Wow"));
    phazite::undo (*song.song);

    // Each part's switch: a click turns it off, as one undo step.
    for (const auto* id : { "wobble", "noise", "drive", "stereo", "band" })
    {
        CAPTURE (id);
        auto* control = dynamic_cast<juce::Button*> (editor.findControlForTests (id));
        REQUIRE (control != nullptr);
        CHECK (control->getToggleState());
        CHECK (control->isShowing());
        phazite::test::Mouse click (*control);
        click.click (control->getLocalBounds().getCentre());
        CHECK (song.valueOf (id) == doctest::Approx (0.0f));
        CHECK (song.describeUndo().startsWith ("Undo Change"));
    }

    // Each part shows faint while it is off: the Tone's knobs with it.
    ticker.tickNow();
    CHECK (editor.findControlForTests ("lowCut")->getParentComponent()->getAlpha() < 1.0f);
    CHECK (editor.findControlForTests ("wow")->getParentComponent()->getAlpha() < 1.0f);

    for (int i = 0; i < 5; ++i)
        phazite::undo (*song.song);

    ticker.tickNow();
    CHECK (song.valueOf ("wobble") == doctest::Approx (1.0f));
    CHECK (editor.findControlForTests ("lowCut")->getParentComponent()->getAlpha() == doctest::Approx (1.0f));

    // The Tape tab: the medium, as one undo step, and the tape's page: its reels in the record's place, its dropouts and
    // its head bump, no crackle; the editor as large.
    {
        auto& tab = tabs->getTab (1);
        phazite::test::Mouse click (tab);
        click.click (tab.getLocalBounds().getCentre());
    }

    CHECK (song.valueOf ("medium") == doctest::Approx (1.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Medium"));
    ticker.tickNow();
    CHECK (editor.getShownMode() == 1);
    CHECK (editor.showsTape());
    CHECK (editor.getBounds() == size);
    CHECK (record.isShowing());
    CHECK (record.getTitle() == juce::String ("Age"));

    for (const auto* id : { "dropouts", "headBump", "hiss", "wow", "noise", "drive" })
    {
        CAPTURE (id);
        CHECK (shows (id));
    }

    CHECK_FALSE (shows ("crackle"));
    CHECK_FALSE (shows ("density"));
    phazite::test::checkChildrenApart (editor);

    // On the reels, a drag down is less wow; the wheel slows the drift.
    mouse.pause();
    const auto reels = editor.getRecordCentre().roundToInt();
    CHECK (record.getLocalBounds().contains (reels));
    mouse.press (reels);
    mouse.dragTo (reels + juce::Point<int> (0, 10));
    mouse.dragTo (reels + juce::Point<int> (0, 20));
    mouse.release();
    CHECK (song.valueOf ("wow") < 4.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Wow"));
    const auto rateBefore = song.valueOf ("wowRate");
    mouse.pause();
    mouse.wheel (reels, -0.5f);
    CHECK (song.valueOf ("wowRate") < rateBefore);

    // As it plays, dropping out at its most: the reels turn, the pitch's history fills, and the tape's line breaks.
    ticker.tickNow(); // the editor listens
    auto* age = phazite::findProcessor<Age> (device);
    REQUIRE (age != nullptr);
    CHECK (age->getPitchTap().isListening());
    age->prepare (48000.0, 480);
    std::vector<float> values;

    for (const auto& parameter : Age::info.parameters)
        values.push_back (song.valueOf (parameter.id.data())); // the IDs are literals

    values[Age::wow] = 20.0f;
    values[Age::dropouts] = 1.0f;
    juce::AudioBuffer<float> buffer (2, 480);
    auto broke = false;

    for (int block = 0; block < 400 && ! broke; ++block)
    {
        for (int i = 0; i < 480; ++i)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, 0.25f * (float) std::sin ((block * 480 + i) * 0.05));

        phazite::devices::ProcessContext context;
        context.channels = buffer.getArrayOfWritePointers();
        context.numChannels = 2;
        context.numSamples = buffer.getNumSamples();
        context.parameters = values;
        context.isPlaying = true;
        context.beat = block * 480 * 2.0 / 48000.0;
        age->process (context);

        if (block % 3 == 2)
        {
            ticker.tickNow();
            broke = editor.isTapeBroken();
        }
    }

    CHECK (broke);
    CHECK (editor.getNumReadings() >= 40);
    phazite::undo (*song.song); // the wheel's
    phazite::undo (*song.song); // the drag's
    phazite::undo (*song.song); // the medium's
    ticker.tickNow();
    CHECK (editor.getShownMode() == 0);
    CHECK_FALSE (editor.showsTape());
}

TEST_CASE ("Age's editor turns its record as it plays and draws its pitch and its crackles")
{
    using phazite::devices::Age;
    Song song (Age::typeID);
    const auto device = song.getDevice();
    phazite::ui::AgeEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // As it plays, crackling densely: the record turns, its pitch's history fills, and a speck comes where it crackled.
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    ticker.tickNow(); // the editor listens
    auto* age = phazite::findProcessor<Age> (device);
    REQUIRE (age != nullptr);
    CHECK (age->getPitchTap().isListening());
    age->prepare (48000.0, 480);
    std::vector<float> values;

    for (const auto& parameter : Age::info.parameters)
        values.push_back (song.valueOf (parameter.id.data())); // the IDs are literals

    values[Age::wow] = 20.0f;
    values[Age::crackle] = -12.0f;
    values[Age::density] = 200.0f;
    juce::AudioBuffer<float> buffer (2, 480);

    for (int block = 0; block < 50; ++block)
    {
        buffer.clear();
        phazite::devices::ProcessContext context;
        context.channels = buffer.getArrayOfWritePointers();
        context.numChannels = 2;
        context.numSamples = buffer.getNumSamples();
        context.parameters = values;
        context.isPlaying = true;
        context.beat = block * 480 * 2.0 / 48000.0;
        age->process (context);
    }

    ticker.tickNow();
    CHECK (editor.getShownTurn() == doctest::Approx (0.5 * values[Age::wowRate]).epsilon (0.02)); // half a second's turn
    CHECK (std::abs (editor.getShownPitch()) <= 26.0f);
    CHECK (editor.getNumReadings() >= 40);
    CHECK (editor.getNumSpecks() > 0);
}

TEST_CASE ("Age's Main shows each medium whole at 552 by 260 and at 1192 by 398: its parts in the order the sound goes through "
           "them, the Tone last with its switch in its title and its knobs named Low Cut and High Cut, the pitch a strip under the "
           "record where the picture is narrow, the picture taking the width where it is wide")
{
    phazite::ui::LookAndFeel lookAndFeel; // whose fonts set the names' widths
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    Song song (phazite::devices::Age::typeID);
    phazite::ui::AgeEditor editor (song.getDevice());
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    phazite::test::TestWindow window (editor, 552, 260);
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };

    // A label showing in a component, by its words.
    const auto findLabel = [] (juce::Component& in, const juce::String& words)
    {
        std::function<juce::Label*(juce::Component&)> find = [&find, &words] (juce::Component& c) -> juce::Label*
        {
            if (auto* label = dynamic_cast<juce::Label*> (&c); label != nullptr && label->isShowing() && label->getText() == words)
                return label;

            for (auto* child : c.getChildren())
                if (auto* found = find (*child))
                    return found;

            return nullptr;
        };

        return find (in);
    };

    for (const auto medium : { 0, 1 })
    {
        CAPTURE (medium);
        auto pictureWidth = 0;

        for (const auto& [width, height] : { std::pair { 552, 260 }, std::pair { 1192, 398 } })
        {
            CAPTURE (width);
            editor.setSize (width, height);
            auto& tab = editor.getModeTabs()->getTab (medium);
            phazite::test::Mouse click (tab);
            click.click (tab.getLocalBounds().getCentre());
            REQUIRE (editor.getShownMode() == medium);
            auto& layout = editor.getLayout();
            CHECK_FALSE (layout.usesPages());
            CHECK (editor.getMoreButton() == nullptr);

            // The picture first, untitled, then the parts down the columns as the sound goes through them.
            juce::StringArray titles;

            for (int column = 0; column < layout.getNumColumns(); ++column)
            {
                CHECK_FALSE (layout.usesTabs (column));

                for (int part = 0; part < layout.getNumParts (column); ++part)
                    titles.add (layout.getTitle (column, part));
            }

            CHECK (titles.joinIntoString (", ") == juce::String (", Wobble, Drive, Noise, Stereo, Tone"));

            // The record or the reels, the pitch's strip under them as wide; at 1192, the picture taking the width, beside them.
            auto& record = editor.getRecord();
            CHECK (record.isShowing());
            CHECK (editor.getLocalBounds().contains (boundsOf (record)));
            const auto strip = editor.getPitchArea();

            if (width == 552)
            {
                CHECK (strip.getY() > editor.getRecordCentre().y);
                CHECK (strip.getWidth() == record.getWidth());
                CHECK (strip.getBottom() == record.getHeight());
                pictureWidth = record.getWidth();
            }
            else
            {
                CHECK (strip.getX() > editor.getRecordCentre().x);
                CHECK (strip.getRight() == record.getWidth());
                CHECK (record.getWidth() > pictureWidth + 300);
            }

            for (const auto* id : { "wow", "wowRate", "flutter", "hiss", "distortion", "width", "bassMono", "lowCut", "highCut", "wobble",
                                    "noise", "drive", "stereo", "band", medium == 0 ? "crackle" : "dropouts" })
            {
                CAPTURE (id);
                auto* control = editor.findControlForTests (id);
                REQUIRE (control != nullptr);
                CHECK (control->isShowing());
                CHECK (editor.getLocalBounds().contains (boundsOf (*control)));
            }

            // The Tone: its switch in its title's row, over its knobs, each named in its cell, the High Cut under the Low Cut.
            auto* lowCut = editor.findControlForTests ("lowCut");
            auto* highCut = editor.findControlForTests ("highCut");
            auto* toneSwitch = editor.findControlForTests ("band");
            CHECK (boundsOf (*toneSwitch).getBottom() <= boundsOf (*lowCut).getY());
            CHECK (boundsOf (*highCut).getY() >= boundsOf (*lowCut).getBottom());
            CHECK (lowCut->getTitle() == juce::String ("Low Cut"));
            CHECK (highCut->getTitle() == juce::String ("High Cut"));

            for (auto* knob : { lowCut, highCut })
            {
                auto* cell = knob->findParentComponentOfClass<phazite::ui::ParameterControls>();
                REQUIRE (cell != nullptr);
                CHECK (findLabel (*cell, knob->getTitle()) != nullptr);
            }

            CHECK (phazite::test::findCutControls (editor).isEmpty());
            phazite::test::checkChildrenApart (editor);
        }
    }

    // At a third of the dock, in pages: the picture's page named the same in both media, the Deck, from one tab to the other
    // and back (the tabs over it name the medium).
    editor.setSize (184, 272);

    for (const auto medium : { 0, 1, 0 })
    {
        CAPTURE (medium);
        auto& tab = editor.getModeTabs()->getTab (medium);
        phazite::test::Mouse click (tab);
        click.click (tab.getLocalBounds().getCentre());
        REQUIRE (editor.getShownMode() == medium);
        REQUIRE (editor.getLayout().usesPages());
        REQUIRE (editor.getLayout().getPageTab (0) != nullptr);
        CHECK (editor.getLayout().getPageTab (0)->getButtonText() == juce::String ("Deck"));
    }
}

TEST_CASE ("The delay's editor drags its first echo for the time and feedback, and its band's ends for the cuts")
{
    Song song (Delay::typeID);
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::DelayEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::DelayEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    checkEveryParameterButMixHasAControl (editor, Delay::info);
    phazite::test::checkChildrenApart (editor);
    phazite::test::checkChildrenApart (editor.getEchoes());

    // The first echo dragged to where the second was: a note value twice as long (1/4 from 1/8), and higher, more feedback.
    auto& echoes = editor.getEchoes();
    phazite::test::Mouse mouse (echoes);
    const auto first = editor.getEchoPosition (1).roundToInt(), second = editor.getEchoPosition (2).roundToInt();
    const auto timeBefore = song.valueOf ("note");
    mouse.press (first - juce::Point<int> (0, 10));
    mouse.dragTo (second - juce::Point<int> (0, 60));
    mouse.release();
    CHECK (song.valueOf ("note") > timeBefore);
    CHECK (song.valueOf ("feedback") > 0.35f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Note")); // the time as a note value, while synced
    phazite::undo (*song.song);
    CHECK (song.valueOf ("note") == doctest::Approx (timeBefore));
    CHECK (song.valueOf ("feedback") == doctest::Approx (0.35f));

    // The band's high end dragged left: a lower high cut.
    mouse.pause();
    const auto band = editor.getBandArea();
    const auto highEnd = juce::Point<int> (band.getX() + band.getWidth() * 3 / 4, band.getCentreY());
    mouse.press (highEnd);
    mouse.dragTo (highEnd - juce::Point<int> (20, 0));
    mouse.release();
    CHECK (song.valueOf ("highCut") < 8000.0f);
    CHECK (song.valueOf ("lowCut") == doctest::Approx (100.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change High Cut"));
}

TEST_CASE ("The delay's editor draws each side's echoes at its own time and drags the right's, and draws it frozen and ducked")
{
    Song song (Delay::typeID);
    const auto device = song.getDevice();
    phazite::ui::DelayEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto set = [&device] (const char* id, float value) { device.getParameter (id).setValue (value); };

    // Linked, the right's time is the left's, and faint. Synced, the readout says what no knob does: the time the note value
    // is, in milliseconds, and nothing the controls say (the note, the feedback).
    ticker.tickNow();
    REQUIRE (editor.findControlForTests ("timeRight") != nullptr);
    CHECK (editor.findControlForTests ("timeRight")->getAlpha() < 1.0f);
    CHECK (editor.getReadout().endsWith (" ms"));
    CHECK_FALSE (editor.getReadout().contains ("/"));
    CHECK_FALSE (editor.getReadout().contains ("%"));

    // Link off, 100 ms on the left and 200 on the right: the right's first echo twice as far along as the left's, below the
    // middle line where the left's stands on it; its time no longer faint.
    set ("sync", 0.0f);
    set ("time", 100.0f);
    set ("link", 0.0f);
    set ("timeRight", 200.0f);
    ticker.tickNow();
    CHECK (editor.findControlForTests ("timeRight")->getAlpha() == doctest::Approx (1.0f));
    const auto origin = editor.getEchoPosition (0);
    const auto leftFirst = editor.getEchoPosition (1, 0), rightFirst = editor.getEchoPosition (1, 1);
    CHECK (rightFirst.x - origin.x == doctest::Approx (2.0f * (leftFirst.x - origin.x)).epsilon (0.001));
    CHECK (editor.getReadout().isEmpty()); // unsynced, the Time knobs say the times

    // A drag under the middle line on the right's first echo moves its time, as one step named after it, and not the left's.
    auto& echoes = editor.getEchoes();
    phazite::test::Mouse mouse (echoes);
    const auto onRight = (rightFirst + juce::Point<float> (0.0f, 10.0f)).roundToInt();
    mouse.press (onRight);
    mouse.dragTo (onRight + juce::Point<int> (20, 0));
    mouse.release();
    CHECK (song.valueOf ("timeRight") > 200.0f);
    CHECK (song.valueOf ("time") == doctest::Approx (100.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Time Right"));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("timeRight") == doctest::Approx (200.0f));

    // A drag far up on the left's echoes stops the feedback at 100 %, where the echoes would start to swell: past it is the
    // knob's, or a value typed, not a drag's by accident.
    mouse.pause();
    const auto onLeft = (leftFirst - juce::Point<float> (0.0f, 10.0f)).roundToInt();
    mouse.press (onLeft);
    mouse.dragTo (onLeft - juce::Point<int> (0, 400));
    mouse.release();
    CHECK (song.valueOf ("feedback") == doctest::Approx (1.0f));
    phazite::undo (*song.song);
    CHECK (song.valueOf ("feedback") == doctest::Approx (0.35f));

    // The picture repaints for what it draws, and not for what it doesn't: the character, the modulation, the transition.
    const auto echoesArea = window.getLocalArea (&echoes, echoes.getLocalBounds());
    ticker.tickNow();
    window.takeRepaintedArea();

    for (const auto& [id, value] : { std::pair { "character", 1.0f }, { "modRate", 2.0f }, { "modDepth", 0.5f }, { "transition", 1.0f } })
        set (id, value);

    ticker.tickNow();
    CHECK_FALSE (window.takeRepaintedArea().intersectsRectangle (echoesArea));

    // Frozen: every echo as tall as the first, and the word Frozen.
    set ("freeze", 1.0f);
    ticker.tickNow();
    CHECK (window.takeRepaintedArea().intersectsRectangle (echoesArea));

    for (int n = 1; n <= 4; ++n)
        CHECK (editor.getEchoLevel (n) == doctest::Approx (1.0f));

    CHECK (editor.getReadout().isEmpty()); // the lit Freeze switch says it
    set ("freeze", 0.0f);
    CHECK (editor.getEchoLevel (2) == doctest::Approx (0.35f));

    // Ducked while a loud sound plays through it: its echoes drawn as much lower as the duck takes them down, 24 dB.
    set ("duck", 1.0f);
    auto* delay = phazite::findProcessor<Delay> (device);
    REQUIRE (delay != nullptr);
    delay->prepare (48000.0, 480);
    std::vector<float> values;

    for (const auto& parameter : Delay::info.parameters)
        values.push_back (song.valueOf (parameter.id.data())); // the IDs are literals

    juce::AudioBuffer<float> buffer (2, 480);

    for (int block = 0; block < 20; ++block)
    {
        for (int i = 0; i < 480; ++i)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, 0.5f * (float) std::sin ((block * 480 + i) * 0.1));

        phazite::devices::ProcessContext context;
        context.channels = buffer.getArrayOfWritePointers();
        context.numChannels = 2;
        context.numSamples = buffer.getNumSamples();
        context.parameters = values;
        delay->process (context);
    }

    ticker.tickNow();
    CHECK (editor.getEchoLevel (2) == doctest::Approx (0.35f * juce::Decibels::decibelsToGain (-24.0f)).epsilon (0.05));
}

TEST_CASE ("The delay's editor shows its Main whole in the default dock, Character, Ping-Pong and Freeze in its header, and its "
           "Transition under More, beside the Main where the dock is wide")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    Song song (Delay::typeID);
    phazite::ui::DelayEditor editor (song.getDevice());
    constexpr int dockWidth = 552, dockHeight = 260; // the default dock's, as the frame's tests give it
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    const auto areaOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    const auto shows = [&editor] (const char* id)
    {
        const auto* control = editor.findControlForTests (id);
        return control != nullptr && control->isShowing();
    };

    // Its Main whole: no pages, no part under tabs; the echoes and every control of it in the dock.
    REQUIRE (editor.getNumViews() == 2);
    CHECK_FALSE (editor.isMoreView (0));
    CHECK (editor.isMoreView (1));
    CHECK (editor.isViewShown (0));
    CHECK_FALSE (editor.areViewsSideBySide());
    CHECK_FALSE (editor.getLayout().usesPages());

    for (int column = 0; column < editor.getLayout().getNumColumns(); ++column)
        CHECK_FALSE (editor.getLayout().usesTabs (column));

    CHECK (editor.getEchoes().isShowing());
    CHECK (editor.getLocalBounds().contains (areaOf (editor.getEchoes())));

    for (const auto* id : { "note", "feedback", "sync", "link", "noteRight", "modRate", "modDepth", "duck", "lowCut", "highCut" })
    {
        CAPTURE (id);
        CHECK (shows (id));

        if (const auto* control = editor.findControlForTests (id))
            CHECK (editor.getLocalBounds().contains (areaOf (*control)));
    }

    CHECK_FALSE (shows ("transition"));
    phazite::test::checkChildrenApart (editor);

    // The band's knobs under the echoes, named, the Low Cut at the band's left end and the High Cut at its right.
    const auto echoes = areaOf (editor.getEchoes());
    const auto band = editor.getLocalArea (&editor.getEchoes(), editor.getBandArea());
    const auto* lowCutKnob = editor.findControlForTests ("lowCut");
    const auto* highCutKnob = editor.findControlForTests ("highCut");
    REQUIRE (lowCutKnob != nullptr);
    REQUIRE (highCutKnob != nullptr);
    CHECK (lowCutKnob->getTitle() == juce::String ("Low Cut"));
    CHECK (highCutKnob->getTitle() == juce::String ("High Cut"));
    const auto lowCut = areaOf (*lowCutKnob);
    const auto highCut = areaOf (*highCutKnob);
    const auto* lowCutCell = lowCutKnob->findParentComponentOfClass<phazite::ui::ParameterControls>();
    const auto* highCutCell = highCutKnob->findParentComponentOfClass<phazite::ui::ParameterControls>();
    REQUIRE (lowCutCell != nullptr);
    REQUIRE (highCutCell != nullptr);
    CHECK (lowCut.getX() >= echoes.getX());
    CHECK (lowCut.getRight() <= band.getX());
    CHECK (areaOf (*lowCutCell).getRight() + phazite::ui::Space::xs == band.getX()); // its cell beside the band's left end
    CHECK (highCut.getX() >= band.getRight());
    CHECK (areaOf (*highCutCell).getX() - phazite::ui::Space::xs == band.getRight()); // and its right end
    CHECK (highCut.getRight() <= echoes.getRight());
    CHECK (lowCut.getY() < band.getBottom());
    CHECK (highCut.getY() < band.getBottom());

    // The header: the Character as its two buttons, then Ping-Pong and Freeze as switches that say their names, Freeze as
    // wide as a large knob at least, to be hit while the song plays.
    auto* header = editor.getHeader();
    REQUIRE (header != nullptr);
    auto* character = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("character"));
    auto* pingPong = dynamic_cast<phazite::ui::ParameterSwitch*> (editor.findControlForTests ("pingPong"));
    auto* freeze = dynamic_cast<phazite::ui::ParameterSwitch*> (editor.findControlForTests ("freeze"));
    REQUIRE (character != nullptr);
    REQUIRE (pingPong != nullptr);
    REQUIRE (freeze != nullptr);

    for (const auto* control :
         { static_cast<juce::Component*> (character), static_cast<juce::Component*> (pingPong), static_cast<juce::Component*> (freeze) })
    {
        CHECK (header->isParentOf (control));
        CHECK (control->isShowing());
    }

    REQUIRE (character->getNumButtons() == 2);
    CHECK (character->getButton (0).getButtonText() == juce::String ("Tape"));
    CHECK (character->getButton (1).getButtonText() == juce::String ("Clean"));
    CHECK (character->getButton (0).getTooltip().startsWith ("Tape: "));
    CHECK (character->getButton (1).getTooltip().startsWith ("Clean: "));
    CHECK (pingPong->getButtonText() == juce::String ("Ping-Pong"));
    CHECK (freeze->getButtonText() == juce::String ("Freeze"));
    CHECK (freeze->getWidth() >= phazite::ui::ParameterControls::getCellWidth (phazite::ui::ParameterControls::Size::large));
    CHECK (areaOf (*character).getRight() <= areaOf (*pingPong).getX());
    CHECK (areaOf (*pingPong).getRight() <= areaOf (*freeze).getX());

    // Freeze clicked: one undo step.
    freeze->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (song.valueOf ("freeze") == 1.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Freeze"));

    // More shows the Transition in its place.
    auto* more = editor.getMoreButton();
    REQUIRE (more != nullptr);
    CHECK (more->isShowing());
    phazite::test::Mouse mouse (*more);
    mouse.click (more->getLocalBounds().getCentre());
    CHECK (editor.isViewShown (1));
    CHECK (shows ("transition"));
    CHECK_FALSE (shows ("feedback"));
    mouse.pause();
    mouse.click (more->getLocalBounds().getCentre());
    CHECK (editor.isViewShown (0));

    // In a 1920 by 1080 window's dock, Main and More side by side, with no More button.
    editor.setSize (1192, 398);
    CHECK (editor.areViewsSideBySide());
    CHECK (shows ("transition"));
    CHECK (shows ("feedback"));
    CHECK (editor.getEchoes().isShowing());
    CHECK_FALSE (more->isShowing());
    phazite::test::checkChildrenApart (editor);
}

TEST_CASE ("The delay's right time is faint and still while Link is on, and not once it is off, in the same place, and after an "
           "Undo faint again")
{
    Song song (Delay::typeID);
    phazite::ui::DelayEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto areaOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };

    // Synced, as it starts: the right's note value shows in its cell, faint and still while linked; the right's time in its
    // place, faint too.
    ticker.tickNow();
    auto* noteRight = editor.findControlForTests ("noteRight");
    auto* timeRight = editor.findControlForTests ("timeRight");
    REQUIRE (noteRight != nullptr);
    REQUIRE (timeRight != nullptr);
    auto* grid = noteRight->findParentComponentOfClass<phazite::ui::ParameterControls>();
    REQUIRE (grid != nullptr);
    CHECK (song.valueOf ("link") == 1.0f);
    CHECK (noteRight->isShowing());
    CHECK_FALSE (timeRight->isShowing());
    CHECK (grid->isStill (Delay::noteRight));
    CHECK (grid->isStill (Delay::timeRight));
    CHECK (noteRight->getAlpha() < 1.0f);
    const auto place = areaOf (*noteRight);

    // Link clicked off: one undo step, and the right's note value no longer faint or still, where it was.
    auto* link = dynamic_cast<juce::Button*> (editor.findControlForTests ("link"));
    REQUIRE (link != nullptr);
    const auto linkPlace = areaOf (*link);
    link->triggerClick();
    phazite::test::dispatchPendingMessages();
    ticker.tickNow();
    CHECK (song.valueOf ("link") == 0.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Link"));
    CHECK_FALSE (grid->isStill (Delay::noteRight));
    CHECK (noteRight->getAlpha() == doctest::Approx (1.0f));
    CHECK (areaOf (*noteRight) == place);
    CHECK (areaOf (*link) == linkPlace);

    // Undone: linked, faint and still again, in the same place.
    phazite::undo (*song.song);
    ticker.tickNow();
    CHECK (song.valueOf ("link") == 1.0f);
    CHECK (grid->isStill (Delay::noteRight));
    CHECK (noteRight->getAlpha() < 1.0f);
    CHECK (areaOf (*noteRight) == place);
}

TEST_CASE ("Stereo's editor shows its image and how alike its sides are as it plays")
{
    Song song (phazite::devices::Stereo::typeID);
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::StereoEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::StereoEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    checkEveryParameterButMixHasAControl (editor, phazite::devices::Stereo::info);
    phazite::test::checkChildrenApart (editor);

    // Mono noise through its scope, as the audio thread hands it over: the image fills with dots, and the sides are alike.
    auto* scope = phazite::findScope (device);
    REQUIRE (scope != nullptr);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); // the editor listens
    REQUIRE (scope->isListening());

    std::vector<float> noise (512);
    juce::Random random (3);

    for (auto& sample : noise)
        sample = random.nextFloat() - 0.5f;

    scope->pushInput (noise.data(), noise.data(), (int) noise.size());
    scope->pushOutput (noise.data(), noise.data(), (int) noise.size());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getNumDots() == 512);
    CHECK (std::abs (editor.getDotsAcross()) < 0.01f); // mono stands straight up

    // Known bug 115: a sound on the left alone lies along the L line, left of the centre; on the right alone, right of it.
    const std::vector<float> silence (noise.size(), 0.0f);
    scope->pushOutput (noise.data(), silence.data(), (int) noise.size());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getDotsAcross() < -0.05f);

    scope->pushOutput (silence.data(), noise.data(), (int) noise.size());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getDotsAcross() > 0.05f);
}

TEST_CASE ("The Filter's spectrum and the delay's echoes, hidden while a loud sound plays and shown again in silence, show silence")
{
    const juce::SharedResourcePointer<phazite::ui::DisplayTicker> sharedTicker; // kept, as no editor holds it yet
    auto& ticker = *sharedTicker;

    // A loud sine, as the audio thread hands what a device plays to its scope, in and out, at the rate it plays at.
    const auto playLoud = [] (phazite::devices::DeviceScope& scope)
    {
        std::vector<float> sine (4096);

        for (size_t i = 0; i < sine.size(); ++i)
            sine[i] = 0.7f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * (double) i / scope.getSampleRate());

        scope.pushInput (sine.data(), sine.data(), (int) sine.size());
        scope.pushOutput (sine.data(), sine.data(), (int) sine.size());
    };

    {
        Song song (FilterEffect::typeID);
        phazite::ui::FilterEditor editor (song.getDevice());
        phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
        auto* scope = phazite::findScope (song.getDevice());
        REQUIRE (scope != nullptr);
        ticker.tickNow(); // it listens

        // Showing, the sine shows at its level.
        playLoud (*scope);
        ticker.tickNow();
        CHECK (editor.getSpectrumLevel (1000.0) > -10.0f);

        // Hidden, played to, shown again with nothing more: the spectrum of the silence now.
        editor.setVisible (false);
        ticker.tickNow();
        playLoud (*scope);
        editor.setVisible (true);
        ticker.tickNow();
        CHECK (editor.getSpectrumLevel (1000.0) < -100.0f);
    }

    {
        Song song (Delay::typeID);
        phazite::ui::DelayEditor editor (song.getDevice());
        phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
        auto* scope = phazite::findScope (song.getDevice());
        REQUIRE (scope != nullptr);
        ticker.tickNow();

        playLoud (*scope);
        ticker.tickNow();
        CHECK (editor.getInputLight() > 0.5f);
        CHECK (editor.getLightAgo (0.0) > 0.5f);

        editor.setVisible (false);
        ticker.tickNow();
        playLoud (*scope);
        editor.setVisible (true);
        ticker.tickNow();
        CHECK (editor.getInputLight() == doctest::Approx (0.0f));
        CHECK (editor.getLightAgo (0.0) == doctest::Approx (0.0f));
        CHECK (editor.getLightAgo (0.1) == doctest::Approx (0.0f));
    }
}

TEST_CASE ("Stereo's fan opens by its Width, closes to a line with Mono, leans with the Balance, and swaps its L and R with Swap Sides")
{
    using phazite::devices::Stereo;
    Song song (Stereo::typeID);
    phazite::ui::StereoEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto set = [&song] (const char* id, float value)
    {
        auto parameter = song.getDevice().getParameter (id);
        parameter.setValue (value);
    };
    const auto quarter = juce::MathConstants<float>::halfPi * 0.5f;

    // At its defaults: open to the L and R lines, both halves whole.
    auto fan = editor.getShownFan();
    CHECK (fan.opening == doctest::Approx (quarter));
    CHECK (fan.leftLength == doctest::Approx (1.0f));
    CHECK (fan.rightLength == doctest::Approx (1.0f));
    CHECK_FALSE (fan.swapped);

    // Mono on: a line, whatever the Width.
    set ("width", 1.6f);
    CHECK (editor.getShownFan().opening == doctest::Approx (0.8f * juce::MathConstants<float>::halfPi));
    set ("mono", 1.0f);
    ticker.tickNow();
    CHECK (editor.getShownFan().opening == doctest::Approx (0.0f));
    set ("mono", 0.0f);

    // The Balance half right: the left half as long as what the device leaves of the left, cos (pi / 4); the right whole.
    set ("balance", 0.5f);
    fan = editor.getShownFan();
    CHECK (fan.leftLength == doctest::Approx (Stereo::getBalanceGain (0.5f, 0)));
    CHECK (fan.leftLength == doctest::Approx (std::cos (0.25 * juce::MathConstants<double>::pi)));
    CHECK (fan.rightLength == doctest::Approx (1.0f));
    set ("balance", -1.0f);
    CHECK (editor.getShownFan().rightLength == doctest::Approx (0.0f).scale (1.0f));
    CHECK (editor.getShownFan().leftLength == doctest::Approx (1.0f));

    // Swap Sides: the L and R change places.
    set ("swap", 1.0f);
    CHECK (editor.getShownFan().swapped);

    // Each change repaints the image, nothing else turned.
    ticker.tickNow();
    phazite::test::dispatchPendingMessages();
    window.takeRepaintedArea();
    set ("balance", 0.25f);
    ticker.tickNow();
    CHECK_FALSE (window.takeRepaintedArea().isEmpty());
}

TEST_CASE ("The Saturator's Main shows whole at 552 by 260, its curve over its wave first, then Drive over Colour and Tone, then the "
           "Band, taking the width, with Output and Auto Gain under it; Main and More side by side at 1192 by 398 and 1832 by 560")
{
    Song song (Saturator::typeID);
    phazite::ui::SaturatorEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    auto& curve = editor.getCurve();
    const auto shows = [&editor] (const char* id)
    {
        const auto* control = editor.findControlForTests (id);
        return control != nullptr && control->isShowing();
    };
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    const auto check = [&]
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
        CHECK (curve.isShowing());
        CHECK (curve.getWidth() >= phazite::ui::GraphTint::minimumWidth);

        // The curve over the wave, as wide, each half the picture's height.
        const auto curveFrame = editor.getCurveFrame(), waveFrame = editor.getWaveFrame();
        CHECK (waveFrame.getY() > curveFrame.getBottom());
        CHECK (waveFrame.getX() == doctest::Approx (curveFrame.getX()));
        CHECK (waveFrame.getWidth() == doctest::Approx (curveFrame.getWidth()));
        CHECK (waveFrame.getHeight() == doctest::Approx (curveFrame.getHeight()));
        CHECK (waveFrame.getBottom() == doctest::Approx ((float) curve.getHeight()));

        // The shapes on the curve; the rest of Main to the right of the curve, the Band on this first screen with its
        // picture, its edges and Listen.
        CHECK (editor.getShapeButton (0).isShowing());
        CHECK (editor.getBandView().isShowing());
        CHECK (editor.getListenButton().isShowing());

        for (const auto* id : { "drive", "colour", "tone", "band", "bandLow", "bandHigh", "output", "autoGain" })
        {
            CAPTURE (id);
            REQUIRE (shows (id));
            CHECK (boundsOf (curve).getRight() < boundsOf (*editor.findControlForTests (id)).getX());
        }

        // Drive the large knob, Colour and Tone side by side under it; Output and Auto Gain under the Band, at the right edge.
        auto* drive = editor.findControlForTests ("drive");
        auto* colour = editor.findControlForTests ("colour");
        auto* tone = editor.findControlForTests ("tone");
        auto* output = editor.findControlForTests ("output");
        CHECK (drive->getWidth() >= phazite::ui::knobSize);
        CHECK (boundsOf (*colour).getY() > boundsOf (*drive).getBottom());
        CHECK (boundsOf (*tone).getY() == boundsOf (*colour).getY());
        CHECK (boundsOf (*output).getY() > boundsOf (editor.getBandView()).getBottom());
        CHECK (boundsOf (*output).getX() > boundsOf (*tone).getRight());
    };

    // At the dock's size, the Quality is More's, its three buttons.
    check();
    CHECK_FALSE (shows ("quality"));
    REQUIRE (editor.getMoreButton() != nullptr);
    CHECK (editor.getMoreButton()->isShowing());
    const auto narrowBand = editor.getBandView().getWidth();
    std::optional<int> wideCurve;

    // Band over Listen at the cuts' right, as far from the High Cut wherever the Band is wider.
    const auto listenPlace = [&]
    {
        const auto highCut = boundsOf (*editor.findControlForTests ("bandHigh"));
        return boundsOf (editor.getListenButton()).getX() - highCut.getRight();
    };
    const auto narrowListen = listenPlace();

    // Wider, the Band takes the width; the curve and the wave keep one width, whatever the size.
    for (const auto size : { juce::Point<int> { 1192, 398 }, juce::Point<int> { 1832, 560 } })
    {
        CAPTURE (size.toString());
        editor.setSize (size.x, size.y);
        check();
        CHECK (editor.areViewsSideBySide());
        CHECK_FALSE (editor.getMoreButton()->isShowing());
        REQUIRE (shows ("quality"));
        auto* quality = dynamic_cast<const phazite::ui::ChoiceButtons*> (editor.findControlForTests ("quality"));
        REQUIRE (quality != nullptr);
        CHECK (quality->getNumButtons() == 3);
        CHECK (editor.getBandView().getWidth() > narrowBand + 100);
        CHECK (listenPlace() == narrowListen);
        CHECK (std::abs (boundsOf (*editor.findControlForTests ("band")).getCentreX() - boundsOf (editor.getListenButton()).getCentreX())
               <= 1);
        CHECK (curve.getWidth() < editor.getBandView().getWidth());
        CHECK (curve.getWidth() == wideCurve.value_or (curve.getWidth()));
        wideCurve = curve.getWidth();
    }
}

TEST_CASE ("The Delay's Character shows as its two buttons beside More at a third of the dock")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    Song song (Delay::typeID);
    phazite::ui::DelayEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 184, 272);
    auto* header = editor.getHeader();
    REQUIRE (header != nullptr);
    REQUIRE (editor.getMoreButton() != nullptr);
    CHECK (editor.getMoreButton()->isShowing());

    // Its buttons, whole, in the first row before More, as the room beside More holds them (no list in their place).
    auto* character = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("character"));
    REQUIRE (character != nullptr);
    CHECK (character->isShowing());
    REQUIRE (header->isParentOf (character));
    const auto bounds = header->getLocalArea (character, character->getLocalBounds());
    CHECK (bounds.getY() == 0);
    CHECK (bounds.getRight() < editor.getMoreButton()->getX());
    CHECK (character->getWidth() >= character->getCompactWidth());
    CHECK (phazite::test::findCutControls (*header).isEmpty());

    for (auto* list : phazite::test::findAll<juce::ComboBox> (*header))
        CHECK_FALSE (list->isShowing());
}

TEST_CASE ("The Saturator's shapes sit on its curve at every size, as pictures where they fit across it, else as a list, and none in "
           "the header")
{
    Song song (Saturator::typeID);
    phazite::ui::SaturatorEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 1832, 560);
    auto& shapes = editor.getShapes();
    auto& list = shapes.getList();
    auto value = 0.0f;

    // A third of the dock, narrower, the dock, a maximized window's dock at 1920 and at 2560 wide, and its own window.
    for (const auto size : { juce::Point<int> { 184, 272 }, juce::Point<int> { 264, 260 }, juce::Point<int> { 552, 260 },
                             juce::Point<int> { 1192, 398 }, juce::Point<int> { 1832, 560 }, juce::Point<int> { 702, 276 } })
    {
        CAPTURE (size.toString());
        editor.setSize (size.x, size.y);
        auto* header = editor.getHeader();
        REQUIRE (header != nullptr);
        CHECK (header->getHeight() < 2 * phazite::ui::ChoiceTabs::height);
        CHECK_FALSE (header->isParentOf (&shapes));

        for (auto* headerList : phazite::test::findAll<juce::ComboBox> (*header))
            CHECK_FALSE (headerList->isShowing());

        // On the curve's page, inside its frame at its top left, the curve plotted under them.
        CHECK (editor.getCurve().isShowing());
        REQUIRE (shapes.isShowing());
        const auto frame = editor.getCurveFrame();
        CHECK (frame.reduced ((float) phazite::ui::Space::xs).contains (shapes.getBounds().toFloat()));
        CHECK (shapes.getX() == juce::roundToInt (frame.getX()) + phazite::ui::Space::xs);
        CHECK (shapes.getY() == juce::roundToInt (frame.getY()) + phazite::ui::Space::xs);
        CHECK (shapes.getHeight() == phazite::ui::GraphChoice::rowHeight);
        CHECK (phazite::test::findCutControls (editor).isEmpty());

        // Its pictures where the curve holds them whole, else its list.
        const auto room = juce::roundToInt (frame.getWidth()) - 2 * phazite::ui::Space::xs;
        CHECK (shapes.showsButtons() == (room >= shapes.getLeastButtonsWidth()));
        CHECK (list.isShowing() == ! shapes.showsButtons());

        // Either picks, as one undo step.
        value = value < 1.0f ? 3.0f : 0.0f;

        if (shapes.showsButtons())
        {
            auto& button = editor.getShapeButton ((int) value);
            phazite::test::Mouse mouse (button);
            mouse.click (button.getLocalBounds().getCentre());
        }
        else
        {
            CHECK (list.getTitle() == "Shape");
            list.setSelectedItemIndex ((int) value, juce::sendNotificationSync);
        }

        CHECK (song.valueOf ("shape") == doctest::Approx (value));
        CHECK (song.describeUndo() == juce::String ("Undo Change Shape"));
    }

    // At a third of the dock, the list; at the dock's size and wider, the pictures.
    editor.setSize (184, 272);
    CHECK_FALSE (shapes.showsButtons());

    for (const auto size : { juce::Point<int> { 552, 260 }, juce::Point<int> { 1192, 398 }, juce::Point<int> { 1832, 560 } })
    {
        editor.setSize (size.x, size.y);
        CHECK (shapes.showsButtons());
    }
}
TEST_CASE ("The Saturator's curve and band name what they drag only while the pointer is over them, as their knobs say it otherwise")
{
    Song song (Saturator::typeID);
    phazite::ui::SaturatorEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);

    for (auto* picture : { &editor.getCurve(), &editor.getBandView() })
    {
        auto* drag = phazite::ui::graph::HandleDrag::findOf (*picture);
        REQUIRE (drag != nullptr);
        CHECK (drag->getReadout().isEmpty());
    }

    phazite::test::Mouse mouse (editor.getCurve());
    mouse.moveTo (editor.getCurve().getLocalBounds().getCentre());
    CHECK (phazite::ui::graph::HandleDrag::findOf (editor.getCurve())->getReadout().startsWith ("Drive "));
}

TEST_CASE ("Stereo's editor shows its picture and its four parts in the default dock, no part under tabs, each control titled")
{
    Song song (phazite::devices::Stereo::typeID);
    phazite::ui::StereoEditor editor (song.getDevice());
    constexpr int dockWidth = 552, dockHeight = 268; // beside the Devices view's column
    REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    auto& layout = editor.getLayout();

    for (int column = 0; column < layout.getNumColumns(); ++column)
        CHECK_FALSE (layout.usesTabs (column));

    CHECK (editor.getImage().isShowing());

    // Each control on a page of its own, whole in the editor there.
    for (const auto& parameter : phazite::devices::Stereo::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        auto* control = editor.findControlForTests (parameter.id);
        REQUIRE (control != nullptr);
        CHECK (control->getTitle().isNotEmpty());
        auto shown = false;

        phazite::test::forEveryPage (layout,
                                     [&]
                                     {
                                         if (! control->isShowing())
                                             return;

                                         shown = true;
                                         CHECK (
                                             editor.getLocalBounds().contains (editor.getLocalArea (control, control->getLocalBounds())));
                                     });
        CHECK (shown);
    }

    // The new switches by the names the parts give them.
    CHECK (editor.findControlForTests ("swap")->getTitle() == "Swap Sides");
    CHECK (editor.findControlForTests ("dcFilter")->getTitle() == "DC Filter");
}

TEST_CASE ("The vocoder's editor says what its carrier is, and a drag across its bands moves the formant as one undo step")
{
    Song song (phazite::devices::Vocoder::typeID);
    const auto device = song.getDevice();
    CHECK (dynamic_cast<phazite::ui::VocoderEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::VocoderEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    checkEveryParameterButMixHasAControl (editor, phazite::devices::Vocoder::info);
    phazite::test::checkChildrenApart (editor);

    // The buzz at first, at C3; a track as the carrier, while none feeds its sidechain, says so.
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getCornerText() == juce::String ("Buzz C3"));
    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.device, "carrier" }, 3.0f);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getCornerText() == juce::String ("Track: pick one in the header"));

    // Over the bands, a drag shows itself (the owner, 2026-11-10: "it should be obvious that you are able to do this
    // gesture"): a left-and-right arrow, the lines from the marks to the columns lit, and the hint bar saying what it does.
    auto& bands = editor.getBands();
    phazite::test::Mouse mouse (bands);
    const auto from = editor.getColumnPosition (4).roundToInt() - juce::Point<int> (0, 20);
    const auto to = editor.getColumnPosition (6).roundToInt() - juce::Point<int> (0, 20);
    CHECK_FALSE (editor.isBandsLit());
    mouse.moveTo (from);
    CHECK (editor.isBandsLit());
    CHECK (bands.getMouseCursor() == juce::MouseCursor::LeftRightResizeCursor);
    auto* tip = dynamic_cast<juce::TooltipClient*> (&bands);
    REQUIRE (tip != nullptr);
    CHECK (tip->getTooltip().contains ("Drag sideways"));

    // From the fifth band's column to the seventh's: the carrier's bands up by as far (10.6 semitones), one step.
    mouse.press (from);
    mouse.dragTo (from + juce::Point<int> (10, 0));
    mouse.dragTo (to);
    mouse.release();
    CHECK (std::abs (song.valueOf ("formant") - 12.0f * std::log2 (std::pow (100.0f, 2.0f / 15.0f))) < 0.8f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Formant"));
}

TEST_CASE ("The vocoder's bands show at rest where Bands, Low, High and Band Width put them, and light up only while a voice sounds")
{
    using phazite::devices::Vocoder;
    Song song (Vocoder::typeID);
    const auto device = song.getDevice();
    auto* vocoder = phazite::findProcessor<Vocoder> (device);
    REQUIRE (vocoder != nullptr);
    vocoder->prepare (48000.0, 4800);
    phazite::ui::VocoderEditor editor (device);
    phazite::test::TestWindow window (editor, 552, 260);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    ticker.tickNow();

    std::vector<float> values;

    for (const auto& parameter : Vocoder::info.parameters)
        values.push_back (parameter.defaultValue);

    // Each band drawn, under where its column stands, its peak at the band's centre, its foot at -30 dB on the lights' scale;
    // none lit, in silence.
    const auto checkBands = [&]
    {
        ticker.tickNow();
        const auto count = Vocoder::getNumBands (values);
        REQUIRE ((int) editor.getBandShapes().size() == count);
        auto pixels = 0;

        for (int band = 0; band < count; ++band)
        {
            CAPTURE (band);
            const auto shape = editor.getBandShapes()[(size_t) band].getBounds();
            const auto column = editor.getColumnPosition (band);
            CHECK (shape.getX() < column.x);
            CHECK (shape.getRight() > column.x);
            CHECK (std::abs (shape.getBottom() - editor.getLevels().yFor (-30.0f)) < 1.0f);
            CHECK (shape.getBottom() < column.y);
            CHECK (std::abs (Vocoder::getBandShape (values, band, 48000.0)
                                 .getMagnitude (Vocoder::getCarrierBandFrequency (values, band, 48000.0), 48000.0)
                             - 1.0)
                   < 0.01);
            pixels += juce::roundToInt (shape.getWidth()) + 1;
        }

        // Each band's sections designed once, and its level worked out once a pixel it covers, foot to foot.
        CHECK (editor.getBandWork().sections == count);
        CHECK (editor.getBandWork().levels == pixels);
    };

    const auto set = [&] (int parameter, float value)
    {
        values[(size_t) parameter] = value;
        auto handle = device.getParameter (Vocoder::info.parameters[(size_t) parameter].id);
        handle.setValue (value);
    };

    checkBands();
    CHECK (editor.getShownLevel (0) == 0.0f);
    const auto wide = editor.getBandShapes()[4].getBounds().getWidth();

    // Narrower bands draw narrower; 24 from 200 Hz to 5 kHz, 24 where those put them.
    set (Vocoder::bandWidth, 0.3f);
    checkBands();
    CHECK (editor.getBandShapes()[4].getBounds().getWidth() < 0.7f * wide);
    set (Vocoder::bands, 3.0f); // 24
    set (Vocoder::lowFrequency, 200.0f);
    set (Vocoder::highFrequency, 5000.0f);
    checkBands();
    CHECK (Vocoder::getNumBands (values) == 24);
    CHECK (editor.getBandShapes().front().getBounds().getCentreX() == doctest::Approx (editor.getColumnPosition (0).x).epsilon (0.05));

    // A voice at 1 kHz: the bands near it light up, those far from it don't.
    juce::AudioBuffer<float> buffer (2, 4800);

    for (int i = 0; i < 4800; ++i)
        for (int channel = 0; channel < 2; ++channel)
            buffer.setSample (channel, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / 48000.0));

    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = 4800;
    block.parameters = values;
    vocoder->process (block);
    ticker.tickNow();
    auto nearest = 0;

    for (int band = 1; band < 24; ++band)
        if (std::abs (std::log (Vocoder::getBandFrequency (values, band) / 1000.0))
            < std::abs (std::log (Vocoder::getBandFrequency (values, nearest) / 1000.0)))
            nearest = band;

    CHECK (editor.getShownLevel (nearest) > 0.05f);
    CHECK (editor.getShownLevel (0) < 0.1f * editor.getShownLevel (nearest));
    CHECK (editor.getBandShapes().size() == 24); // drawn under the lights still
}

TEST_CASE ("The vocoder's columns and bands stand over the frequencies' numbers, clear of them, lit or at rest")
{
    using phazite::devices::Vocoder;
    Song song (Vocoder::typeID);
    const auto device = song.getDevice();
    auto* vocoder = phazite::findProcessor<Vocoder> (device);
    REQUIRE (vocoder != nullptr);
    vocoder->prepare (48000.0, 4800);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker; // held while the editors live, which share it

    // A voice at 1 kHz, which lights the bands near it.
    std::vector<float> values;

    for (const auto& parameter : Vocoder::info.parameters)
        values.push_back (parameter.defaultValue);

    juce::AudioBuffer<float> buffer (2, 4800);
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = 4800;
    block.parameters = values;

    for (const auto& [width, height] : { std::pair { 552, 260 }, std::pair { 1192, 398 }, std::pair { 184, 272 } })
    {
        CAPTURE (width);
        phazite::ui::VocoderEditor editor (device);
        phazite::test::TestWindow window (editor, width, height);
        auto* bands = phazite::test::findAll<phazite::ui::graph::AxisLabels> (editor).getFirst();
        REQUIRE (bands != nullptr);
        auto* bandsComponent = dynamic_cast<juce::Component*> (bands);
        REQUIRE (bandsComponent != nullptr);

        if (! bandsComponent->isShowing())
            continue; // on a page of their own, at a third of the dock, which the frame shows first

        ticker->tickNow(); // its meters drained, as an editor shown starts afresh

        for (int i = 0; i < 4800; ++i)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / 48000.0));

        vocoder->process (block);
        ticker->tickNow();

        // The numbers along the bottom: its labels in the frequencies' row ("Hz" too).
        const auto row = phazite::ui::graph::getFrequencyNumbersRow (editor.getFrequencies());
        std::vector<phazite::ui::graph::PlacedText> numbers;

        for (const auto& label : bands->getAxisLabels())
            if (label.box.intersects (row))
                numbers.push_back (label);

        REQUIRE (numbers.size() >= 2);

        // Each band's column, every light it can light, and its outline at rest, over the row; the lights' scale running from
        // their foot, over the row, to their top light.
        const auto count = Vocoder::getNumBands (values);
        REQUIRE ((int) editor.getBandShapes().size() == count);
        CHECK (editor.getLevels().area.getBottom() <= row.getY());
        auto lit = 0.0f;

        for (int band = 0; band < count; ++band)
        {
            CAPTURE (band);
            lit = std::max (lit, editor.getShownLevel (band));
            CHECK (editor.getBandShapes()[(size_t) band].getBounds().getBottom() <= row.getY());
            CHECK (editor.getColumnPosition (band).y <= row.getY());

            for (int light = 0; light < editor.getNumLights(); ++light)
            {
                const auto box = editor.getLight (band, light);
                CAPTURE (light);
                CHECK_FALSE (box.intersects (row));
                CHECK (box.getY() >= editor.getLevels().area.getY() - 1.0f);
            }
        }

        CHECK (lit > 0.05f); // lit, over the numbers still
    }
}

TEST_CASE ("The vocoder's carrier track is picked beside its carrier: the track chosen plays as its carrier, as one undo step")
{
    // Given the project, as the Devices view and its window show it, the vocoder picks the track that carries beside the
    // carrier's controls, the one place to choose what its sidechain listens to.
    Song song (phazite::devices::Vocoder::typeID);
    const auto tracks = phazite::ensureTracks (*song.song, 2);
    phazite::setTrackName (*song.song, tracks[1], "Synth");
    song.song->getHistory().clear();
    auto shown = phazite::ui::createDeviceEditor (song.context, song.device);
    auto* editor = dynamic_cast<phazite::ui::VocoderEditor*> (shown.get());
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());
    phazite::test::checkChildrenApart (*editor);

    // Level with the carrier's list, None at first.
    auto* picker = editor->getTrackPicker();
    REQUIRE (picker != nullptr);
    CHECK (picker->isShowing());
    CHECK (picker->getTitle() == juce::String ("Carrier track"));
    CHECK (picker->getButtonText() == juce::String ("None"));
    auto* list = editor->findControlForTests ("carrier");
    REQUIRE (list != nullptr);
    CHECK (std::abs (picker->getScreenBounds().getCentreY() - list->getScreenBounds().getCentreY()) <= 1);
    CHECK (picker->getScreenX() >= list->getScreenBounds().getRight());

    // The synth: the vocoder listens to it, and plays it, all one step.
    REQUIRE (phazite::test::runMenuItem (picker->getMenu(), { "Synth" }));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getSidechainSource (*song.song, song.device) == tracks[1]);
    CHECK (juce::roundToInt (song.valueOf ("carrier")) == (int) phazite::devices::Vocoder::Carrier::track);
    CHECK (song.describeUndo() == juce::String ("Undo Sidechain from Synth"));
    CHECK (picker->getButtonText() == juce::String ("Synth"));
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor->getCornerText().isEmpty()); // the picker names the track, the header Track

    // Undone: the buzz again, and the picker says None once the editor looks.
    phazite::undo (*song.song);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (picker->getButtonText() == juce::String ("None"));
    CHECK (editor->getCornerText() == juce::String ("Buzz C3"));
}

TEST_CASE ("The vocoder's Main shows whole at 552 by 260, its bands first, taking the width, the carrier's buttons and track in its "
           "header, then Pitch, Formant and Unvoiced, Output at the right end; Main and More side by side at 1192 by 398")
{
    Song song (phazite::devices::Vocoder::typeID);
    auto shown = phazite::ui::createDeviceEditor (song.context, song.device);
    auto* editor = dynamic_cast<phazite::ui::VocoderEditor*> (shown.get());
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, 552, 260);
    REQUIRE (editor->getMinimumHeightAtWidth (552) <= 260);
    auto& bands = editor->getBands();
    const auto shows = [editor] (const char* id)
    {
        const auto* control = editor->findControlForTests (id);
        return control != nullptr && control->isShowing();
    };
    const auto boundsOf = [editor] (const juce::Component& c) { return editor->getLocalArea (&c, c.getLocalBounds()); };
    const auto check = [&]
    {
        auto& layout = editor->getLayout();
        CHECK_FALSE (layout.usesPages());

        for (int column = 0; column < layout.getNumColumns(); ++column)
        {
            CAPTURE (column);
            CHECK_FALSE (layout.usesTabs (column));
        }

        CHECK (phazite::test::findCutControls (*editor).isEmpty());
        phazite::test::checkChildrenApart (*editor);
        CHECK (bands.isShowing());
        CHECK (bands.getWidth() >= phazite::ui::GraphTint::minimumWidth);

        // The carrier as its four buttons in the header, and the track picker after them, level with them.
        auto* carrier = dynamic_cast<phazite::ui::ChoiceButtons*> (editor->findControlForTests ("carrier"));
        REQUIRE (carrier != nullptr);
        CHECK (carrier->isShowing());
        CHECK (carrier->getNumButtons() == 4);
        REQUIRE (editor->getHeader() != nullptr);
        CHECK (editor->getHeader()->isParentOf (carrier));
        auto* picker = editor->getTrackPicker();
        REQUIRE (picker != nullptr);
        CHECK (picker->isShowing());
        CHECK (editor->getHeader()->isParentOf (picker));
        CHECK (picker->getScreenX() >= carrier->getScreenBounds().getRight());
        CHECK (std::abs (picker->getScreenBounds().getCentreY() - carrier->getScreenBounds().getCentreY()) <= 1);

        // The rest of Main to the right of the bands: Pitch, then Formant and Unvoiced large, Output under them at the right.
        for (const auto* id : { "pitch", "formant", "unvoiced", "output" })
        {
            CAPTURE (id);
            REQUIRE (shows (id));
            CHECK (boundsOf (bands).getRight() < boundsOf (*editor->findControlForTests (id)).getX());
        }

        auto* pitch = editor->findControlForTests ("pitch");
        auto* formant = editor->findControlForTests ("formant");
        auto* unvoiced = editor->findControlForTests ("unvoiced");
        auto* output = editor->findControlForTests ("output");
        CHECK (formant->getWidth() >= phazite::ui::knobSize);
        CHECK (boundsOf (*formant).getX() > boundsOf (*pitch).getRight());
        CHECK (boundsOf (*unvoiced).getY() == boundsOf (*formant).getY());
        CHECK (boundsOf (*output).getY() > boundsOf (*formant).getBottom());
        CHECK (boundsOf (*output).getRight() >= boundsOf (*unvoiced).getRight() - phazite::ui::Space::s);
    };

    // At the dock's size, the range and the response are More's, and the bands say their range in their corner, beside the
    // buzz's note.
    check();
    CHECK_FALSE (shows ("bands"));
    CHECK_FALSE (shows ("attack"));
    REQUIRE (editor->getMoreButton() != nullptr);
    CHECK (editor->getMoreButton()->isShowing());
    CHECK (editor->doBandsSayTheirRange());
    const auto narrow = bands.getWidth();

    // Wider: More beside Main, the bands still saying their range, which fits beside the buzz's note.
    editor->setSize (1192, 398);
    check();
    CHECK (editor->areViewsSideBySide());
    CHECK_FALSE (editor->getMoreButton()->isShowing());

    for (const auto* id : { "bands", "lowFrequency", "highFrequency", "bandWidth", "attack", "release", "brightness", "stereo" })
    {
        CAPTURE (id);
        CHECK (shows (id));
    }

    CHECK (editor->doBandsSayTheirRange());
    CHECK (bands.getWidth() > narrow);

    // At a third of the dock, the bands on a page of their own, and Pitch, Formant, Unvoiced and Output together on the next,
    // one part under no tabs, each page named by a word none of its knobs nor a carrier says: the Pitch and the Output in a
    // row over Formant and Unvoiced.
    editor->setSize (184, 272);
    auto& layout = editor->getLayout();
    REQUIRE (layout.usesPages());
    CHECK (layout.getNumPages() == 2);
    CHECK (layout.getPageName (0) == juce::String ("Bands"));
    CHECK (layout.getPageName (1) == juce::String ("Controls"));
    layout.showPage (1);
    CHECK (phazite::test::findCutControls (*editor).isEmpty());
    phazite::test::checkChildrenApart (*editor);

    for (int column = 0; column < layout.getNumColumns(); ++column)
        CHECK_FALSE (layout.usesTabs (column));

    for (const auto* id : { "pitch", "formant", "unvoiced", "output" })
    {
        CAPTURE (id);
        CHECK (shows (id));
    }

    const auto& pitch = *editor->findControlForTests ("pitch");
    const auto& output = *editor->findControlForTests ("output");
    CHECK (boundsOf (output).getY() == boundsOf (pitch).getY());
    CHECK (boundsOf (output).getX() > boundsOf (pitch).getRight());
    CHECK (boundsOf (*editor->findControlForTests ("formant")).getY() > boundsOf (pitch).getBottom());
}

TEST_CASE ("The vocoder's Pitch is faint but for the Buzz, and its track picker faint but for Track, after an Undo too; a track "
           "picked while faint makes Track the carrier in the same step")
{
    Song song (phazite::devices::Vocoder::typeID);
    const auto tracks = phazite::ensureTracks (*song.song, 2);
    phazite::setTrackName (*song.song, tracks[1], "Synth");
    song.song->getHistory().clear();
    auto shown = phazite::ui::createDeviceEditor (song.context, song.device);
    auto* editor = dynamic_cast<phazite::ui::VocoderEditor*> (shown.get());
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, 552, 260);
    const juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();

    auto* grid = dynamic_cast<phazite::ui::ParameterControls*> (editor->findControlForTests ("pitch")->getParentComponent());
    REQUIRE (grid != nullptr);
    auto* carrier = dynamic_cast<phazite::ui::ChoiceButtons*> (editor->findControlForTests ("carrier"));
    REQUIRE (carrier != nullptr);
    auto* picker = editor->getTrackPicker();
    REQUIRE (picker != nullptr);
    using Carrier = phazite::devices::Vocoder::Carrier;

    // The Buzz: its Pitch plain, the picker faint; still a button, with its tooltip and its menu.
    CHECK (juce::roundToInt (song.valueOf ("carrier")) == (int) Carrier::buzz);
    CHECK_FALSE (grid->isStill (phazite::devices::Vocoder::pitch));
    CHECK (editor->isTrackPickerFaint());
    CHECK (picker->isEnabled());
    CHECK (picker->getTooltip().isNotEmpty());

    // Noise, by its button: the Pitch faint and still, the picker faint.
    phazite::test::Mouse (carrier->getButton ((int) Carrier::noise))
        .click (carrier->getButton ((int) Carrier::noise).getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    ticker->tickNow();
    CHECK (juce::roundToInt (song.valueOf ("carrier")) == (int) Carrier::noise);
    CHECK (song.describeUndo() == juce::String ("Undo Change Carrier"));
    CHECK (grid->isStill (phazite::devices::Vocoder::pitch));
    CHECK (editor->isTrackPickerFaint());

    // Undone, the Buzz again: the Pitch plain.
    phazite::undo (*song.song);
    ticker->tickNow();
    CHECK_FALSE (grid->isStill (phazite::devices::Vocoder::pitch));
    CHECK (editor->isTrackPickerFaint());

    // A track picked while the picker is faint: Track, the picker plain and the Pitch faint, one step; undone, all back.
    REQUIRE (phazite::test::runMenuItem (picker->getMenu(), { "Synth" }));
    phazite::test::dispatchPendingMessages();
    ticker->tickNow();
    CHECK (juce::roundToInt (song.valueOf ("carrier")) == (int) Carrier::track);
    CHECK (song.describeUndo() == juce::String ("Undo Sidechain from Synth"));
    CHECK_FALSE (editor->isTrackPickerFaint());
    CHECK (grid->isStill (phazite::devices::Vocoder::pitch));

    phazite::undo (*song.song);
    ticker->tickNow();
    CHECK (juce::roundToInt (song.valueOf ("carrier")) == (int) Carrier::buzz);
    CHECK (editor->isTrackPickerFaint());
    CHECK_FALSE (grid->isStill (phazite::devices::Vocoder::pitch));

    // Redone: Track again, the picker plain.
    phazite::redo (*song.song);
    ticker->tickNow();
    CHECK_FALSE (editor->isTrackPickerFaint());
}

TEST_CASE ("Stereo's switches are one row of named buttons in its header, its bar is named Phase, and its image takes the width "
           "at 552 by 260 and at 1192 by 398, saying the width only where its knob doesn't")
{
    Song song (phazite::devices::Stereo::typeID);
    phazite::ui::StereoEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 260);
    REQUIRE (editor.getMinimumHeightAtWidth (552) <= 260);
    auto& image = editor.getImage();
    const auto boundsOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    const auto check = [&]
    {
        auto& layout = editor.getLayout();
        CHECK_FALSE (layout.usesPages());

        for (int column = 0; column < layout.getNumColumns(); ++column)
            CHECK_FALSE (layout.usesTabs (column));

        CHECK (phazite::test::findCutControls (editor).isEmpty());
        phazite::test::checkChildrenApart (editor);

        // The switches, in the order the sound goes through them, each a button named on its face, in one row of the header.
        REQUIRE (editor.getHeader() != nullptr);
        std::optional<int> row;
        int lastRight = 0;

        for (const auto& [id, text] : { std::pair { "invertLeft", "Flip Left" }, std::pair { "invertRight", "Flip Right" },
                                        std::pair { "swap", "Swap" }, std::pair { "mono", "Mono" }, std::pair { "dcFilter", "DC Filter" } })
        {
            CAPTURE (id);
            auto* button = dynamic_cast<phazite::ui::ParameterSwitch*> (editor.findControlForTests (id));
            REQUIRE (button != nullptr);
            CHECK (button->isShowing());
            CHECK (editor.getHeader()->isParentOf (button));
            CHECK (button->getButtonText() == juce::String (text));
            CHECK (button->getTitle().isNotEmpty());
            const auto bounds = boundsOf (*button);
            CHECK (bounds.getY() == row.value_or (bounds.getY()));
            CHECK (bounds.getX() >= lastRight);
            row = bounds.getY();
            lastRight = bounds.getRight();
        }

        // The image first, taking the width; the controls to its right.
        CHECK (image.isShowing());
        CHECK (image.getWidth() >= phazite::ui::GraphTint::stereoMinimumWidth);

        for (const auto* id : { "width", "spread", "bassMonoFrequency", "balance", "gain" })
        {
            CAPTURE (id);
            auto* control = editor.findControlForTests (id);
            REQUIRE (control != nullptr);
            CHECK (control->isShowing());
            CHECK (boundsOf (image).getRight() < boundsOf (*control).getX());
        }

        // The bar beside its name, inside the image, as wide as the image leaves it; at its left, room for the word Phase,
        // and letters drawn there (more colours than the ground's, the letters' edges smoothed).
        const auto bar = editor.getBarArea();
        CHECK (bar.getRight() == image.getWidth());
        CHECK (bar.getBottom() == image.getHeight());
        const auto room = bar.withX (0).withWidth (bar.getX());
        CHECK ((float) room.getWidth()
               >= juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (phazite::ui::TextSize::small)), "Phase"));
        const auto drawn = image.createComponentSnapshot (room, true, 1.0f);
        std::set<juce::uint32> colours;

        for (int y = 0; y < drawn.getHeight(); ++y)
            for (int x = 0; x < drawn.getWidth(); ++x)
                colours.insert (drawn.getPixelAt (x, y).getARGB());

        CHECK (colours.size() > 4);

        // The Width's knob shows beside it, which says the width: the image's corner doesn't.
        CHECK_FALSE (editor.doesImageSayItsWidth());
    };

    check();
    const auto narrow = image.getWidth();
    editor.setSize (1192, 398);
    check();
    CHECK (image.getWidth() > narrow);
    CHECK (image.getWidth() > 1192 / 2);

    // At a third of the dock, the image on a page of its own says the width.
    editor.setSize (184, 272);
    phazite::test::forEveryPage (editor.getLayout(),
                                 [&]
                                 {
                                     if (image.isShowing())
                                         CHECK (editor.doesImageSayItsWidth());
                                 });
}

TEST_CASE ("A built-in device's editor in a window of its own wraps its parts to the window's width, and scrolls")
{
    Song song (phazite::devices::Synth::typeID);
    phazite::ui::DeviceWindowContent content (song.getDevice());
    REQUIRE (content.hasEditor());
    const auto wide = content.getWidth(), high = content.getHeight();
    phazite::test::TestWindow window (content, wide, high);
    auto* editor = content.getEditor();
    REQUIRE (editor != nullptr);
    const auto tallest = editor->getHeight();

    // Half as wide: the synth's columns wrap into rows, taller than the window, which scrolls to them.
    content.setSize (wide / 2, high);
    CHECK (editor->getWidth() <= wide / 2);
    CHECK (editor->getHeight() > tallest);
    CHECK (content.getMinimumHeight() > 0);
    phazite::test::checkChildrenApart (*editor);

    // As narrow as the window can be: its columns one under another, each whole. The widest thing it can't wrap is its
    // Voice part's row of eight controls (seven, and under half the width, until the Quality joined them in S6.7).
    CHECK (content.getMinimumWidth() <= wide * 3 / 5);
    content.setSize (content.getMinimumWidth(), high);
    phazite::test::checkChildrenApart (*editor);

    for (auto* child : editor->getChildren())
        if (child->isVisible())
            CHECK (editor->getLocalBounds().contains (child->getBounds()));
}

TEST_CASE ("A built-in device's editor that doesn't wrap narrows its window only as far as its graph narrows, beside its controls")
{
    Song song (phazite::devices::Equalizer::typeID);
    phazite::ui::DeviceWindowContent content (song.getDevice());
    REQUIRE (content.hasEditor());
    const auto wide = content.getWidth(), high = content.getHeight();
    CHECK (content.getMinimumWidth() < wide);
    CHECK (content.getMinimumWidth() > phazite::ui::GraphTint::minimumWidth);

    // At its least, the graph narrowed beside the band's controls, each whole.
    phazite::test::TestWindow window (content, wide, high);
    content.setSize (content.getMinimumWidth(), high);
    auto* editor = content.getEditor();
    REQUIRE (editor != nullptr);
    phazite::test::checkChildrenApart (*editor);

    for (auto* child : editor->getChildren())
        if (child->isVisible())
            CHECK (editor->getLocalBounds().contains (child->getBounds()));
}

TEST_CASE ("The saturator's High Cut says that it plays an octave above the Low Cut at least, before its range")
{
    Song song (Saturator::typeID);
    phazite::ui::SaturatorEditor editor (song.getDevice());
    auto* to = dynamic_cast<juce::SettableTooltipClient*> (editor.findControlForTests ("bandHigh"));
    REQUIRE (to != nullptr);
    CHECK (to->getTooltip()
           == "Band High Cut: it plays an octave above the Low Cut at least, whatever it is set to. From 200 Hz to 20.0 kHz, "
              "20.0 kHz at first. Drag up or down, or click it and type a value; double-click for where it started, or "
              "right-click to automate or modulate it");
}
