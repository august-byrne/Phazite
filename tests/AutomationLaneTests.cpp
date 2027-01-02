// SPDX-License-Identifier: AGPL-3.0-or-later
// Automation lanes in the playlist (src/ui/playlist/PlaylistAutomation.cpp), driven with the mouse as the user would:
// a lane under its track, points added (pulled from the line too), moved, drawn, painted, selected and deleted, lines bent
// at their handles, the lane's header, the master's row, and a fader's right-click (src/ui/components/Controls.h).
#include "EditorScreens.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/internal/Selection.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/automation/AutomationModel.h"
#include "song/base/internal/Schema.h"
#include "song/commands/internal/Undo.h"
#include "song/mixer/MixerModel.h"
#include "song/modulation/ModulationModel.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/ParameterText.h"
#include "ui/components/ValueText.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeights.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <algorithm>
#include <optional>

namespace
{
using phazite::AutomationShape;
using phazite::BeatPosition;
using phazite::ParameterRef;

// A playlist in a window with two tracks, the first showing its volume's lane, and the commands and keys the app gives it.
struct LaneScreen
{
    LaneScreen()
    {
        tracks = phazite::ensureTracks (*song, 2);
        phazite::setSong (context, song.get());
        volume = phazite::getVolume (context, trackID (0)).getRef();
        phazite::showAutomationLane (context, volume);
        song->getHistory().clear();

        phazite::addSelectionCommands (registry, getSelection (context), getRangeSelection (context), &context);
        phazite::ui::addTimelineCommands (registry, [this] { return &playlist; });
        playlist.addCommands (registry);
        window.addKeyListener (&shortcutKeys); // as the main window does
        phazite::test::dispatchPendingMessages();
    }

    ~LaneScreen()
    {
        window.removeKeyListener (&shortcutKeys);
        phazite::setSong (context, nullptr);
    }

    phazite::TrackID trackID (int track) const { return tracks[(size_t) track]; }

    // The lane's view, which the mouse uses (its tooltip and title name it after its parameter).
    juce::Component& lane (const juce::String& title = "Automation of Volume")
    {
        auto* found = phazite::test::findComponentWithTitle (playlist, title);
        REQUIRE (found != nullptr);
        return *found;
    }

    // Where a beat and a position along the control's travel are in a lane (the volume's), from 0 to 1, as the lane draws
    // them.
    juce::Point<int> at (double beat, float value, const juce::String& title = "Automation of Volume")
    {
        const auto area = lane (title).getLocalBounds().toFloat().withTrimmedBottom (1.0f).reduced (
            0.0f, phazite::ui::LaneTint::selectedPointRadius + 1.0f);
        return { juce::roundToInt (playlist.getView().beatToX (BeatPosition::fromBeats (beat))),
                 juce::roundToInt (area.getBottom() - value * area.getHeight()) };
    }

    std::vector<phazite::AutomationPoint> getPoints() const { return phazite::getAutomationPoints (context, volume); }

    std::vector<double> getBeats() const
    {
        std::vector<double> beats;

        for (const auto& point : getPoints())
            beats.push_back (point.beat.inBeats());

        return beats;
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    std::vector<phazite::TrackID> tracks;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    ParameterRef volume;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry }; // with the default keymap
    phazite::ui::KeyDispatcher shortcutKeys { commands, phazite::ui::getUsLayout() };
    phazite::ui::Playlist playlist { commands, context };
    phazite::test::TestWindow window { playlist, 1000, 600 };
};
} // namespace

TEST_CASE ("A lane shows under its track, and a click on it adds a point, on the grid")
{
    LaneScreen screen;
    auto& lane = screen.lane();
    CHECK (lane.isShowing());
    CHECK (lane.getHeight() == phazite::AutomationLane::defaultHeight);

    // Under the first track's row, as wide as the lanes.
    auto* header = phazite::test::findComponentWithTitle (screen.playlist, "Automation lane: Volume");
    REQUIRE (header != nullptr);
    CHECK (header->isShowing());

    phazite::test::Mouse mouse (lane);
    mouse.click (screen.at (4.1, 0.75f));
    const auto points = screen.getPoints();
    REQUIRE (points.size() == 1);
    CHECK (points[0].beat.inBeats() == doctest::Approx (4.0)); // snapped
    CHECK (points[0].position == doctest::Approx (0.75f).epsilon (0.05));
    CHECK (screen.describeUndo() == juce::String ("Undo Add Automation Point"));
    CHECK (screen.context.getSongSelection().getSelectedAutomationPoints().indices == std::vector { 0 });
}

TEST_CASE ("A macro's knob automates its value: Automate shows its lane under its track, named for its track's modulators, where a "
           "click adds a point; its Modulate is greyed")
{
    phazite::test::PlaylistScreen screen;
    auto& context = screen.context;
    const auto track = screen.tracks[0];
    const auto macro = phazite::addModulator (context, track, phazite::ModulatorType::macro);
    screen.getSong().getHistory().clear();
    phazite::ui::Knob knob ("Macro 1", 0.0);
    phazite::ui::ParameterAttachment attachment (knob);
    attachment.setParameter (phazite::getModulatorParameter (context, macro, phazite::getModulatorParameters (context, macro)[0].id));
    const ParameterRef value { phazite::DeviceID::fromRaw (macro.getRaw()), juce::String (macro.getRaw()) };

    auto menu = attachment.getMenu();
    const auto* automate = phazite::test::findMenuItem (menu, { "Automate" });
    const auto* modulate = phazite::test::findMenuItem (menu, { "Modulate" });
    REQUIRE (automate != nullptr);
    REQUIRE (modulate != nullptr);
    CHECK (automate->isEnabled);
    CHECK_FALSE (modulate->isEnabled);

    REQUIRE (phazite::test::runMenuItem (menu, { "Automate" }));
    phazite::test::deliverChanges();
    auto* lane = phazite::test::findComponentWithTitle (screen.playlist, "Automation of Modulators: Macro 1");
    REQUIRE (lane != nullptr);
    CHECK (lane->isShowing());
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Automation lane: Modulators: Macro 1") != nullptr);

    // A click in it adds a point, on the grid, as one step; the knob's Delete Automation is enabled then.
    phazite::test::Mouse mouse (*lane);
    mouse.click ({ screen.xOf (4.1), lane->getHeight() / 2 });
    const auto points = phazite::getAutomationPoints (context, value);
    REQUIRE (points.size() == 1);
    CHECK (points[0].beat.inBeats() == doctest::Approx (4.0));
    CHECK (screen.describeUndo() == juce::String ("Undo Add Automation Point"));
    menu = attachment.getMenu();
    const auto* remove = phazite::test::findMenuItem (menu, { "Delete Automation" });
    REQUIRE (remove != nullptr);
    CHECK (remove->isEnabled);
}

TEST_CASE ("The wash under a lane's line reaches down to the line under the lane")
{
    // The owner, 2026-11-07: the wash stopped short of the lane's bottom, above the room kept for the points' dots, which
    // looked like a gap under the lane wider than other DAWs'.
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (0.0), 0.5f });
    phazite::test::dispatchPendingMessages();

    auto& lane = screen.lane();
    const auto area = screen.playlist.getLocalArea (&lane, lane.getLocalBounds());
    const auto image = screen.window.paintEverything();
    const auto x = area.getX() + screen.at (2.37, 0.5f).x; // between grid lines
    const auto washed = image.getPixelAt (x, area.getY() + screen.at (2.37, 0.25f).y);
    const auto bottom = image.getPixelAt (x, area.getBottom() - 2); // the last row above the line under the lane
    CHECK (std::abs ((int) bottom.getRed() - (int) washed.getRed()) <= 2);
    CHECK (std::abs ((int) bottom.getGreen() - (int) washed.getGreen()) <= 2);
    CHECK (std::abs ((int) bottom.getBlue() - (int) washed.getBlue()) <= 2);
}

TEST_CASE ("Dragging a point moves it on the grid as one step, and a double-click deletes it")
{
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (4.0), 0.5f });
    phazite::test::dispatchPendingMessages();
    screen.song->getHistory().clear();

    phazite::test::Mouse mouse (screen.lane());
    mouse.press (screen.at (4.0, 0.5f));
    mouse.dragTo (screen.at (5.0, 0.6f));
    mouse.dragTo (screen.at (6.1, 0.75f));
    mouse.release();
    mouse.pause();

    auto points = screen.getPoints();
    REQUIRE (points.size() == 1);
    CHECK (points[0].beat.inBeats() == doctest::Approx (6.0));
    CHECK (points[0].position == doctest::Approx (0.75f).epsilon (0.05));
    CHECK (screen.describeUndo() == juce::String ("Undo Move Automation Points"));

    // One step takes the whole drag back.
    phazite::undo (*screen.song);
    CHECK (screen.getBeats() == std::vector { 4.0 });
    phazite::redo (*screen.song);

    mouse.doubleClick (screen.at (6.0, screen.getPoints()[0].position));
    CHECK (screen.getPoints().empty());
}

TEST_CASE ("A double-click on a lane's empty space or its line adds one point, one undo step, and clicks after it do nothing more")
{
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (4.0), 0.5f });
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (12.0), 0.5f });
    phazite::test::dispatchPendingMessages();
    screen.song->getHistory().clear();
    const auto steps = [&screen] { return screen.song->getHistory().getUndoNames().size(); };
    phazite::test::Mouse mouse (screen.lane());
    const auto clickTimes = [&mouse] (int times, juce::Point<int> where)
    {
        for (int i = 0; i < times; ++i)
        {
            mouse.press (where);
            mouse.release();
        }

        mouse.pause();
        phazite::test::dispatchPendingMessages();
    };

    // On an empty spot, and on the line (away from the handle in its middle).
    for (const auto where : { screen.at (16.0, 0.8f), screen.at (6.0, 0.5f) })
    {
        for (const auto times : { 1, 2, 3, 4 })
        {
            CAPTURE (where.x);
            CAPTURE (times);
            const auto before = steps();
            clickTimes (times, where);
            CHECK (screen.getPoints().size() == 3);
            CHECK (steps() == before + 1);
            phazite::undo (*screen.song);
            phazite::test::dispatchPendingMessages();
            REQUIRE (screen.getPoints().size() == 2);
        }
    }

    // On a point that was there, two delete it, and a third adds none in its place.
    const auto before = steps();
    clickTimes (3, screen.at (4.0, 0.5f));
    CHECK (screen.getBeats() == std::vector { 12.0 });
    CHECK (steps() == before + 1);
}

TEST_CASE ("A point's menu types its value in a field over it, in the parameter's units, for every point selected, as one step")
{
    // The owner, 2026-11-13: "dragging to exactly the right point can be hard"; as Ableton Live's Edit Value and FL Studio's
    // Type in value... on a point's right-click.
    // The point's menu opens inside the window, as the app's menus do (Popups.h), on a display JUCE places it by, which
    // the tests' machine may not have (Linux CI's, where a menu in a window of its own crashed, 2026-11-14).
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::ScopedDisplay display;
    LaneScreen screen;
    phazite::ui::setPopupsInside (screen.window);

    for (const auto& [beat, value] : { std::pair { 0.0, 0.5f }, std::pair { 4.0, 0.6f }, std::pair { 8.0, 0.7f } })
        phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (beat), value });

    phazite::test::dispatchPendingMessages();
    screen.song->getHistory().clear();
    const auto& typeValue = *screen.registry.find ("automation.typeValue");
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (typeValue)); // no point selected

    // A right-click on the second point selects it, and shows its menu, Type a Value... first; the lane's own has none.
    phazite::test::Mouse mouse (screen.lane());
    mouse.click (screen.at (4.0, 0.6f), juce::ModifierKeys::rightButtonModifier);
    juce::PopupMenu::dismissAllActiveMenus();
    CHECK (screen.context.getSongSelection().getSelectedAutomationPoints().indices == std::vector { 1 });
    CHECK (phazite::CommandRegistry::isEnabled (typeValue));
    auto menu = screen.playlist.makeLaneMenu (screen.trackID (0), screen.volume, true);
    CHECK (phazite::test::findMenuItem (screen.playlist.makeLaneMenu (screen.trackID (0), screen.volume), { "Type a Value..." })
           == nullptr);

    // The field over the point, with its value in decibels, all of it selected: "-6" typed and Enter set it, as one step.
    const auto* item = phazite::test::findMenuItem (menu, { "Type a Value..." });
    REQUIRE (item != nullptr);
    CHECK (item->isEnabled);
    REQUIRE (screen.registry.invoke ("automation.typeValue")); // as the item runs it, through the command manager
    auto* field = screen.playlist.getAutomationValueField();
    REQUIRE (field != nullptr);
    CHECK (field->isShowing());
    CHECK (field->hasKeyboardFocus (false));
    CHECK (field->getText() == phazite::ui::formatDecibels (phazite::faderPositionToDecibels (0.6f)));
    CHECK (field->getHighlightedRegion().getLength() == field->getText().length());
    const auto lane = screen.playlist.getLocalArea (&screen.lane(), screen.lane().getLocalBounds());
    CHECK (screen.playlist.getLocalArea (field->getParentComponent(), field->getBounds()).getCentreX()
           == doctest::Approx (lane.getX() + screen.at (4.0, 0.6f).x).epsilon (0.01));

    for (const auto key : { '-', '6' })
        screen.window.pressKey (juce::KeyPress (key, {}, (juce::juce_wchar) key));

    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (screen.playlist.getAutomationValueField() == nullptr);
    CHECK (screen.getPoints()[1].position == doctest::Approx (phazite::decibelsToFaderPosition (-6.0f)));
    CHECK (screen.getPoints()[0].position == doctest::Approx (0.5f));
    CHECK (screen.describeUndo() == juce::String ("Undo Set Automation Value"));
    phazite::test::dispatchPendingMessages(); // the field goes, a message after it closed

    // Every point selected takes it, from the command too; Esc leaves them, and text that names no value changes nothing.
    screen.context.getSongSelection().selectAutomationPoints (screen.volume, { 0, 2 });
    REQUIRE (screen.registry.invoke ("automation.typeValue"));
    REQUIRE (screen.playlist.getAutomationValueField() != nullptr);
    screen.playlist.getAutomationValueField()->setText ("0 dB", false);
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (screen.getPoints()[0].position == doctest::Approx (phazite::decibelsToFaderPosition (0.0f)));
    CHECK (screen.getPoints()[2].position == doctest::Approx (phazite::decibelsToFaderPosition (0.0f)));
    phazite::test::dispatchPendingMessages();

    for (const auto* text : { "", "loud" })
    {
        REQUIRE (screen.registry.invoke ("automation.typeValue"));
        REQUIRE (screen.playlist.getAutomationValueField() != nullptr);
        screen.playlist.getAutomationValueField()->setText (text, false);
        screen.window.pressKey (juce::KeyPress (juce::String (text).isEmpty() ? juce::KeyPress::escapeKey : juce::KeyPress::returnKey));
        CHECK (screen.getPoints()[0].position == doctest::Approx (phazite::decibelsToFaderPosition (0.0f)));
        phazite::test::dispatchPendingMessages();
    }

    CHECK (screen.describeUndo() == juce::String ("Undo Set Automation Value"));
    phazite::undo (*screen.song);
    CHECK (screen.getPoints()[0].position == doctest::Approx (0.5f));
}

TEST_CASE ("A typed value's field is named after the lane's parameter, not read back from the lane's shown title")
{
    // The field's name is made from what the lane shows, the parameter's name, never cut out of the lane's own title, whose
    // words are the strings table's and may be said otherwise.
    const phazite::test::ScopedDisplay display;
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (4.0), 0.6f });
    phazite::test::dispatchPendingMessages();
    auto& lane = screen.lane();
    lane.setTitle ("Volume's lane"); // the lane's title said in other words
    screen.context.getSongSelection().selectAutomationPoints (screen.volume, { 0 });
    REQUIRE (screen.registry.invoke ("automation.typeValue"));
    const auto* field = screen.playlist.getAutomationValueField();
    REQUIRE (field != nullptr);
    CHECK (field->getTitle() == "Value of Volume");
}

TEST_CASE ("A cutoff's lane runs evenly along its knob: the line drawn is the line played, its middle the knob's, typed in hertz")
{
    // Roadmap S4.7: a lane's height is the control's travel, as its knob turns, so a straight line drawn is the even sweep the
    // engine plays: halfway from 20 Hz to 20 kHz, the line is halfway up, at the knob's middle, 632 Hz.
    LaneScreen screen;

    for (const auto& type : phazite::getDeviceTypes (screen.context))
        if (type.identity.identifier == juce::String ("phaziteFilter"))
            phazite::addEffect (screen.context, screen.trackID (0), type);

    const auto effects = phazite::getEffects (screen.context, screen.trackID (0));
    REQUIRE (effects.size() == 1);
    const ParameterRef cutoff { effects[0].id, "cutoff" };
    const auto handle = phazite::getParameter (screen.context, cutoff);
    const auto range = handle.getRange();
    phazite::showAutomationLane (screen.context, cutoff);
    phazite::addAutomationPoint (screen.context, cutoff, { BeatPosition(), phazite::toControlPosition (range, 20.0f) });
    phazite::addAutomationPoint (screen.context, cutoff, { BeatPosition::fromBeats (8.0), phazite::toControlPosition (range, 20000.0f) });
    phazite::test::dispatchPendingMessages();
    const juce::String title ("Automation of Filter: Cutoff");
    auto& lane = screen.lane (title);

    // The line's bend handle, in its middle, is halfway up the lane, at the knob's middle, not where 10 kHz would be; a
    // quarter of the way along, the Smart Tool finds the line a quarter of the way up (where 5 kHz would be, for a line
    // straight in hertz), and a press there puts a point on it.
    phazite::test::Mouse mouse (lane);
    mouse.moveTo (screen.at (4.0, 0.5f, title));
    CHECK (lane.getDescription().startsWith ("Drag the handle"));
    mouse.moveTo (screen.at (4.0, phazite::toControlPosition (range, 10010.0f), title));
    CHECK_FALSE (lane.getDescription().startsWith ("Drag the handle"));
    mouse.moveTo (screen.at (2.0, 0.25f, title));
    CHECK (lane.getDescription().startsWith ("Click to add a point on the line"));
    mouse.moveTo (screen.at (2.0, phazite::toControlPosition (range, 5015.0f), title));
    CHECK_FALSE (lane.getDescription().startsWith ("Click to add a point on the line"));
    mouse.click (screen.at (2.0, 0.25f, title));
    auto points = phazite::getAutomationPoints (screen.context, cutoff);
    REQUIRE (points.size() == 3);
    CHECK (points[1].beat.inBeats() == doctest::Approx (2.0));
    CHECK (points[1].position == doctest::Approx (0.25f).epsilon (0.001));

    // Typed in hertz, as its knob shows it, the point goes where the knob would be for it: 632 Hz, the knob's middle.
    screen.context.getSongSelection().selectAutomationPoints (cutoff, { 1 });
    REQUIRE (screen.registry.invoke ("automation.typeValue"));
    auto* field = screen.playlist.getAutomationValueField();
    REQUIRE (field != nullptr);
    CHECK (field->getText()
           == phazite::ui::formatParameterText (handle, phazite::ParameterKind::other,
                                                phazite::fromControlPosition (range, points[1].position)));
    field->setText ("632.456 Hz", false);
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    points = phazite::getAutomationPoints (screen.context, cutoff);
    CHECK (points[1].position == doctest::Approx (0.5f).epsilon (0.0001));
    CHECK (phazite::fromControlPosition (range, points[1].position) == doctest::Approx (632.456f).epsilon (0.0001));
    phazite::test::dispatchPendingMessages(); // the field goes, a message after it closed
}

TEST_CASE ("Dragging one of several points moves that point only")
{
    LaneScreen screen;
    phazite::test::Mouse mouse (screen.lane());

    // Three points clicked in, as the user adds them.
    for (const auto beat : { 2.0, 4.0, 6.0 })
    {
        mouse.click (screen.at (beat, 0.5f));
        mouse.pause();
    }

    REQUIRE (screen.getBeats() == std::vector { 2.0, 4.0, 6.0 });

    mouse.press (screen.at (4.0, 0.5f));
    mouse.dragTo (screen.at (4.5, 0.6f));
    mouse.dragTo (screen.at (5.0, 0.75f));
    mouse.release();
    mouse.pause();

    const auto points = screen.getPoints();
    REQUIRE (points.size() == 3);
    CHECK (screen.getBeats() == std::vector { 2.0, 5.0, 6.0 });
    CHECK (points[0].position == doctest::Approx (0.5f).epsilon (0.05));
    CHECK (points[1].position == doctest::Approx (0.75f).epsilon (0.05));
    CHECK (points[2].position == doctest::Approx (0.5f).epsilon (0.05));
}

TEST_CASE ("A press on the line adds a point on it, which a drag pulls, as one step")
{
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (2.0), 0.2f });
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (6.0), 0.6f });
    phazite::test::dispatchPendingMessages();
    screen.song->getHistory().clear();
    phazite::test::Mouse mouse (screen.lane());

    // At beat 3 the line is at 0.3, away from the bend handle in its middle (beat 4).
    REQUIRE (screen.at (3.0, 0.3f).getDistanceFrom (screen.at (4.0, 0.4f)) > phazite::ui::LaneTint::grabDistance);
    mouse.press (screen.at (3.1, 0.3f));
    mouse.dragTo (screen.at (3.1, 0.5f));
    mouse.dragTo (screen.at (3.1, 0.8f));
    mouse.release();
    mouse.pause();

    auto points = screen.getPoints();
    REQUIRE (points.size() == 3);
    CHECK (screen.getBeats() == std::vector { 2.0, 3.0, 6.0 }); // on the grid
    CHECK (points[1].position == doctest::Approx (0.8f).epsilon (0.05));
    CHECK (points[0].position == doctest::Approx (0.2f).epsilon (0.05)); // the line's ends stay
    CHECK (points[2].position == doctest::Approx (0.6f).epsilon (0.05));
    CHECK (screen.describeUndo() == juce::String ("Undo Add Automation Point"));
    phazite::undo (*screen.song);
    CHECK (screen.getBeats() == std::vector { 2.0, 6.0 });

    // A click on the line puts a point on it, where the line is, so that nothing sounds different; Alt places it off the
    // grid (a pixel at this zoom is a 24th of a beat).
    mouse.click (screen.at (5.3, 0.53f), juce::ModifierKeys::altModifier);
    mouse.pause();
    points = screen.getPoints();
    REQUIRE (points.size() == 3);
    CHECK (points[1].beat.inBeats() == doctest::Approx (5.3).epsilon (0.005));
    CHECK (points[1].position == doctest::Approx (0.53f).epsilon (0.02));
    CHECK (screen.describeUndo() == juce::String ("Undo Add Automation Point"));
}

TEST_CASE ("The handle in the middle of a line bends it, and a double-click on the handle straightens it")
{
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (2.0), 0.2f });
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (6.0), 0.6f });
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.lane());

    // The handle is on the line, halfway between the points: dragging it up bows the rising line up. Its curve goes
    // below 0, and no further than where the line still runs from point to point, however far the mouse goes; the
    // points stay where they are. No keys are needed.
    mouse.press (screen.at (4.0, 0.4f));
    mouse.dragTo (screen.at (4.0, 0.55f));
    CHECK (screen.getPoints()[0].curve < -0.05f);
    CHECK (screen.getPoints()[0].curve > -phazite::AutomationPoint::maxBend);
    mouse.dragTo (screen.at (4.0, 1.0f));
    mouse.dragTo ({ screen.at (4.0, 1.0f).x, 0 });
    mouse.release();
    mouse.pause();
    auto points = screen.getPoints();
    REQUIRE (points.size() == 2);
    CHECK (points[0].curve == doctest::Approx (-phazite::AutomationPoint::maxBend));
    CHECK (screen.getBeats() == std::vector { 2.0, 6.0 });
    CHECK (points[0].position == doctest::Approx (0.2f).epsilon (0.05));
    CHECK (points[1].position == doctest::Approx (0.6f).epsilon (0.05));
    CHECK (screen.describeUndo() == juce::String ("Undo Bend Automation"));

    // The handle stays on the bent line, in its middle: a double-click there straightens it.
    const auto middle = phazite::getAutomationPositions (screen.context, screen.volume,
                                                         { BeatPosition::fromBeats (4.0), BeatPosition::fromBeats (4.0) }, 1);
    REQUIRE (middle.size() == 1);
    CHECK (middle[0] > 0.45f);
    mouse.doubleClick (screen.at (4.0, middle[0]));
    CHECK (screen.getPoints()[0].curve == doctest::Approx (0.0f));
    CHECK (screen.getPoints().size() == 2);
    CHECK (screen.describeUndo() == juce::String ("Undo Straighten Automation"));
}

TEST_CASE ("Ctrl adds a point to the selection, and dragging one of the selected points moves them all")
{
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (2.0), 0.2f });
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (6.0), 0.6f });
    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.lane());

    mouse.click (screen.at (2.0, 0.2f));
    mouse.pause();
    mouse.click (screen.at (6.0, 0.6f), juce::ModifierKeys::commandModifier);
    mouse.pause();
    CHECK (screen.context.getSongSelection().getSelectedAutomationPoints().indices == std::vector { 0, 1 });

    // Shift is for fine steps only: it doesn't change the selection.
    mouse.press (screen.at (6.0, 0.6f), juce::ModifierKeys::shiftModifier);
    mouse.dragTo (screen.at (6.0, 0.7f));
    mouse.dragTo (screen.at (6.0, 1.0f));
    mouse.release();
    mouse.pause();
    auto points = screen.getPoints();
    REQUIRE (points.size() == 2);
    CHECK (points[0].position == doctest::Approx (0.28f).epsilon (0.05)); // a fifth as far as the mouse went
    CHECK (points[1].position == doctest::Approx (0.68f).epsilon (0.05));

    // Without Shift, as far as the mouse goes.
    mouse.press (screen.at (6.0, points[1].position));
    mouse.dragTo (screen.at (6.0, points[1].position + 0.2f));
    mouse.dragTo (screen.at (6.0, points[1].position + 0.1f));
    mouse.release();
    mouse.pause();
    points = screen.getPoints();
    CHECK (points[0].position == doctest::Approx (0.38f).epsilon (0.05));
    CHECK (points[1].position == doctest::Approx (0.78f).epsilon (0.05));
    CHECK (screen.getBeats() == std::vector { 2.0, 6.0 });
    CHECK (screen.describeUndo() == juce::String ("Undo Move Automation Points"));
}

TEST_CASE ("A press a little beside a point takes the point rather than selecting")
{
    LaneScreen screen;
    phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (4.0), 0.5f });
    phazite::test::dispatchPendingMessages();

    phazite::test::Mouse mouse (screen.lane());
    const auto beside = screen.at (4.0, 0.5f) + juce::Point<int> (6, 3);
    mouse.press (beside);
    mouse.dragTo (beside + juce::Point<int> (0, -10));
    mouse.release();
    mouse.pause();
    CHECK (screen.getPoints()[0].position > 0.55f);
    CHECK (screen.describeUndo() == juce::String ("Undo Move Automation Points"));
}

TEST_CASE ("Draw draws steps on the grid, and Paint the chosen shape between where it starts and ends")
{
    LaneScreen screen;
    auto& playlist = screen.playlist;
    phazite::test::Mouse mouse (screen.lane());

    // Draw, at a grid of a beat: a step for each beat the mouse passes, two points each.
    playlist.setGrid ({ .adaptive = false, .fixedLevel = 9 }); // a beat
    playlist.setTool (phazite::ui::Tool::draw);
    mouse.press (screen.at (0.5, 0.25f));
    mouse.dragTo (screen.at (1.5, 0.5f));
    mouse.dragTo (screen.at (2.5, 0.75f));
    mouse.release();
    mouse.pause();
    CHECK (screen.getBeats() == std::vector { 0.0, 1.0, 1.0, 2.0, 2.0, 3.0 });
    CHECK (screen.getPoints()[4].position == doctest::Approx (0.75f).epsilon (0.05));
    CHECK (screen.describeUndo() == juce::String ("Undo Draw Automation"));

    // Paint: a square from beat 4 to beat 8 at a grid of a beat: four cycles, replacing nothing else.
    playlist.setTool (phazite::ui::Tool::paint);
    mouse.press (screen.at (4.0, 0.2f));
    mouse.dragTo (screen.at (8.0, 0.8f));
    mouse.release();
    mouse.pause();
    const auto points = screen.getPoints();
    CHECK (points.size() >= 6 + 8);
    CHECK (screen.getBeats()[0] == doctest::Approx (0.0)); // what Draw drew stays
}

TEST_CASE ("Dragging over empty lane space selects the points in the rectangle, and Delete deletes them")
{
    LaneScreen screen;

    for (const auto beat : { 2.0, 4.0, 6.0 })
        phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (beat), 0.5f });

    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.lane());
    mouse.press (screen.at (3.0, 0.9f));
    mouse.dragTo (screen.at (7.0, 0.1f));
    mouse.release();
    mouse.pause();

    CHECK (screen.context.getSongSelection().getSelectedAutomationPoints().indices == std::vector { 1, 2 });
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::deleteKey));
    screen.window.releaseKeys();
    CHECK (screen.getBeats() == std::vector { 2.0 });
}

TEST_CASE ("A tool is picked at once after the Delete Tool takes a lane's last point, and the lane with it")
{
    // Known bug 289: a lane that shows for its automation alone goes under the mouse, whose release then reaches nobody, and
    // the tool picked next waited for it.
    using phazite::ui::Tool;
    LaneScreen screen;
    const juce::String title ("Automation of Pan");
    const auto pan = phazite::getPan (screen.context, screen.trackID (1)).getRef();
    phazite::addAutomationPoint (screen.context, pan, { BeatPosition::fromBeats (4.0), 0.5f });
    phazite::test::dispatchPendingMessages();
    const juce::Component::SafePointer<juce::Component> lane (&screen.lane (title));

    screen.playlist.setTool (Tool::erase);
    phazite::test::Mouse mouse (screen.playlist); // the lane is gone as the button comes up
    mouse.press (screen.playlist.getLocalPoint (lane.getComponent(), screen.at (4.0, 0.5f, title)));
    CHECK (phazite::getAutomationPoints (screen.context, pan).empty());
    phazite::test::dispatchPendingMessages();
    REQUIRE (lane == nullptr);
    mouse.release();
    mouse.pause();

    screen.playlist.setTool (Tool::smart);
    CHECK (screen.playlist.getTool() == Tool::smart);
}

TEST_CASE (
    "A double-click on a lane's header collapses it to a thin row, as a collapsed track's lanes are, and on the master's row its lanes")
{
    LaneScreen screen;
    auto& context = screen.context;
    const auto track = screen.trackID (0);
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Hide lane") == nullptr);     // lanes collapse; nothing hides
    CHECK (phazite::test::findComponentWithTitle (screen.playlist, "Collapse lane") == nullptr); // no chevron: a double-click

    // On its name too, which is no button while the lane has automation.
    phazite::addAutomationPoint (context, screen.volume, { BeatPosition::fromBeats (2.0), 0.5f });
    phazite::test::dispatchPendingMessages();
    auto* header = phazite::test::findComponentWithTitle (screen.playlist, "Automation lane: Volume");
    REQUIRE (header != nullptr);
    phazite::test::Mouse mouse (*header);
    mouse.doubleClick ({ header->getWidth() / 2, header->getHeight() / 3 });
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getAutomationLanes (context, track).size() == 1);
    CHECK (phazite::getAutomationLanes (context, track)[0].collapsed);
    CHECK (screen.lane().isShowing());
    CHECK (screen.lane().getHeight() == phazite::ui::TrackHeight::collapsed);
    mouse.doubleClick ({ header->getWidth() / 2, header->getHeight() / 3 });
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::getAutomationLanes (context, track)[0].collapsed);
    mouse.doubleClick ({ header->getWidth() / 2, header->getHeight() / 3 });
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getAutomationLanes (context, track)[0].collapsed);

    // A double-click on the thin lane expands it.
    phazite::test::Mouse onLane (screen.lane());
    onLane.doubleClick (screen.lane().getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::getAutomationLanes (context, track)[0].collapsed);
    CHECK (screen.lane().getHeight() == phazite::AutomationLane::defaultHeight);

    // A collapsed track's lanes are thin rows too, never hidden.
    phazite::setCollapsed (context, track, true);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.lane().isShowing());
    CHECK (screen.lane().getHeight() == phazite::ui::TrackHeight::collapsed);
    phazite::setCollapsed (context, track, false);
    phazite::test::dispatchPendingMessages();

    // The master's volume: its lane shows under a row named Master, below the tracks, which a double-click collapses.
    phazite::showAutomationLane (context, phazite::getMasterVolume (context).getRef());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getMasterRow (context).has_value());
    auto* master = phazite::test::findComponentWithTitle (screen.playlist, "Master");
    REQUIRE (master != nullptr);
    CHECK (master->isShowing());
    phazite::test::Mouse onMasterRow (*master);
    onMasterRow.doubleClick (master->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getMasterRow (context)->collapsed);

    // Clicking the master's row selects nothing: it can't be moved or deleted.
    phazite::test::Mouse onMaster (*master);
    onMaster.click (master->getLocalBounds().getCentre());
    CHECK (context.getSongSelection().getTracks().empty());
}

TEST_CASE ("A parameter that gets automation shows its lane at once, as automation never hides")
{
    LaneScreen screen;
    const auto countLanes = [&screen]
    {
        auto count = 0;

        for (auto* component : phazite::test::findAll<juce::Component> (screen.playlist))
            if (component->getTitle() == "Automation of Volume" && component->isShowing())
                ++count;

        return count;
    };

    REQUIRE (countLanes() == 1); // the first track's, shown
    const auto second = phazite::getVolume (screen.context, screen.trackID (1)).getRef();
    phazite::addAutomationPoint (screen.context, second, { BeatPosition::fromBeats (2.0), 0.4f });
    phazite::test::dispatchPendingMessages();
    CHECK (countLanes() == 2);
    CHECK (phazite::getAutomationLanes (screen.context, screen.trackID (1)).size() == 1);
}

TEST_CASE ("Right-clicking a fader shows its menu instead of moving it")
{
    LaneScreen screen;
    phazite::ui::Fader fader (phazite::ui::Fader::Direction::vertical, "Volume", 0.75);
    phazite::ui::ParameterAttachment attachment (fader);
    attachment.setParameter (phazite::getVolume (screen.context, screen.trackID (1)));
    phazite::test::TestWindow faderWindow (fader, 40, 200);

    auto shown = 0;
    const auto showMenu = std::move (fader.onContextMenu);
    REQUIRE (showMenu != nullptr); // the attachment's menu: Automate and Clear Automation
    fader.onContextMenu = [&shown] { ++shown; };

    const auto before = fader.getValue();
    const auto undoBefore = screen.song->getHistory().countChangesInOpenStep();
    const auto stepBefore = screen.describeUndo();
    phazite::test::Mouse mouse (fader);
    mouse.press ({ 20, 50 }, juce::ModifierKeys::rightButtonModifier);
    mouse.dragTo ({ 20, 150 });
    mouse.release();
    CHECK (shown == 1);
    CHECK (fader.getValue() == doctest::Approx (before));
    CHECK (screen.describeUndo() == stepBefore); // no step
    CHECK (screen.song->getHistory().countChangesInOpenStep() == undoBefore);
}

TEST_CASE ("A lane's line moves with the song as the view scrolls by whole pixels, a jump straight up its beat's column")
{
    // The owner, 2026-11-10: where a lane's line went straight up, it wobbled sideways as the playlist followed the playhead.
    // The line was worked out at pixels counted from the lane's edge, which the song moved under, rather than along the
    // song's own.
    LaneScreen screen;
    const auto point = [&screen] (double beat, float value, float curve)
    { phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (beat), value, curve }); };

    point (8.0, 0.2f, 1.0f);   // held, then a jump up at beat 12.25
    point (12.25, 0.9f, 0.3f); // bending down to beat 16
    point (16.0, 0.1f, 0.0f);
    phazite::test::dispatchPendingMessages();

    // At 54 pixels a beat, the jump's beat is half a pixel in, as scrolling continuously leaves lines.
    screen.playlist.zoom (1.5);
    screen.playlist.zoom (1.5);
    REQUIRE (screen.playlist.getView().pixelsPerBeat == 54.0);
    auto& lane = screen.lane();

    const auto paint = [&lane]
    {
        juce::Image image (juce::Image::ARGB, lane.getWidth(), lane.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        lane.paintEntireComponent (g, false);
        return image;
    };

    // The view starting a pixel later each time: the lane's picture moves a pixel left, and nothing else in it changes.
    const auto pixelsPerBeat = screen.playlist.getView().pixelsPerBeat;
    const auto firstPixel = juce::roundToInt (6.0 * pixelsPerBeat);
    std::optional<juce::Image> before;

    for (int step = 0; step < 6; ++step)
    {
        CAPTURE (step);
        screen.playlist.setViewStart (BeatPosition::fromBeats ((firstPixel + step) / pixelsPerBeat));
        const auto now = paint();

        if (before.has_value())
        {
            // Shades apart, past what a stroke's edges round to differently (a level or two) where it lies.
            const auto differ = [] (juce::Colour a, juce::Colour b)
            {
                return std::abs (a.getRed() - b.getRed()) > 8 || std::abs (a.getGreen() - b.getGreen()) > 8
                       || std::abs (a.getBlue() - b.getBlue()) > 8 || std::abs (a.getAlpha() - b.getAlpha()) > 8;
            };
            auto differing = 0;

            for (int y = 0; y < now.getHeight(); ++y)
                for (int x = 1; x + 2 < now.getWidth(); ++x)
                    if (differ (now.getPixelAt (x, y), before->getPixelAt (x + 1, y)))
                        ++differing;

            CHECK (differing == 0);
        }

        before = now;
    }

    // The jump goes straight up the column the view puts its beat in (the lane starts where the view does): halfway between
    // its values, the line's colour there, and the lane's own a few columns before it, over the value held.
    const auto jumpColumn = screen.playlist.getView().beatToColumn (BeatPosition::fromBeats (12.25));
    const auto middle = (screen.at (12.25, 0.25f).y + screen.at (12.25, 0.85f).y) / 2;
    REQUIRE (jumpColumn > 3);
    CHECK (before->getPixelAt (jumpColumn, middle) != before->getPixelAt (jumpColumn - 3, middle));
    CHECK (before->getPixelAt (jumpColumn - 3, middle) == before->getPixelAt (jumpColumn - 6, middle));
}

namespace
{
// How many pixels differ between two pictures of a component.
int countDiffering (const juce::Image& a, const juce::Image& b)
{
    auto differing = 0;

    for (int y = 0; y < std::min (a.getHeight(), b.getHeight()); ++y)
        for (int x = 0; x < std::min (a.getWidth(), b.getWidth()); ++x)
            differing += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;

    return differing;
}

// The lane as it paints now, and as it paints once the selection is told again as it is (its points selected again).
std::pair<juce::Image, juce::Image> paintAndPaintAfresh (LaneScreen& screen)
{
    auto& lane = screen.lane();
    const auto shown = lane.createComponentSnapshot (lane.getLocalBounds(), true);
    auto& selection = screen.context.getSongSelection();
    const auto selected = selection.getSelectedAutomationPoints();
    selection.selectAutomationPoints (selected.parameter, {});
    phazite::test::dispatchPendingMessages();
    selection.selectAutomationPoints (selected.parameter, selected.indices);
    phazite::test::dispatchPendingMessages();
    return { shown, lane.createComponentSnapshot (lane.getLocalBounds(), true) };
}
} // namespace

TEST_CASE ("A lane draws the points selected as the selection holds them after an Undo moves them among the curve's points")
{
    // The selection holds points by their keys, which a change of the curve (an Undo, a point added or deleted before one)
    // puts at other indices among its points without the selection changing.
    LaneScreen screen;

    for (const auto& [beat, value] : { std::pair (0.0, 0.2f), std::pair (4.0, 0.5f), std::pair (8.0, 0.8f) })
        phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (beat), value });

    phazite::test::dispatchPendingMessages();
    phazite::test::Mouse mouse (screen.lane());
    auto& selection = screen.context.getSongSelection();

    SUBCASE ("a point added before the one selected, taken back")
    {
        mouse.click (screen.at (2.0, 0.9f)); // a point there, off the line, selected
        phazite::test::dispatchPendingMessages();
        REQUIRE (screen.getBeats() == std::vector { 0.0, 2.0, 4.0, 8.0 });
        mouse.pause();
        mouse.click (screen.at (8.0, 0.8f));
        phazite::test::dispatchPendingMessages();
        REQUIRE (selection.getSelectedAutomationPoints().indices == std::vector { 3 });

        phazite::undo (*screen.song); // the point at 2 goes; the one at 8, still selected, is the third now
        phazite::test::dispatchPendingMessages();
        REQUIRE (selection.getSelectedAutomationPoints().indices == std::vector { 2 });
    }

    SUBCASE ("a point deleted before the one selected, brought back")
    {
        phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (2.0), 0.35f });
        phazite::deleteAutomationPoints (screen.context, screen.volume, { 1 });
        phazite::test::dispatchPendingMessages();
        mouse.click (screen.at (4.0, 0.5f));
        phazite::test::dispatchPendingMessages();
        REQUIRE (selection.getSelectedAutomationPoints().indices == std::vector { 1 });

        phazite::undo (*screen.song); // the point at 2 is back, before the one selected
        phazite::test::dispatchPendingMessages();
        REQUIRE (selection.getSelectedAutomationPoints().indices == std::vector { 2 });
    }

    const auto [shown, afresh] = paintAndPaintAfresh (screen);
    CHECK (countDiffering (shown, afresh) == 0);
}

TEST_CASE ("A lane draws the points a rectangle selects at once, in the frame of its drag's step")
{
    LaneScreen screen;

    for (const auto& [beat, value] : { std::pair (1.0, 0.5f), std::pair (2.0, 0.5f), std::pair (6.0, 0.5f) })
        phazite::addAutomationPoint (screen.context, screen.volume, { BeatPosition::fromBeats (beat), value });

    phazite::test::dispatchPendingMessages();
    screen.playlist.setTool (phazite::ui::Tool::select);
    phazite::test::Mouse mouse (screen.lane());
    mouse.press (screen.at (0.5, 0.9f));
    mouse.dragTo (screen.at (3.0, 0.1f)); // over the first two, no message delivered since

    auto& lane = screen.lane();
    const auto shown = lane.createComponentSnapshot (lane.getLocalBounds(), true);
    phazite::test::dispatchPendingMessages();
    CHECK (countDiffering (shown, lane.createComponentSnapshot (lane.getLocalBounds(), true)) == 0);
    mouse.release();
}
