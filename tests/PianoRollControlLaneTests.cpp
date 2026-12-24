// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's controller lane with the mouse (ui/pianoroll/PianoRollParts.h: ControlLaneView): its chooser and what it
// lists, a draw with Snap on and off, a click, a ramp, the Delete tool, Delete All, Escape, a clip deleted in the middle of a
// draw, two clips shown, and the lane each clip opens on.
#include "EditorScreens.h"
#include "TestHelpers.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TrackColours.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/Visits.h"
#include "model/commands/internal/Undo.h"
#include "ui/pianoroll/PianoRollParts.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
using phazite::ControlKind;
using phazite::ControlLane;
using phazite::test::beatAt;
using phazite::test::Mouse;
using phazite::test::PianoRollScreen;

const ControlLane pedal { ControlKind::controller, 64, 1 };
const ControlLane bend { ControlKind::pitchWheel, 0, 1 };
constexpr int top = 3; // the lane's top row that the pointer reaches: the line that sizes the lane takes those above it

using Values = std::vector<std::pair<double, int>>;

// A piano roll with its controller lane: the lane shown and found, and its values as the model has them.
struct LaneScreen : PianoRollScreen
{
    explicit LaneScreen (const ControlLane& toShow = pedal)
    {
        pianoRoll.showLane (toShow);
        lane = phazite::test::findComponentWithTitle (pianoRoll, "Controller lane");
        REQUIRE (lane != nullptr);
        REQUIRE (lane->isShowing());
        CHECK_FALSE (velocity->isShowing());
    }

    void add (double beat, int value, const ControlLane& of = pedal)
    {
        phazite::addControl (getSong(), clip, beatAt (beat), of.kind, of.number, value, of.channel);
        phazite::test::dispatchPendingMessages();
    }

    Values valuesOf (phazite::ClipID of, const ControlLane& laneOf = pedal) const
    {
        Values values;

        for (const auto& point : phazite::getControlValues (context, { of }, laneOf))
            values.emplace_back (point.beat.inBeats(), point.value);

        return values;
    }

    Values values() const { return valuesOf (clip); }

    // Where a value is drawn in the lane, by its height.
    int yFor (int value, int highest = 127) const
    {
        return juce::roundToInt (3.0f + ((float) lane->getHeight() - 5.0f) * (1.0f - (float) value / (float) highest));
    }

    juce::Point<int> at (double beat, int value) const { return { xOf (beat), yFor (value) }; }

    // The lane's chooser, which a screen reader reads as the lane it shows.
    juce::TextButton& chooser() const
    {
        const auto shown = pianoRoll.getLaneShown();
        auto* button = dynamic_cast<juce::TextButton*> (
            phazite::test::findComponentWithTitle (const_cast<phazite::ui::PianoRoll&> (pianoRoll),
                                                   "Lane: " + (shown.has_value() ? shown->getName() : juce::String ("Velocity"))));
        REQUIRE (button != nullptr);
        return *button;
    }

    // The menu's items, in order, as their texts (a section's header too), without the submenus' items.
    std::vector<juce::String> menuTexts()
    {
        std::vector<juce::String> texts;

        for (juce::PopupMenu::MenuItemIterator it (pianoRoll.getLaneMenu()); it.next();)
            if (! it.getItem().isSeparator)
                texts.push_back (it.getItem().text);

        return texts;
    }

    juce::Component* lane = nullptr;
};

bool isSpacedAtLeastAGap (const Values& values)
{
    for (size_t i = 1; i < values.size(); ++i)
        if (values[i].first - values[i - 1].first < phazite::getShortestControlGap().inBeats() - 1.0e-9)
            return false;

    return true;
}

// The changes of the song its listeners hear: each of its clips' values (model/base/internal/SongValues.h), as the speed
// gates count them; and how many controllers' values each change of the values took away or brought, clip by clip.
struct Heard : phazite::ValueArea<phazite::NotesByClip>::Listener
{
    explicit Heard (phazite::Song& song)
        : values (*song.getValues())
    {
        values.notes.addListener (this);
    }

    ~Heard() override { values.notes.removeListener (this); }

    void valueAreaChanged (const phazite::NotesByClip& before, const phazite::NotesByClip& after) override
    {
        ++changes;

        using Key = std::tuple<int, int, double, int, int>;
        const auto count = [] (const phazite::ClipNotes* clip)
        {
            std::map<Key, int> held;

            if (clip != nullptr)
                for (const auto& control : clip->controls)
                    ++held[{ (int) control.kind, control.number, control.beat, control.value, control.channel }];

            return held;
        };

        for (const auto& [id, value] : after.clips)
        {
            if (const auto* old = before.find (phazite::ClipID::fromRaw (id)); old != nullptr && old->isSameAs (value))
                continue;

            auto gone = count (before.find (phazite::ClipID::fromRaw (id)));

            for (const auto& [key, number] : count (&value))
                gone[key] -= number;

            for (const auto& [key, number] : gone)
                valuesChanged += std::abs (number);
        }
    }

    phazite::SongValues& values;
    int changes = 0, valuesChanged = 0;
};

// A long take's 100,000 values in a clip on the second track, 800 beats long: the bend and the mod wheel by turns, 1/128 of a
// beat apart, as a take appends them; shown, on the bend's lane, all of it in view.
phazite::ClipID addLongTake (LaneScreen& screen)
{
    const auto take = phazite::insertMidiClip (screen.getSong(), screen.tracks[1], { beatAt (0.0), beatAt (800.0) }, nullptr);
    std::vector<phazite::ControlValue> many;

    for (int i = 0; i < 100000; ++i)
        many.push_back ({ beatAt (i / 128.0), i % 2 == 0 ? ControlKind::pitchWheel : ControlKind::controller, 1, (i * 37) % 128, 1 });

    phazite::addControls (screen.getSong(), take, many);
    screen.pianoRoll.showClip (take);
    screen.pianoRoll.showLane (bend);
    screen.pianoRoll.zoomTo ({ beatAt (0.0), beatAt (800.0) });
    phazite::test::dispatchPendingMessages();
    screen.getSong().getHistory().clear();
    return take;
}
} // namespace

TEST_CASE ("The lane's chooser lists what the clips hold first, marks what the lane doesn't show, and shows the lane chosen")
{
    PianoRollScreen screen;
    phazite::addControl (screen.getSong(), screen.clip, beatAt (1.0), ControlKind::controller, 64, 127, 1);
    phazite::addControl (screen.getSong(), screen.clip, beatAt (3.0), ControlKind::controller, 64, 0, 1);
    phazite::addControl (screen.getSong(), screen.clip, beatAt (2.0), ControlKind::pitchWheel, 0, 12000, 2);
    phazite::test::dispatchPendingMessages();

    // On the velocities, the chooser says what else the clips hold: it plays. A screen reader reads it as the lane shown, and
    // a click on it leaves the keys with the piano roll, as one on the row's settings does.
    auto* chooser = dynamic_cast<juce::TextButton*> (phazite::test::findComponentWithTitle (screen.pianoRoll, "Lane: Velocity"));
    REQUIRE (chooser != nullptr);
    CHECK (chooser->isShowing());
    CHECK_FALSE (chooser->getMouseClickGrabsKeyboardFocus());
    CHECK (chooser->getButtonText() == "Velocity");
    CHECK (chooser->getTooltip() == "Velocity\nThese clips also hold Sustain Pedal (CC 64) and Pitch Bend, Channel 2");
    CHECK_FALSE (screen.pianoRoll.getLaneShown().has_value());

    // Its menu: the velocities, what the clips hold, then the usual lanes they don't (the pedal is among the first already),
    // and last, folding the lane.
    auto menu = screen.pianoRoll.getLaneMenu();
    std::vector<juce::String> texts;

    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (! it.getItem().isSeparator && it.getItem().subMenu == nullptr)
            texts.push_back (it.getItem().text);

    const std::vector<juce::String> expected { "Velocity",    "In these clips",   "Sustain Pedal (CC 64)", "Pitch Bend, Channel 2",
                                               "Pitch Bend",  "Mod Wheel (CC 1)", "Expression (CC 11)",    "Volume (CC 7)",
                                               "Pan (CC 10)", "Channel Pressure", "Program Change",        "Fold the Lane" };
    CHECK (texts == expected);
    CHECK (phazite::test::findMenuItem (menu, { "Velocity" })->isTicked);
    REQUIRE (phazite::test::findMenuItem (menu, { "Channel", "Channel 2" }) != nullptr);
    CHECK_FALSE (phazite::test::findMenuItem (menu, { "Channel", "Channel 2" })->isEnabled); // not for the velocities

    // The pedal chosen: its lane shows in the velocities' place, and the chooser marks the bend still.
    REQUIRE (phazite::test::runMenuItem (menu, { "Sustain Pedal (CC 64)" }));
    CHECK (screen.pianoRoll.getLaneShown() == pedal);
    CHECK (chooser->getButtonText() == "Sustain Pedal (CC 64)");
    CHECK (chooser->getTitle() == "Lane: Sustain Pedal (CC 64)");
    CHECK (chooser->getTooltip() == "Sustain Pedal (CC 64)\nThese clips also hold Pitch Bend, Channel 2");
    auto* lane = phazite::test::findComponentWithTitle (screen.pianoRoll, "Controller lane");
    REQUIRE (lane != nullptr);
    CHECK (lane->isShowing());
    CHECK_FALSE (screen.velocity->isShowing());

    // The same kind on another channel, another controller on that channel, and back to the velocities.
    menu = screen.pianoRoll.getLaneMenu();
    CHECK (phazite::test::findMenuItem (menu, { "Sustain Pedal (CC 64)" })->isTicked);
    CHECK (phazite::test::findMenuItem (menu, { "Channel", "Channel 1" })->isTicked);
    REQUIRE (phazite::test::runMenuItem (menu, { "Channel", "Channel 2" }));
    CHECK (screen.pianoRoll.getLaneShown() == ControlLane { ControlKind::controller, 64, 2 });
    CHECK (chooser->getButtonText() == "Sustain Pedal (CC 64), Channel 2");
    REQUIRE (phazite::test::runMenuItem (screen.pianoRoll.getLaneMenu(), { "Other Controller", "Brightness (CC 74), Channel 2" }));
    CHECK (screen.pianoRoll.getLaneShown() == ControlLane { ControlKind::controller, 74, 2 });
    REQUIRE (phazite::test::runMenuItem (screen.pianoRoll.getLaneMenu(), { "Velocity" }));
    CHECK_FALSE (screen.pianoRoll.getLaneShown().has_value());
    CHECK (screen.velocity->isShowing());
    CHECK_FALSE (lane->isShowing());

    // Folded (by Fold the Lane, the command its menu's last item runs), the row shows the chooser still, and the menu ticks
    // Fold the Lane; a lane chosen there opens it, the one shown too, as it is chosen to be seen.
    CHECK_FALSE (phazite::test::findMenuItem (menu, { "Fold the Lane" })->isTicked);
    REQUIRE (screen.commands.invoke ("pianoRoll.foldLane"));
    CHECK (screen.pianoRoll.isVelocityLaneFolded());
    CHECK (chooser->isShowing());
    CHECK_FALSE (screen.velocity->isShowing());
    menu = screen.pianoRoll.getLaneMenu();
    CHECK (phazite::test::findMenuItem (menu, { "Fold the Lane" })->isTicked);

    REQUIRE (phazite::test::runMenuItem (menu, { "Velocity" }));
    CHECK_FALSE (screen.pianoRoll.isVelocityLaneFolded());
    CHECK (screen.velocity->isShowing());

    screen.pianoRoll.setVelocityLane (screen.pianoRoll.getVelocityLaneHeight(), true);
    REQUIRE (phazite::test::runMenuItem (screen.pianoRoll.getLaneMenu(), { "Sustain Pedal (CC 64)" }));
    CHECK_FALSE (screen.pianoRoll.isVelocityLaneFolded());
    CHECK (lane->isShowing());
}

TEST_CASE ("A drag in a controller lane draws a value at each step of the grid, with Alt at each pixel, and a click sets one")
{
    LaneScreen screen;
    phazite::test::UndoCheck undo (screen.getSong());
    Mouse mouse (*screen.lane);

    // From near the top (the lane's top pixels are the line that sizes it), halfway through beat 1, down to the foot halfway through beat 4: a value at each beat passed, the first
    // where the press was, each lower.
    undo.check ("a draw on the grid",
                [&]
                {
                    mouse.press (screen.at (1.5, 120));
                    mouse.dragTo (screen.at (4.5, 0));
                    mouse.release();
                    mouse.pause();
                });
    CHECK (screen.describeUndo() == "Undo Draw Sustain Pedal");
    auto values = screen.values();
    REQUIRE (values.size() == 4);

    for (size_t i = 0; i < values.size(); ++i)
        CHECK (values[i].first == doctest::Approx (1.0 + (double) i));

    CHECK (values[0].second == doctest::Approx (120).epsilon (0.02));
    CHECK (std::is_sorted (values.begin(), values.end(), [] (const auto& a, const auto& b) { return a.second > b.second; }));
    CHECK (values.back().second < 40);

    // With Alt, off the grid: a value at each pixel passed (no closer than a 64th of a beat), rising.
    undo.check ("a draw off the grid",
                [&]
                {
                    mouse.press (screen.at (5.0, 30).translated (2, 0), juce::ModifierKeys::altModifier);
                    mouse.dragTo (screen.at (6.0, 110));
                    mouse.release();
                    mouse.pause();
                });
    values = screen.values();
    const auto offGrid =
        std::count_if (values.begin(), values.end(), [] (const auto& value) { return value.first > 5.0 && value.first < 6.1; });
    CHECK (offGrid > 8);
    CHECK (isSpacedAtLeastAGap (values));

    // A click: one value, in place of those in its step of the grid.
    undo.check ("a click", [&] { mouse.click (screen.at (5.5, 64)); });
    values = screen.values();
    CHECK (std::count_if (values.begin(), values.end(), [] (const auto& value) { return value.first >= 5.0 && value.first < 6.0; }) == 1);
    CHECK (std::find (values.begin(), values.end(), std::pair { 5.0, 64 }) != values.end());
    undo.walkBackAndForth();
}

TEST_CASE ("A right drag in a controller lane draws a straight ramp as the button comes up, and Escape takes a ramp or a draw back")
{
    LaneScreen screen;
    phazite::test::UndoCheck undo (screen.getSong());
    Mouse mouse (*screen.lane);

    // Shown while it is dragged, put in place as the button comes up: from the foot at beat 1 to the top at beat 3.
    undo.check ("a ramp",
                [&]
                {
                    mouse.press (screen.at (1.0, 0), juce::ModifierKeys::rightButtonModifier);
                    mouse.dragTo (screen.at (3.0, 127));
                    CHECK (screen.values().empty());
                    mouse.release();
                    mouse.pause();
                });
    CHECK (screen.describeUndo() == "Undo Draw Sustain Pedal");
    const auto ramp = screen.values();
    REQUIRE (ramp.size() > 60);
    CHECK (ramp.size() <= 129);
    CHECK (ramp.front() == std::pair { 1.0, 0 });
    CHECK (ramp.back().first == doctest::Approx (3.0));
    CHECK (ramp.back().second == 127);
    CHECK (isSpacedAtLeastAGap (ramp));

    // Escape in the middle of another ramp, and of a draw: as they were, nothing to undo or redo of them, and the mouse does
    // nothing more until it goes up.
    const auto escape = juce::KeyPress (juce::KeyPress::escapeKey);

    for (const auto right : { true, false })
    {
        CAPTURE (right);
        mouse.press (screen.at (2.0, 100), right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys());
        mouse.dragTo (screen.at (6.0, 10));
        CHECK (screen.pianoRoll.keyPressed (escape));
        mouse.dragTo (screen.at (7.0, 50));
        mouse.release();
        mouse.pause();
        CHECK (screen.values() == ramp);
        CHECK (screen.describeUndo() == "Undo Draw Sustain Pedal");
        CHECK_FALSE (screen.getSong().getHistory().canRedo());
    }

    undo.walkBackAndForth();
}

TEST_CASE ("The Delete tool's drag deletes a controller's values it passes over, and Delete All every one the clips shown play")
{
    LaneScreen screen;

    for (const auto& [beat, value] : { std::pair { 1.0, 10 }, std::pair { 2.0, 20 }, std::pair { 3.0, 30 }, std::pair { 5.0, 50 } })
        screen.add (beat, value);

    screen.add (2.5, 99, { ControlKind::controller, 64, 2 }); // another channel's
    screen.getSong().getHistory().clear();
    phazite::test::UndoCheck undo (screen.getSong());
    Mouse mouse (*screen.lane);
    screen.pianoRoll.setTool (phazite::ui::Tool::erase);

    undo.check ("a delete across beats 1 to 3",
                [&]
                {
                    mouse.press (screen.at (1.5, 64));
                    mouse.dragTo (screen.at (3.5, 64));
                    mouse.release();
                    mouse.pause();
                });
    CHECK (screen.describeUndo() == "Undo Delete Sustain Pedal");
    CHECK (screen.values() == Values { { 5.0, 50 } });
    CHECK (screen.valuesOf (screen.clip, { ControlKind::controller, 64, 2 }) == Values { { 2.5, 99 } });

    // Delete All, from the chooser's menu, as one step; then there is nothing to delete.
    undo.check ("Delete All",
                [&] { REQUIRE (phazite::test::runMenuItem (screen.pianoRoll.getLaneMenu(), { "Delete All Sustain Pedal Values" })); });
    CHECK (screen.describeUndo() == "Undo Delete Sustain Pedal");
    CHECK (screen.values().empty());
    CHECK_FALSE (phazite::test::findMenuItem (screen.pianoRoll.getLaneMenu(), { "Delete All Sustain Pedal Values" })->isEnabled);
    undo.walkBackAndForth();
}

TEST_CASE ("A draw across two clips shown puts each value in the clip that plays there, and nothing where no clip plays")
{
    LaneScreen screen;
    const auto second = phazite::insertMidiClip (screen.getSong(), screen.tracks[0], { beatAt (10.0), beatAt (12.0) }, nullptr);
    REQUIRE (second.isValid());
    screen.pianoRoll.showClips ({ screen.clip, second });
    screen.pianoRoll.showLane (pedal);
    screen.pianoRoll.zoomTo ({ beatAt (0.0), beatAt (14.0) });
    screen.getSong().getHistory().clear();
    phazite::test::UndoCheck undo (screen.getSong());
    Mouse mouse (*screen.lane);

    // Where no clip plays, the hint says so.
    mouse.moveTo (screen.at (9.0, 64));
    CHECK (screen.lane->getDescription() == "No clip plays here: values are drawn only where a clip plays");

    undo.check ("a draw across two clips",
                [&]
                {
                    mouse.press (screen.at (6.5, 120));
                    mouse.dragTo (screen.at (11.5, 20));
                    mouse.release();
                    mouse.pause();
                });
    const auto first = screen.values(), then = screen.valuesOf (second);
    REQUIRE (first.size() == 2);
    REQUIRE (then.size() == 2);
    CHECK (first[0].first == doctest::Approx (6.0));
    CHECK (first[1].first == doctest::Approx (7.0));
    CHECK (then[0].first == doctest::Approx (10.0));
    CHECK (then[1].first == doctest::Approx (11.0));
    CHECK (then[1].second < first[0].second);
    CHECK (phazite::getClipRange (screen.getSong(), screen.clip) == phazite::BeatRange (beatAt (0.0), beatAt (8.0))); // no clip grew
    undo.walkBackAndForth();
}

TEST_CASE ("A clip deleted by another edit in the middle of a draw in its lane: the draw goes on and ends, one step")
{
    LaneScreen screen;
    screen.add (2.0, 40);
    screen.getSong().getHistory().clear();
    phazite::test::UndoCheck undo (screen.getSong());
    Mouse mouse (*screen.lane);

    undo.check ("a draw whose clip goes",
                [&]
                {
                    mouse.press (screen.at (1.5, 100));
                    mouse.dragTo (screen.at (3.5, 60));
                    phazite::deleteClips (screen.context, { screen.clip }, false);
                    phazite::test::deliverChanges();
                    mouse.dragTo (screen.at (6.5, 10));
                    mouse.release();
                    mouse.pause();
                });
    phazite::test::deliverChanges();

    CHECK (phazite::getClips (screen.context, screen.tracks[0]).empty());
    CHECK (screen.pianoRoll.getClips().empty());
    undo.walkBackAndForth();
}

TEST_CASE ("The hint bar says what a drag in a controller lane would draw, and where; a clip shown again opens on its lane")
{
    LaneScreen screen;
    Mouse mouse (*screen.lane);
    mouse.moveTo (screen.at (1.5, 64));
    CHECK (screen.lane->getDescription().startsWith ("Sustain Pedal 6"));
    CHECK (screen.lane->getDescription().endsWith (" at 1.2.1: drag to draw, right-drag for a straight ramp"));

    screen.pianoRoll.showLane (bend);
    mouse.moveTo (screen.at (1.5, 0));
    CHECK (screen.lane->getDescription().startsWith ("Pitch Bend -100% at 1.2.1"));
    screen.pianoRoll.showLane (ControlLane { ControlKind::programChange, 0, 1 });
    mouse.moveTo (screen.at (1.5, 64).translated (0, -1));
    CHECK (screen.lane->getDescription().startsWith ("Program "));
    CHECK (screen.lane->getDescription().contains (" at 1.2.1"));
    screen.pianoRoll.showLane (ControlLane { ControlKind::aftertouch, 0, 1 });
    mouse.moveTo (screen.at (1.5, 64));
    CHECK (screen.lane->getDescription().startsWith ("A note's pressure can't be drawn yet"));

    // A note's pressure isn't drawn: a drag changes nothing.
    phazite::addControl (screen.getSong(), screen.clip, beatAt (3.0), ControlKind::aftertouch, 60, 70, 1);
    screen.getSong().getHistory().clear();
    mouse.press (screen.at (2.5, 10));
    mouse.dragTo (screen.at (4.5, 10));
    mouse.release();
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
    CHECK (screen.valuesOf (screen.clip, { ControlKind::aftertouch, 0, 1 }) == Values { { 3.0, 70 } });

    // Left on the pedal, the clip opens on it again; another clip, never shown, on the velocities; an alias on its link's.
    screen.pianoRoll.showLane (pedal);
    const auto other = phazite::insertMidiClip (screen.getSong(), screen.tracks[1], { beatAt (0.0), beatAt (4.0) }, nullptr);
    screen.selection().selectOnly (other);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.pianoRoll.getLaneShown().has_value());

    screen.selection().selectOnly (screen.clip);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.pianoRoll.getLaneShown() == pedal);

    const auto alias = phazite::copyClips (screen.context, { screen.clip }, true).front();
    phazite::moveClip (screen.context, alias, beatAt (16.0), screen.tracks[0]);
    screen.selection().selectOnly (other);
    phazite::test::dispatchPendingMessages();
    screen.selection().selectOnly (alias);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.pianoRoll.getClips() == std::vector { alias });
    CHECK (screen.pianoRoll.getLaneShown() == pedal);
}

TEST_CASE ("A controller lane reads a long take's 100,000 values once for each change of the song, not at each paint")
{
    // A long take's bend: a value at each 64th of a beat for over 1,500 beats.
    LaneScreen screen;
    const auto take = phazite::insertMidiClip (screen.getSong(), screen.tracks[1], { beatAt (0.0), beatAt (1600.0) }, nullptr);
    std::vector<phazite::ControlValue> many;

    for (int i = 0; i < 100000; ++i)
        many.push_back ({ beatAt (i / 64.0), ControlKind::pitchWheel, 0, (i * 37) % 16384, 1 });

    phazite::addControls (screen.getSong(), take, many);
    screen.pianoRoll.showClip (take);
    screen.pianoRoll.showLane (bend);
    screen.pianoRoll.zoomTo ({ beatAt (1000.0), beatAt (1008.0) });
    phazite::test::dispatchPendingMessages();

    // Painted again, it reads nothing from the song, which didn't change: what it draws was read once for it.
    const auto first = screen.lane->createComponentSnapshot (screen.lane->getLocalBounds());
    const auto before = phazite::countElementsVisited();
    const auto again = screen.lane->createComponentSnapshot (screen.lane->getLocalBounds());
    CHECK (phazite::countElementsVisited() == before);
    CHECK (first.getWidth() == again.getWidth());
}

TEST_CASE ("A step of a draw in a controller lane changes only the cells it drew another value in, and a still pointer nothing")
{
    LaneScreen screen;
    Mouse mouse (*screen.lane);
    auto& history = screen.getSong().getHistory();
    Heard heard (screen.getSong());

    // Off the grid (Alt), a cell is a pixel wide, or 1/64 of a beat where a pixel is less. Out to the right in steps of 4
    // pixels, the value going up and down, and back to the left on another line: at each report, the cells it passed, each
    // removed and added at most, and the cell after them; never what the drag passed before.
    const auto cellPixels = std::max (1.0, phazite::getShortestControlGap().inBeats() * screen.pianoRoll.getView().pixelsPerBeat);
    const auto mostChanges = 2 * ((int) std::ceil (4.0 / cellPixels) + 3);
    const auto start = screen.at (1.0, 40);
    mouse.press (start, juce::ModifierKeys::altModifier);
    std::vector<int> heardAtEach;

    const auto report = [&] (juce::Point<int> to)
    {
        const auto before = heard.valuesChanged;
        mouse.dragTo (to);
        heardAtEach.push_back (heard.valuesChanged - before);
        CHECK (heard.valuesChanged - before <= mostChanges);
    };

    for (int i = 1; i <= 60; ++i)
        report ({ start.x + i * 4, screen.yFor (40 + (i * 23) % 80) });

    for (int i = 59; i >= 0; --i)
        report ({ start.x + i * 4, screen.yFor (100 - (i * 17) % 70) });

    CAPTURE (mostChanges);
    CHECK (*std::max_element (heardAtEach.begin(), heardAtEach.end()) > 0);

    // The pointer still, where the last report left it: no change of the song, and nothing in the drag's step.
    const auto changes = heard.changes;
    const auto actions = history.countChangesInOpenStep();
    mouse.dragTo ({ start.x, screen.yFor (100) });
    CHECK (heard.changes == changes);
    CHECK (history.countChangesInOpenStep() == actions);
    mouse.release();
    mouse.pause();
    CHECK (isSpacedAtLeastAGap (screen.values()));
    CHECK (screen.describeUndo() == "Undo Draw Sustain Pedal");

    // On the grid, a pixel along within one step of it, at the same height: the same cell and value, so nothing.
    history.clear();
    mouse.press (screen.at (5.5, 90));
    const auto afterPress = heard.changes;
    mouse.dragTo (screen.at (5.5, 90).translated (1, 0));
    CHECK (heard.changes == afterPress);
    mouse.release();
    mouse.pause();
}

TEST_CASE ("A draw in a controller lane keeps its cells' length when the view zooms in the middle of it")
{
    LaneScreen screen;
    Mouse mouse (*screen.lane);

    // On a grid that follows the zoom: its step as the draw begins, at this zoom.
    auto grid = screen.pianoRoll.getGrid();
    grid.adaptive = true;
    screen.pianoRoll.setGrid (grid);
    const auto stepAtPress = screen.pianoRoll.getGridStepAt ({}).inBeats();
    mouse.press (screen.at (1.0, 100));

    // Zoomed in, the grid's step is shorter; the draw goes on in the cells it began with.
    screen.pianoRoll.zoomTo ({ beatAt (0.0), beatAt (4.0) });
    REQUIRE (screen.pianoRoll.getGridStepAt ({}).inBeats() < stepAtPress);
    mouse.dragTo (screen.at (3.9, 20));
    mouse.release();
    mouse.pause();
    REQUIRE (screen.values().size() > 1);

    for (const auto& [beat, value] : screen.values())
    {
        CAPTURE (beat);
        CHECK (std::abs (beat / stepAtPress - std::round (beat / stepAtPress)) < 1.0e-6);
    }
}

TEST_CASE ("The pitch bend is drawn back to none on its middle line, whose row gives its middle at an even and an odd height")
{
    for (const auto odd : { false, true })
    {
        CAPTURE (odd);
        LaneScreen screen (bend);

        for (int height = 80; height < 84 && (screen.lane->getHeight() % 2 == 1) != odd; ++height)
            screen.pianoRoll.setVelocityLane (height, false);

        const auto height = screen.lane->getHeight();
        REQUIRE ((height % 2 == 1) == odd);
        Mouse mouse (*screen.lane);

        // The middle line, the bend's rest, on a whole row: drawn there, sharp, the rows beside it as the lane's ground.
        const auto middle = juce::roundToInt (3.0f + ((float) height - 5.0f) * (1.0f - 8192.0f / 16383.0f));
        const auto image = screen.lane->createComponentSnapshot (screen.lane->getLocalBounds());
        const auto x = screen.xOf (1.3);
        CHECK (image.getPixelAt (x, middle) != image.getPixelAt (x, middle - 3));
        CHECK (image.getPixelAt (x, middle - 1) == image.getPixelAt (x, middle - 3));
        CHECK (image.getPixelAt (x, middle + 1) == image.getPixelAt (x, middle + 3));

        // A draw along it: none, 8192, held (the cells after leave it out as a repeat).
        mouse.press ({ screen.xOf (1.25), middle });
        mouse.dragTo ({ screen.xOf (3.75), middle });
        mouse.release();
        mouse.pause();
        CHECK (screen.valuesOf (screen.clip, bend) == Values { { 1.0, 8192 } });

        // A ramp from the top down to the middle line ends on none; the top row and the foot row give the bend's ends.
        mouse.press ({ screen.xOf (4.0), top }, juce::ModifierKeys::rightButtonModifier);
        mouse.dragTo ({ screen.xOf (5.0), middle });
        mouse.release();
        mouse.pause();
        auto values = screen.valuesOf (screen.clip, bend);
        REQUIRE (values.size() > 2);
        CHECK (values.back() == std::pair { 5.0, 8192 });
        CHECK (std::find (values.begin(), values.end(), std::pair { 4.0, 16383 }) != values.end());

        mouse.click ({ screen.xOf (6.5), top });
        mouse.click ({ screen.xOf (7.5), height - 1 });
        values = screen.valuesOf (screen.clip, bend);
        CHECK (std::find (values.begin(), values.end(), std::pair { 6.0, 16383 }) != values.end());
        CHECK (std::find (values.begin(), values.end(), std::pair { 7.0, 0 }) != values.end());
    }

    // The other lanes rest at their foot: its row and the top row give their ends, at either height.
    for (const auto height : { 80, 81 })
    {
        CAPTURE (height);
        LaneScreen screen;
        screen.pianoRoll.setVelocityLane (height, false);
        Mouse mouse (*screen.lane);
        mouse.click ({ screen.xOf (1.5), top });
        mouse.click ({ screen.xOf (2.5), screen.lane->getHeight() - 1 });
        mouse.click ({ screen.xOf (3.5), screen.lane->getHeight() - 2 });
        CHECK (screen.values() == Values { { 1.0, 127 }, { 2.0, 0 } });
    }
}

TEST_CASE ("A click on a controller's value with that value, or a draw out and back to the values there, leaves no undo step")
{
    LaneScreen screen;
    Mouse mouse (*screen.lane);
    auto& history = screen.getSong().getHistory();

    // The values there: what clicks at two heights give, at beats 1 and 2.
    const auto rowA = screen.yFor (100), rowB = screen.yFor (30);
    mouse.click ({ screen.xOf (1.5), rowA });
    mouse.click ({ screen.xOf (2.5), rowB });
    const auto there = screen.values();
    REQUIRE (there.size() == 2);
    history.clear();
    phazite::test::UndoCheck undo (screen.getSong());

    undo.check ("a click on the value there", [&] { mouse.click ({ screen.xOf (1.5), rowA }); });
    CHECK_FALSE (history.canUndo());
    CHECK (screen.values() == there);

    // Out over beats 2 and 3 at another value, and back over them at the one there: as it was, no step.
    undo.check ("a draw out and back",
                [&]
                {
                    mouse.press ({ screen.xOf (1.5), rowA });
                    mouse.dragTo ({ screen.xOf (3.5), screen.yFor (70) });
                    CHECK (screen.values() != there);
                    mouse.dragTo ({ screen.xOf (3.5), rowB });
                    mouse.dragTo ({ screen.xOf (2.5), rowB });
                    mouse.release();
                    mouse.pause();
                });
    CHECK_FALSE (history.canUndo());
    CHECK_FALSE (history.canRedo());
    CHECK (screen.values() == there);
    CHECK (undo.getNumSteps() == 0);

    // A draw that changes something is a step still.
    undo.check ("a draw", [&] { mouse.click ({ screen.xOf (3.5), screen.yFor (70) }); });
    CHECK (history.canUndo());
    undo.walkBackAndForth();
}

TEST_CASE ("The Delete tool's drag across a long take's bend, with its mod wheel between, removes the bend as one change of the clip")
{
    LaneScreen screen;
    const auto take = addLongTake (screen);
    const ControlLane modWheel { ControlKind::controller, 1, 1 };
    const auto modWheelBefore = screen.valuesOf (take, modWheel);
    REQUIRE (screen.valuesOf (take, bend).size() == 50000);
    screen.pianoRoll.setTool (phazite::ui::Tool::erase);
    Mouse mouse (*screen.lane);
    const auto middle = screen.lane->getHeight() / 2;
    mouse.press ({ 0, middle });

    // Everything in one report: one change of the clip's value (SongValues.h), not 50,000 removals.
    Heard heard (screen.getSong());
    mouse.dragTo ({ screen.lane->getWidth() - 1, middle });
    CHECK (heard.changes <= 4);
    mouse.release();
    mouse.pause();
    CHECK (screen.valuesOf (take, bend).empty());
    CHECK (screen.valuesOf (take, modWheel) == modWheelBefore);

    phazite::undo (screen.getSong());
    CHECK (screen.valuesOf (take, bend).size() == 50000);
    CHECK (screen.valuesOf (take, modWheel) == modWheelBefore);
}

TEST_CASE ("A controller lane draws at most one step for each pixel column, however many values are in view")
{
    // A long take's bend zoomed out: dozens of values a column.
    std::vector<phazite::ControlPoint> values;

    for (int i = 0; i < 100000; ++i)
        values.push_back ({ {}, beatAt (i / 64.0), (i * 37) % 16384, 0 });

    phazite::ui::TimelineView view;
    view.pixelsPerBeat = 1000.0 / 1600.0;
    const auto steps = phazite::ui::PianoRoll::getControlSteps (values, view, { 0, 1000 }, view.beatToColumn (beatAt (1600.0)));
    CHECK (steps.size() <= 1002);
    CHECK (steps.size() > 900);

    for (size_t i = 1; i < steps.size(); ++i)
        CHECK (steps[i].left > steps[i - 1].left);

    // A column's step holds its last value, spans its lowest to its highest, and has no dot among so many.
    REQUIRE (steps.size() > 10);
    const auto& tenth = steps[10];
    CHECK (tenth.lowest < tenth.highest);
    CHECK (tenth.value >= tenth.lowest);
    CHECK (tenth.value <= tenth.highest);
    CHECK_FALSE (tenth.dot);

    // Zoomed in, values a beat apart: each its own step, from its place to the next one's, with its dot.
    view.pixelsPerBeat = 40.0;
    view.start = beatAt (10.0);
    std::vector<phazite::ControlPoint> sparse;

    for (int i = 0; i < 40; ++i)
        sparse.push_back ({ {}, beatAt (i), i * 3, 0 });

    const auto apart = phazite::ui::PianoRoll::getControlSteps (sparse, view, { 0, 400 }, view.beatToColumn (beatAt (40.0)));
    REQUIRE (apart.size() == 12); // the one that holds as the view starts, at beat 9, to the one at beat 20 (at its right edge)
    CHECK (apart[1].left == view.beatToColumn (beatAt (10.0)));
    CHECK (apart[1].right == view.beatToColumn (beatAt (11.0)));
    CHECK (apart[1].value == 30);
    CHECK (apart[1].lowest == 27);
    CHECK (apart[1].highest == 30);
    CHECK (apart[1].dot);
}

namespace
{
// How many pixels differ between two pictures of the same component.
int countDiffering (const juce::Image& a, const juce::Image& b)
{
    auto differing = 0;

    for (int y = 0; y < std::min (a.getHeight(), b.getHeight()); ++y)
        for (int x = 0; x < std::min (a.getWidth(), b.getWidth()); ++x)
            differing += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;

    return differing;
}
} // namespace

TEST_CASE ("The controller lane paints its clip's values as they are after two changes heard before a paint, the second elsewhere")
{
    // The song's changes are often told twice before the window paints (posted messages run before a paint): the lane's values
    // changed by the first are read again at the paint, whatever the second, which changed a clip not shown.
    LaneScreen screen;
    screen.add (1.0, 100);
    const auto other = phazite::insertMidiClip (screen.getSong(), screen.tracks[0], { beatAt (16.0), beatAt (24.0) }, nullptr);
    REQUIRE (other.isValid());
    phazite::test::dispatchPendingMessages();

    auto& lane = *screen.lane;
    const auto paint = [&lane] { return lane.createComponentSnapshot (lane.getLocalBounds(), true); };
    paint();

    screen.add (3.0, 20); // told
    phazite::addNote (screen.context, other, 60, beatAt (17.0), phazite::BeatDuration::fromBeats (1.0), 100);
    phazite::test::dispatchPendingMessages(); // told
    const auto painted = paint();

    // As a lane that reads them afresh paints them.
    screen.pianoRoll.showLane (std::nullopt);
    screen.pianoRoll.showLane (pedal);
    CHECK (countDiffering (painted, paint()) == 0);
}

TEST_CASE ("The lane's chooser names the lanes its clips hold as they are when a drag ends, whatever was told during it")
{
    // During a drag in the notes the chooser waits for the drag's end to read what the clips hold; what the drag's steps and
    // another change of its clip told meanwhile is read then, whatever a change of a clip not shown told after them.
    PianoRollScreen screen;
    const auto note = screen.addNote (1.0);
    const auto other = phazite::insertMidiClip (screen.getSong(), screen.tracks[0], { beatAt (16.0), beatAt (24.0) }, nullptr);
    REQUIRE (other.isValid());
    phazite::test::dispatchPendingMessages();

    const auto chooserTooltip = [&screen]
    {
        auto* chooser = dynamic_cast<juce::TextButton*> (phazite::test::findComponentWithTitle (screen.pianoRoll, "Lane: Velocity"));
        REQUIRE (chooser != nullptr);
        return chooser->getTooltip();
    };

    REQUIRE_FALSE (chooserTooltip().contains ("Mod Wheel"));

    Mouse mouse (*screen.notes);
    mouse.press (screen.middleOf (note));
    mouse.dragTo (screen.at (2.5).withY (screen.middleOf (note).y));
    phazite::test::dispatchPendingMessages();
    phazite::addControl (screen.getSong(), screen.clip, beatAt (2.0), ControlKind::controller, 1, 64, 1);
    phazite::test::dispatchPendingMessages();
    phazite::addNote (screen.context, other, 60, beatAt (17.0), phazite::BeatDuration::fromBeats (1.0), 100);
    phazite::test::dispatchPendingMessages();
    mouse.release();
    phazite::test::dispatchPendingMessages();

    CHECK (chooserTooltip().contains ("Mod Wheel (CC 1)"));
}

TEST_CASE ("The lane under the notes, the velocities' or a controller's, paints on the editor's canvas in every theme, the ground of "
           "the note grid's rows out of the key, apart from the panel's plate round it, with each clip's wash where the clip is, as "
           "the note grid draws it")
{
    // 2026-12-16: the velocity lane filled the panel's colour (in Porcelain's light mode the white of the panel round the
    // editor), with no clips and no grid lines, and read as empty panel rather than as the time line above it. 2026-12-17: on
    // the ground of the rows in the key it was the panel's plate itself, and still read as the panel.
    const auto paint = [] (juce::Component& component)
    {
        juce::Image image (juce::Image::ARGB, component.getWidth(), component.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        component.paintEntireComponent (g, false);
        return image;
    };

    for (const auto theme : phazite::ui::everyTheme)
    {
        for (const auto controller : { false, true })
        {
            CAPTURE (static_cast<int> (theme));
            CAPTURE (controller);
            PianoRollScreen screen;
            phazite::ui::LookAndFeel lookAndFeel;
            lookAndFeel.setTheme (theme);
            screen.pianoRoll.setLookAndFeel (&lookAndFeel);
            const juce::ScopeGuard noLook { [&screen] { screen.pianoRoll.setLookAndFeel (nullptr); } };

            if (controller)
                screen.pianoRoll.showLane (pedal);

            // The clip, 8 beats long, the left half of what shows.
            screen.pianoRoll.zoomTo ({ beatAt (0.0), beatAt (16.0) });
            phazite::test::dispatchPendingMessages();
            auto* lane = controller ? phazite::test::findComponentWithTitle (screen.pianoRoll, "Controller lane") : screen.velocity;
            REQUIRE (lane != nullptr);
            REQUIRE (lane->isShowing());

            const auto& p = lookAndFeel.getPalette();
            const auto grid = paint (*screen.notes);
            const auto shown = paint (*lane);
            const auto inClip = screen.xOf (1.5), outside = screen.xOf (12.5); // between the grid's lines
            const auto laneX = [lane, &screen] (int x) { return lane->getLocalPoint (screen.notes, juce::Point<int> (x, 0)).x; };
            const auto y = lane->getHeight() / 8; // above the guide lines

            // Past the clip, the canvas, the ground of the grid's rows out of the key; apart from the panel's plate, but in high
            // contrast, whose rows are all black, parted by their lines.
            CHECK (shown.getPixelAt (laneX (outside), y) == p.background);

            if (theme != phazite::ui::ThemeName::highContrast)
                CHECK (shown.getPixelAt (laneX (outside), y) != p.surface);

            // In the clip, its wash, as the grid shows it on a row out of the key.
            std::optional<int> row;

            for (int gridY = 0; gridY < grid.getHeight() && ! row.has_value(); ++gridY)
                if (grid.getPixelAt (outside, gridY) == p.background)
                    row = gridY;

            REQUIRE (row.has_value());
            CHECK (shown.getPixelAt (laneX (inClip), y) == grid.getPixelAt (inClip, *row));
            CHECK (shown.getPixelAt (laneX (inClip), y) != p.background);

            // And the second bar's line, as the grid has it.
            const auto bar = screen.pianoRoll.getView().beatToColumn (beatAt (4.0));
            CHECK (shown.getPixelAt (laneX (bar), y) == grid.getPixelAt (bar, *row));
            CHECK (shown.getPixelAt (laneX (bar), y) != shown.getPixelAt (laneX (inClip), y));

            // The clip made longer, its wash goes as far, as the grid's does; and back where it was after Undo.
            const auto grown = screen.xOf (10.5);
            const auto washedAt = [&] (int x)
            {
                const auto laneNow = paint (*lane);
                const auto gridNow = paint (*screen.notes);
                CHECK (laneNow.getPixelAt (laneX (x), y) == gridNow.getPixelAt (x, *row));
                return laneNow.getPixelAt (laneX (x), y) != p.background;
            };

            CHECK_FALSE (washedAt (grown));
            phazite::trimClipEnd (screen.context, screen.clip, beatAt (12.0));
            phazite::test::dispatchPendingMessages();
            CHECK (washedAt (grown));
            phazite::undo (screen.getSong());
            phazite::test::dispatchPendingMessages();
            CHECK_FALSE (washedAt (grown));
        }
    }
}

TEST_CASE ("The lane under the notes repaints as the grid's step changes, as the note grid does: it draws the grid's lines too")
{
    for (const auto controller : { false, true })
    {
        CAPTURE (controller);
        PianoRollScreen screen;

        if (controller)
            screen.pianoRoll.showLane (pedal);

        phazite::test::dispatchPendingMessages();
        auto* lane = controller ? phazite::test::findComponentWithTitle (screen.pianoRoll, "Controller lane") : screen.velocity;
        REQUIRE (lane != nullptr);
        screen.window.takeRepaintedArea();
        auto finer = phazite::test::getBeatGrid();
        finer.makeFiner(); // a half beat
        screen.pianoRoll.setGrid (finer);
        CHECK (screen.window.takeRepaintedArea().intersects (screen.window.getLocalArea (lane, lane->getLocalBounds())));
    }
}

TEST_CASE ("The lane's column under the keys, where its chooser is, is on the lane's ground, the editor's canvas, in every theme, "
           "parted from the lane by the keys' edge; its chooser is a list to pick from, whose name and arrow read on it")
{
    // The owner, 2026-12-17, in Porcelain's dark mode: "the velocity left area is still very close in colour to the background
    // panel". The column was the raised surface, which in Porcelain is all but the grey table between the cards; and the lane's
    // ground, the panel's plate itself, read as the panel.
    const auto paint = [] (juce::Component& component)
    {
        juce::Image image (juce::Image::ARGB, component.getWidth(), component.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        component.paintEntireComponent (g, false);
        return image;
    };

    for (const auto theme : phazite::ui::everyTheme)
    {
        for (const auto controller : { false, true })
        {
            CAPTURE (static_cast<int> (theme));
            CAPTURE (controller);
            PianoRollScreen screen;
            phazite::ui::LookAndFeel lookAndFeel;
            lookAndFeel.setTheme (theme);
            screen.pianoRoll.setLookAndFeel (&lookAndFeel);
            const juce::ScopeGuard noLook { [&screen] { screen.pianoRoll.setLookAndFeel (nullptr); } };

            if (controller)
                screen.pianoRoll.showLane (pedal);

            // From the clip's second beat, so that the playhead, at its start, is out of sight, and past its end.
            screen.pianoRoll.zoomTo ({ beatAt (1.0), beatAt (17.0) });
            phazite::test::dispatchPendingMessages();
            auto* lane = controller ? phazite::test::findComponentWithTitle (screen.pianoRoll, "Controller lane") : screen.velocity;
            REQUIRE (lane != nullptr);
            REQUIRE (lane->isShowing());

            const auto& p = lookAndFeel.getPalette();
            const auto ground = p.background; // the canvas, the ground of the grid's rows out of the key
            const auto image = paint (screen.pianoRoll);
            const auto row = screen.pianoRoll.getLocalArea (lane, lane->getLocalBounds());
            const auto y = row.getBottom() - 3; // under the chooser
            const auto outside = row.getX() + lane->getLocalPoint (screen.notes, juce::Point<int> (screen.xOf (12.5), 0)).x;

            // The column on the lane's ground, as the lane is past its clip; the keys' edge between them.
            for (const auto x : { 1, row.getX() / 2, row.getX() - 2 })
                CHECK (image.getPixelAt (x, y) == ground);

            CHECK (image.getPixelAt (outside, y) == ground);
            CHECK (image.getPixelAt (row.getX() - 1, y) == p.border);

            // Apart from the panel's plate (but in high contrast, whose canvas and plate are both black), the raised surface the
            // column was on, and in Porcelain the table between the cards.
            if (theme != phazite::ui::ThemeName::highContrast)
                CHECK (image.getPixelAt (1, y) != p.surface);

            CHECK (image.getPixelAt (1, y) != p.surfaceRaised);

            if (phazite::ui::getLook (theme) == phazite::ui::Look::porcelain)
                CHECK (image.getPixelAt (1, y) != phazite::ui::getFrameColour (phazite::ui::Look::porcelain, p));

            // The chooser, drawn as a list to pick from is (a juce::ComboBox of its size in the same look): its field the same
            // along its top and its foot and at its right end, and its arrow at its right, nearer its edge, as the column is narrow.
            auto& chooser = *dynamic_cast<juce::TextButton*> (
                phazite::test::findComponentWithTitle (screen.pianoRoll, controller ? "Lane: Sustain Pedal (CC 64)" : "Lane: Velocity"));
            juce::ComboBox list;
            list.setLookAndFeel (&lookAndFeel);
            const juce::ScopeGuard noListLook { [&list] { list.setLookAndFeel (nullptr); } };
            list.setSize (chooser.getWidth(), chooser.getHeight());
            const auto listed = paint (list);
            const auto chosen = paint (chooser);
            const auto width = chooser.getWidth(), height = chooser.getHeight();
            auto differing = 0, arrow = 0;

            for (int x = 0; x < width; ++x)
                for (const auto edgeY : { 0, 1, height - 2, height - 1 })
                    differing += chosen.getPixelAt (x, edgeY) != listed.getPixelAt (x, edgeY) ? 1 : 0;

            for (int x = width - 3; x < width; ++x)
                for (int chooserY = 0; chooserY < height; ++chooserY)
                    differing += chosen.getPixelAt (x, chooserY) != listed.getPixelAt (x, chooserY) ? 1 : 0;

            // Down the arrow's middle, its stroke on the field, past where the name may reach.
            const auto arrowX = width - phazite::ui::Space::s;
            const auto nameEnd =
                (int) std::ceil (phazite::ui::getListFieldNameArea (chooser.getLocalBounds().toFloat(), phazite::ui::Space::s).getRight());
            REQUIRE (nameEnd < arrowX - 2);

            for (int arrowY = height / 2 - 3; arrowY <= height / 2 + 3; ++arrowY)
                arrow += chosen.getPixelAt (arrowX, arrowY) != chosen.getPixelAt (nameEnd, arrowY) ? 1 : 0;

            CHECK (differing == 0);
            CHECK (arrow > 0);

            // Its name reads 4.5:1 on the column and on its field, its arrow 3:1; the mark it shows while the clips hold what
            // the lane doesn't, in the accent, 3:1 on the column.
            const auto face = screen.pianoRoll.getLocalArea (&chooser, chooser.getLocalBounds());
            const auto field = image.getPixelAt (face.getX() + 2, face.getCentreY());
            const auto name = chooser.findColour (juce::ComboBox::textColourId);
            const auto arrowInk = chooser.findColour (juce::ComboBox::arrowColourId);
            CHECK (phazite::ui::getContrastRatio (name, ground) >= 4.5);
            CHECK (phazite::ui::getContrastRatio (name, field) >= 4.5);
            CHECK (phazite::ui::getContrastRatio (arrowInk, ground) >= 3.0);
            CHECK (phazite::ui::getContrastRatio (arrowInk, field) >= 3.0);
            CHECK (phazite::ui::getContrastRatio (p.accent, ground) >= 3.0);

            // The chooser is all the column holds: round it, from the lane's top to its foot and from the column's left to the
            // keys' edge, the ground alone, so that its arrow is the only one there (2026-12-18: a fold chevron over it was a
            // second).
            auto inkOutsideChooser = 0;

            for (int x = 0; x < row.getX() - 1; ++x)
                for (int columnY = row.getY(); columnY < row.getBottom(); ++columnY)
                    if (! face.contains (x, columnY))
                        inkOutsideChooser += image.getPixelAt (x, columnY) != ground ? 1 : 0;

            CHECK (inkOutsideChooser == 0);

            // Folded, the lane's row alone, all of it on the same ground, with no edge where no lane is beside it.
            screen.pianoRoll.setVelocityLane (screen.pianoRoll.getVelocityLaneHeight(), true);
            phazite::test::dispatchPendingMessages();
            REQUIRE_FALSE (lane->isShowing());
            const auto folded = paint (screen.pianoRoll);
            const auto foldedChooser = screen.pianoRoll.getLocalArea (&chooser, chooser.getLocalBounds());
            CHECK (folded.getPixelAt (row.getX() - 1, foldedChooser.getY() - 1) == ground);
            CHECK (folded.getPixelAt (foldedChooser.getRight() + phazite::ui::Space::xs, foldedChooser.getCentreY()) == ground);
            CHECK (folded.getPixelAt (outside, foldedChooser.getCentreY()) == ground);
        }
    }
}

TEST_CASE ("The lane's chooser: on the lane's first row, across the column under the keys; folded, in the same place, as wide as its "
           "name; its name at its size, whole where it fits and cut short where not; its mark before its arrow, clear of it")
{
    // 2026-12-17: beside the fold's chevron in the column, the chooser's name was squeezed to fit beside its arrow, and its mark
    // sat at its top right on the arrow's tip. 2026-12-18: the chevron, which put the chooser on a second row, went; the lane
    // folds by its edge.
    const auto paint = [] (juce::Component& component)
    {
        juce::Image image (juce::Image::ARGB, component.getWidth(), component.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        component.paintEntireComponent (g, false);
        return image;
    };

    namespace Space = phazite::ui::Space;
    const auto small = juce::Font (juce::FontOptions (phazite::ui::TextSize::small));

    for (const auto theme : { phazite::ui::ThemeName::porcelainDark, phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::dark,
                              phazite::ui::ThemeName::slateDark })
    {
        CAPTURE (static_cast<int> (theme));
        PianoRollScreen screen;
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        screen.pianoRoll.setLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard noLook { [&screen] { screen.pianoRoll.setLookAndFeel (nullptr); } };
        phazite::test::dispatchPendingMessages();

        const auto findChooser = [&screen] (const juce::String& lane)
        {
            auto* found = dynamic_cast<juce::TextButton*> (phazite::test::findComponentWithTitle (screen.pianoRoll, "Lane: " + lane));
            REQUIRE (found != nullptr);
            return found;
        };

        // How wide its name is drawn: from its first column of ink to its last, left of a column, on its middle rows.
        const auto nameWidth = [] (const juce::Image& image, int before)
        {
            auto first = -1, last = -1;

            for (int y = image.getHeight() / 2 - 4; y <= image.getHeight() / 2 + 4; ++y)
            {
                const auto field = image.getPixelAt (2, y);

                for (int x = 2; x < before; ++x)
                {
                    if (phazite::ui::getContrastRatio (image.getPixelAt (x, y), field) > 1.3)
                    {
                        first = first < 0 ? x : std::min (first, x);
                        last = std::max (last, x);
                    }
                }
            }

            return first < 0 ? 0 : last - first + 1;
        };

        // Open: on the lane's first row, the folded row's height, across the column under the keys, left of the lane.
        auto* chooser = findChooser ("Velocity");
        const auto lane = screen.pianoRoll.getLocalArea (screen.velocity, screen.velocity->getLocalBounds());
        const auto open = screen.pianoRoll.getLocalArea (chooser, chooser->getLocalBounds());
        auto box = open;
        CHECK (box.getY() > lane.getY());
        CHECK (box.getBottom() < lane.getY() + phazite::ui::PianoRoll::foldedVelocityHeight);
        CHECK (box.getX() < Space::xs);
        CHECK (box.getRight() < lane.getX());
        CHECK (box.getWidth() >= lane.getX() - 2 * Space::xs);

        // Its name whole at its size, its arrow (8 pixels across, its middle Space::s in) to its right.
        const auto arrowLeft = chooser->getWidth() - Space::s - 4;
        const auto unmarked = paint (*chooser);
        CHECK ((float) nameWidth (unmarked, arrowLeft - 1) >= juce::GlyphArrangement::getStringWidth (small, "Velocity") - 3.0f);

        // Marked, as the clips hold a controller's values the lane doesn't show: the mark is all that changes, clear of the arrow.
        phazite::addControl (screen.getSong(), screen.clip, beatAt (1.0), ControlKind::controller, 64, 100, 1);
        phazite::test::dispatchPendingMessages();
        REQUIRE (chooser->getTooltip().contains ("Sustain Pedal (CC 64)"));
        const auto marked = paint (*chooser);
        juce::Rectangle<int> mark;

        for (int x = 0; x < chooser->getWidth(); ++x)
            for (int y = 0; y < chooser->getHeight(); ++y)
                if (marked.getPixelAt (x, y) != unmarked.getPixelAt (x, y))
                    mark = mark.isEmpty() ? juce::Rectangle<int> (x, y, 1, 1) : mark.getUnion ({ x, y, 1, 1 });

        REQUIRE_FALSE (mark.isEmpty());
        CHECK (mark.getRight() <= arrowLeft - 2);
        CHECK (mark.getWidth() <= (int) phazite::ui::ControlLaneTint::mark + 2);

        // A longer name, the pedal's: cut short in the column, at its size, not squeezed into it.
        screen.pianoRoll.showLane (pedal);
        phazite::test::dispatchPendingMessages();
        chooser = findChooser ("Sustain Pedal (CC 64)");
        const auto full = juce::GlyphArrangement::getStringWidth (small, "Sustain Pedal (CC 64)");
        const auto cut = nameWidth (paint (*chooser), arrowLeft - 1);
        CHECK (cut <= arrowLeft - Space::xs - Space::xs + 1);
        CHECK ((float) cut < full - 10.0f);

        // Folded: in the same place in the one row the lane is, as wide as its name needs, which shows whole.
        screen.pianoRoll.setVelocityLane (screen.pianoRoll.getVelocityLaneHeight(), true);
        phazite::test::dispatchPendingMessages();
        box = screen.pianoRoll.getLocalArea (chooser, chooser->getLocalBounds());
        const auto rowTop = screen.pianoRoll.getHeight() - phazite::ui::PianoRoll::foldedVelocityHeight;
        CHECK (box.getX() == open.getX());
        CHECK (box.getY() - rowTop == open.getY() - lane.getY());
        CHECK (box.getHeight() == open.getHeight());
        CHECK (box.getWidth() > open.getWidth());
        CHECK ((float) nameWidth (paint (*chooser), chooser->getWidth() - Space::s - 4 - 1) >= full - 3.0f);

        // A short name folded keeps the column's width: the box doesn't narrow as the lane folds.
        screen.pianoRoll.showLane (std::nullopt);
        phazite::test::dispatchPendingMessages();
        CHECK (screen.pianoRoll.getLocalArea (chooser, chooser->getLocalBounds()).getWidth() == open.getWidth());
    }
}

TEST_CASE ("In the light modes the lane's marks in a track's colour are its hue deepened until they read 3:1 on its clip's wash over the "
           "canvas, every colour of the eight; in the dark modes the hue itself")
{
    // 2026-12-17: in the light modes most of the eight colours read under 3:1 there, the yellow 1.3 to 1.6.
    for (const auto theme : phazite::ui::everyTheme)
    {
        CAPTURE (static_cast<int> (theme));
        const auto& p = phazite::ui::getPalette (theme);

        for (const auto& colour : phazite::getTrackColours())
        {
            CAPTURE (colour.word);
            const auto hue = phazite::ui::getTrackHue (colour.key, theme);
            const auto ground = p.background.overlaidWith (hue.withAlpha (phazite::ui::ControlLaneTint::clipWash));
            const auto ink = phazite::ui::getLaneMarkInk (p, hue);

            if (phazite::ui::isLightTheme (theme))
                CHECK (phazite::ui::getContrastRatio (ink, ground) >= 3.0);
            else
                CHECK (ink == hue);
        }
    }

    // As the lane paints it: a note's stem on a yellow track, in Porcelain's light mode.
    PianoRollScreen screen;
    phazite::ui::LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (phazite::ui::ThemeName::porcelainLight);
    screen.pianoRoll.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.pianoRoll.setLookAndFeel (nullptr); } };
    phazite::setTrackColours (screen.context, { screen.tracks[0] }, phazite::TrackColourKey::yellow);
    screen.addNote (2.0);
    screen.pianoRoll.zoomTo ({ beatAt (1.0), beatAt (9.0) }); // the playhead, at the clip's start, out of sight
    phazite::test::dispatchPendingMessages();

    const auto& p = lookAndFeel.getPalette();
    const auto ink =
        phazite::ui::getLaneMarkInk (p, phazite::ui::getTrackHue (phazite::TrackColourKey::yellow, phazite::ui::ThemeName::porcelainLight));
    REQUIRE (ink != phazite::ui::getTrackHue (phazite::TrackColourKey::yellow, phazite::ui::ThemeName::porcelainLight));
    juce::Image image (juce::Image::ARGB, screen.velocity->getWidth(), screen.velocity->getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        screen.velocity->paintEntireComponent (g, false);
    }

    const auto x = screen.velocity->getLocalPoint (screen.notes, juce::Point<int> (screen.xOf (2.0), 0)).x;
    const auto y = screen.velocity->getHeight() - 4;
    CHECK ((image.getPixelAt (x - 1, y) == ink || image.getPixelAt (x, y) == ink));
}
