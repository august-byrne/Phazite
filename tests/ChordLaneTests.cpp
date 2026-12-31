// SPDX-License-Identifier: AGPL-3.0-or-later
// The chord lane in the playlist (src/ui/playlist/ChordLane.h), its header, the Chord Progressions window
// (src/ui/shell/ProgressionsPanel.h), and the song's key in the inspector, driven as the user would: the mouse on the lane,
// and the items of the menus it shows.
#include "ButtonIntentWalk.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/ChordLaneValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongValues.h"
#include "model/chords/ChordModel.h"
#include "model/chords/Progressions.h"
#include "model/commands/internal/Undo.h"
#include "model/notes/NotesModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/Preview.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/mixer/Inspector.h"
#include "ui/playlist/ChordLane.h"
#include "ui/playlist/Playlist.h"
#include "ui/shell/ProgressionsPanel.h"

#include <algorithm>
#include <set>

namespace
{
phazite::BeatPosition beat (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

const phazite::Progression& getProgression (const char* id)
{
    const auto* progression = phazite::findProgression (id);
    INFO (id);
    REQUIRE (progression != nullptr);
    return *progression;
}

using phazite::test::runMenuItem;

// A playlist in a window, with two tracks, as the app shows it.
struct ChordScreen
{
    ChordScreen()
    {
        phazite::ensureTracks (*song, 2);
        phazite::ui::addTimelineCommands (registry, [this] { return &playlist; });
        playlist.addCommands (registry);
        setSong (context, song.get());
        phazite::test::dispatchPendingMessages();

        lane = dynamic_cast<phazite::ui::ChordLane*> (phazite::test::findComponentWithTitle (playlist, "Chords"));
        header = dynamic_cast<phazite::ui::ChordLaneHeader*> (phazite::test::findComponentWithTitle (playlist, "Chord lane"));
        sections = phazite::test::findAll<phazite::ui::SectionsStrip> (playlist).getFirst();
        REQUIRE (lane != nullptr);
        REQUIRE (header != nullptr);
        REQUIRE (sections != nullptr);
    }

    ~ChordScreen() { setSong (context, nullptr); }

    juce::String names() const
    {
        juce::StringArray all;

        for (const auto& chord : phazite::getLaneChords (context))
            all.add (chord.name);

        return all.joinIntoString (" ");
    }

    // Where a beat is in the lane, halfway down it.
    juce::Point<int> at (double beats) const
    {
        return { juce::roundToInt (playlist.getView().beatToX (beat (beats))), lane->getHeight() / 2 };
    }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::Playlist playlist { commands, context };
    phazite::test::TestWindow window { playlist, 1000, 600 };
    phazite::ui::ChordLane* lane = nullptr;
    phazite::ui::ChordLaneHeader* header = nullptr;
    phazite::ui::SectionsStrip* sections = nullptr; // whose menu the time bar's right-click shows
};
} // namespace

TEST_CASE ("The chord lane shows only while the song has chords: the time bar's menu adds the first, a bar long")
{
    // The owner, 2026-11-07: an empty lane took a row of the playlist for nothing, as no other DAW's chord track does.
    ChordScreen screen;
    CHECK_FALSE (screen.lane->isVisible());
    CHECK_FALSE (screen.header->isVisible());

    // In bar 2, from the time bar's right-click: the seven chords of C major, then the others in a submenu.
    REQUIRE (runMenuItem (screen.sections->getMenuAt (beat (5.0)), { "Add Chord Here", "F    IV" }));
    CHECK (screen.names() == juce::String ("F"));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.lane->isVisible());
    CHECK (screen.header->isVisible());
    CHECK (screen.lane->getHeight() == phazite::ui::ChordLane::preferredHeight);
    CHECK (screen.lane->getParentComponent()->getBottom() <= screen.window.getHeight()); // its window, where it shows
    CHECK (screen.lane->getDescription().startsWith ("The song's chords"));

    const auto chords = phazite::getLaneChords (screen.context);
    REQUIRE (chords.size() == 1);
    CHECK (chords[0].range.getStart() == beat (4.0));
    CHECK (chords[0].range.getEnd() == beat (8.0));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Add Chord"));

    // A click on the lane's empty space: in the bar before, up to the chord after it; and one from outside the key.
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Outside the Key", "Bb    bVII" }));
    CHECK (screen.names() == juce::String ("Bb F"));

    // Their last deleted, the lane goes again.
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Delete Chord" }));
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (5.0)), { "Delete Chord" }));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.lane->isVisible());
}

TEST_CASE ("The chord lane's chords as long as one another all show their names, or none does and their blocks show alone, with no dots")
{
    // Zoomed out over a song, the lane was a row of "..." (the review of 2026-12-21); and with those names alone that fit, a song
    // of Am7, G, Am and F would read as one of F and G.
    ChordScreen screen;
    phazite::applyProgression (screen.context, getProgression ("popAnthem"), { beat (0.0), beat (16.0) });
    phazite::test::dispatchPendingMessages();
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Am    vi" }));
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Kind", "Am7" }));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.names() == juce::String ("Am7 G Am F")); // each a bar long

    // Whether a bar's block holds a word: more than the one colour it is painted in, right of the line at its start and inside its
    // rounded edges.
    const auto saysAWord = [&screen] (int bar)
    {
        const auto& view = screen.playlist.getView();
        const auto left = view.beatToColumn (beat (4.0 * bar)) + 4, right = view.beatToColumn (beat (4.0 * bar + 4.0)) - 3;
        juce::Image image (juce::Image::ARGB, screen.lane->getWidth(), screen.lane->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        screen.lane->paintEntireComponent (g, false);
        std::set<juce::uint32> colours;

        for (int y = 5; y < screen.lane->getHeight() - 5; ++y)
            for (int x = left; x < right; ++x)
                colours.insert (image.getPixelAt (x, y).getARGB());

        return colours.size() > 1;
    };

    auto named = 0, plain = 0;
    screen.playlist.zoomAround (0.0, 2.0);

    for (int step = 0; step < 60; ++step)
    {
        const auto& view = screen.playlist.getView();
        const auto width = view.beatToColumn (beat (4.0)) - view.beatToColumn (beat (0.0));

        if (width < 10)
            break;

        CAPTURE (width);

        // The four in view, all alike.
        if (4 * width < screen.lane->getWidth())
        {
            const auto first = saysAWord (0);
            CHECK (saysAWord (1) == first);
            CHECK (saysAWord (2) == first);
            CHECK (saysAWord (3) == first);
            ++(first ? named : plain);
        }

        screen.playlist.zoomAround (0.0, 0.9);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (named > 2);
    CHECK (plain > 2);
}

TEST_CASE ("The chord lane: a chord's menu changes it, its kind and inversion, and deletes it")
{
    ChordScreen screen;
    phazite::applyProgression (screen.context, getProgression ("popAnthem"), { beat (0.0), beat (16.0) });
    phazite::test::dispatchPendingMessages();

    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Am    vi" }));
    CHECK (screen.names() == juce::String ("Am G Am F"));

    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Kind", "Am7" }));
    CHECK (screen.names() == juce::String ("Am7 G Am F"));

    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (1.0)), { "Inversion", "First Inversion: Am7/C" }));
    CHECK (screen.names() == juce::String ("Am7/C G Am F"));

    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (5.0)), { "Delete Chord" }));
    CHECK (screen.names() == juce::String ("Am7/C Am F"));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Delete Chord"));

    // The key from a chord on.
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (9.0)), { "Change Key from Here", "D", "Major" }));
    CHECK (screen.names() == juce::String ("Am7/C Bm G"));
    REQUIRE (runMenuItem (screen.lane->getMenuAt (screen.at (9.0)), { "Delete Key Change Here" }));
    CHECK (screen.names() == juce::String ("Am7/C Am F"));
}

TEST_CASE ("The chord lane: dragging a chord's right edge makes it longer, over the chord after it, as one undo step")
{
    ChordScreen screen;
    phazite::applyProgression (screen.context, getProgression ("popAnthem"), { beat (0.0), beat (16.0) });
    phazite::test::dispatchPendingMessages();

    phazite::test::Mouse mouse (*screen.lane);
    mouse.press (screen.at (4.0) - juce::Point<int> (2, 0));
    mouse.dragTo (screen.at (5.0));
    mouse.dragTo (screen.at (6.0));
    CHECK (screen.lane->getDragTarget() == beat (6.0));
    mouse.release();

    const auto chords = phazite::getLaneChords (screen.context);
    REQUIRE (chords.size() == 4);
    CHECK (chords[0].range.getEnd() == beat (6.0));
    CHECK (chords[1].range.getStart() == beat (6.0));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Change Chord Length"));
    CHECK_FALSE (screen.lane->getDragTarget().has_value());
}

TEST_CASE ("The chord lane: a chord dragged moves, over the chords there, and with Ctrl a copy of it, each one undo step")
{
    ChordScreen screen;
    phazite::applyProgression (screen.context, getProgression ("popAnthem"), { beat (0.0), beat (16.0) });
    screen.song->getHistory().clear();
    phazite::test::dispatchPendingMessages();
    const auto places = [&screen]
    {
        juce::StringArray all;

        for (const auto& chord : phazite::getLaneChords (screen.context))
            all.add (chord.name + " " + juce::String (chord.range.getStart().inBeats()) + "-"
                     + juce::String (chord.range.getEnd().inBeats()));

        return all.joinIntoString (", ");
    };
    REQUIRE (places() == juce::String ("C 0-4, G 4-8, Am 8-12, F 12-16"));
    phazite::test::Mouse mouse (*screen.lane);

    // By the grid's steps from where it was, wherever in it the press is; painted where it would be, the song as it was until
    // the mouse goes up.
    const auto shows = [&screen] (double b) // whether a chord is painted there, as beat 30, past them all, has none
    {
        const auto painted = screen.window.paintEverything (juce::SoftwareImageType());
        const auto here = screen.window.getLocalPoint (screen.lane, screen.at (b)),
                   empty = screen.window.getLocalPoint (screen.lane, screen.at (30.0));
        return painted.getPixelAt (here.x, here.y) != painted.getPixelAt (empty.x, empty.y);
    };
    CHECK_FALSE (shows (18.5));
    mouse.press (screen.at (1.0));
    mouse.dragTo (screen.at (9.0));
    mouse.dragTo (screen.at (17.2));
    CHECK (screen.lane->getDragTarget() == beat (16.0));
    CHECK (places() == juce::String ("C 0-4, G 4-8, Am 8-12, F 12-16"));
    CHECK (shows (18.5));
    CHECK_FALSE (shows (2.5));
    mouse.release();
    mouse.pause();
    CHECK (places() == juce::String ("G 4-8, Am 8-12, F 12-16, C 16-20"));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Move Chord"));
    CHECK_FALSE (screen.lane->getDragTarget().has_value());
    phazite::undo (*screen.song);
    phazite::test::dispatchPendingMessages();
    CHECK (places() == juce::String ("C 0-4, G 4-8, Am 8-12, F 12-16"));

    // Over others: the one it covers goes, and one it covers in part is cut, as the lane shows them already while it is dragged:
    // beside it, nothing changes as the mouse goes up.
    const auto paintLane = [&screen]
    {
        const auto painted = screen.window.paintEverything (juce::SoftwareImageType());
        return painted.getClippedImage (screen.window.getLocalArea (screen.lane, screen.lane->getLocalBounds()));
    };
    mouse.press (screen.at (2.0));
    mouse.dragTo (screen.at (8.0));
    const auto dragged = paintLane();
    mouse.release();
    mouse.pause();
    CHECK (places() == juce::String ("G 4-6, C 6-10, Am 10-12, F 12-16"));
    const auto dropped = paintLane();
    auto differing = 0;

    for (int x = screen.at (0.0).x; x < screen.at (20.0).x; ++x)
        if (x < screen.at (6.0).x - 3 || x > screen.at (10.0).x + 1)
            for (int y = 0; y < dropped.getHeight(); ++y)
                differing += dragged.getPixelAt (x, y) != dropped.getPixelAt (x, y) ? 1 : 0;

    CHECK (differing == 0);
    phazite::undo (*screen.song);
    phazite::test::dispatchPendingMessages();

    // A copy, with Ctrl, painted beside it; and Alt places it freely.
    mouse.press (screen.at (13.0), juce::ModifierKeys::commandModifier);
    mouse.dragTo (screen.at (21.0));
    CHECK (shows (22.5));
    CHECK (shows (14.5));
    mouse.release();
    mouse.pause();
    CHECK (places() == juce::String ("C 0-4, G 4-8, Am 8-12, F 12-16, F 20-24"));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Copy Chord"));
    mouse.press (screen.at (21.0), juce::ModifierKeys::altModifier);
    mouse.dragTo (screen.at (21.0).translated (screen.at (0.3).x - screen.at (0.0).x, 0));
    mouse.release();
    mouse.pause();
    CHECK (phazite::getLaneChords (screen.context).back().range.getStart().inBeats() == doctest::Approx (20.3).epsilon (0.01));

    // Not before the song's start; and back where it was, no step.
    mouse.press (screen.at (5.0));
    mouse.dragTo (screen.at (0.5));
    CHECK (screen.lane->getDragTarget() == beat (0.0));
    mouse.dragTo (screen.at (5.0));
    const auto steps = screen.song->getHistory().getUndoNames().size();
    mouse.release();
    mouse.pause();
    CHECK (screen.song->getHistory().getUndoNames().size() == steps);

    // Escape in the middle: nothing.
    mouse.press (screen.at (5.0));
    mouse.dragTo (screen.at (30.0));
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.release();
    mouse.pause();
    CHECK (screen.song->getHistory().getUndoNames().size() == steps);
    CHECK_FALSE (screen.lane->getDragTarget().has_value());

    // The chord gone in the middle: those where it would have gone show whole, and nothing moves.
    mouse.press (screen.at (5.0));
    mouse.dragTo (screen.at (13.0));
    phazite::deleteLaneChord (screen.context, beat (4.0));
    phazite::test::dispatchPendingMessages();
    CHECK (shows (14.5));
    const auto left = places();
    mouse.release();
    mouse.pause();
    CHECK (places() == left);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Delete Chord"));
}

TEST_CASE ("The chord lane's header: the progressions, and Delete All Chords, which takes the lane away")
{
    ChordScreen screen;
    phazite::applyProgression (screen.context, getProgression ("popAnthem"), { beat (0.0), beat (16.0) });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.header->isVisible());

    REQUIRE (runMenuItem (screen.header->getMoreMenu(), { "Delete All Chords" }));
    CHECK (screen.names().isEmpty());
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Delete All Chords"));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.lane->isVisible());
    CHECK_FALSE (screen.header->isVisible());
}

TEST_CASE ("The Chord Progressions window: browse by mood and genre, play one, and put it on the chord lane")
{
    const auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    const auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());

    {
        phazite::ui::ProgressionsPanel panel (context, *previewer);
        phazite::test::TestWindow window (panel, 640, 560);
        phazite::test::checkButtonIntents (panel, "the progressions panel");
        CHECK (panel.getShown().size() == phazite::getBuiltInProgressions().size());
        CHECK (panel.getList().getNumRowsOnScreen() > 3);

        // A mood and a genre narrow the list.
        panel.setFilter ("dark", "trap");
        CHECK (panel.getMoodBox().getText() == juce::String ("Dark"));
        CHECK (panel.getGenreBox().getText() == juce::String ("Trap"));
        REQUIRE_FALSE (panel.getShown().empty());

        for (const auto* progression : panel.getShown())
            CHECK ((progression->moods.contains ("dark") && progression->genres.contains ("trap")));

        CHECK (panel.getSelected() == panel.getShown().front());

        // A genre written with capitals keeps them in the menu.
        panel.setFilter ({}, "UK garage");
        CHECK (panel.getGenreBox().getText() == juce::String ("UK garage"));
        panel.setFilter ({}, {});

        // A row names its chords in the song's key as a list, for a screen reader.
        const auto& rows = panel.getShown();
        const auto popAnthemRow = std::ranges::find (rows, &getProgression ("popAnthem")) - rows.begin();
        REQUIRE (popAnthemRow < (std::ptrdiff_t) rows.size());
        CHECK (panel.getList().getListBoxModel()->getNameForRow ((int) popAnthemRow)
               == juce::String ("Pop anthem: C, G, Am and F. Bright and hopeful: the four chords of countless hits."));

        // With nothing selected in an empty song: once from its start.
        panel.select (&getProgression ("popAnthem"));
        CHECK (panel.getTargets()
               == std::vector<phazite::ui::ProgressionsPanel::Target> { phazite::ui::ProgressionsPanel::Target::wholeSong });
        panel.apply();
        CHECK (phazite::getLaneChords (context).size() == 4);
        CHECK (phazite::getLaneChords (context).back().range.getEnd() == beat (16.0));

        // A selected section is where it goes first.
        const auto section = phazite::insertSection (*song, phazite::BeatPosition::fromBeats (16.0),
                                                     { .name = "Verse", .length = phazite::BeatDuration::fromBeats (8.0) });
        REQUIRE (section.isValid());
        getSelection (context).selectOnly (section);
        CHECK (panel.getTargets().front() == phazite::ui::ProgressionsPanel::Target::selectedSections);
        panel.setTarget (phazite::ui::ProgressionsPanel::Target::selectedSections);
        panel.select (&getProgression ("twoDarkChords"));
        panel.getApplyButton().triggerClick();
        phazite::test::dispatchPendingMessages();

        const auto chords = phazite::getLaneChords (context);
        REQUIRE (chords.size() == 5);
        CHECK (chords[4].name == juce::String ("Am"));
        CHECK (chords[4].range.getStart() == beat (16.0));
        CHECK (chords[4].range.getEnd() == beat (24.0));

        // Play: the progression as a MIDI file in the previewer, in the key where it would go.
        panel.play();
        CHECK (previewer->getFile().getFileName() == juce::String ("Phazite chord progression.mid"));
        panel.stop();
    }

    setSong (context, nullptr);
}

TEST_CASE ("The inspector shows the song's key, which the chords follow, with nothing selected")
{
    // Until 2026-11-07 the chord lane's header showed it, but the lane shows only while the song has chords.
    const auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };

    {
        phazite::applyProgression (context, getProgression ("popAnthem"), { beat (0.0), beat (16.0) });
        phazite::ui::Inspector inspector (commands, context);
        phazite::test::TestWindow window (inspector, 320, 700);
        phazite::test::dispatchPendingMessages();
        CHECK (inspector.getShown() == juce::String ("Song"));

        auto* key = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (inspector, "Key"));
        REQUIRE (key != nullptr);
        CHECK (key->isShowing());
        CHECK (key->getButtonText() == juce::String ("C major"));

        // Its menu is the keys', as the lane's Change Key from Here shows it; the chords move with the key.
        const auto shown = phazite::getLaneKeyAt (context, {});
        REQUIRE (runMenuItem (
            phazite::ui::getKeyChoiceMenu (shown, [&context] (phazite::Key chosen) { phazite::setLaneKey (context, {}, chosen); }),
            { "D", "Major" }));
        phazite::test::dispatchPendingMessages();
        CHECK (key->getButtonText() == juce::String ("D major"));

        juce::StringArray names;

        for (const auto& chord : phazite::getLaneChords (context))
            names.add (chord.name);

        CHECK (names.joinIntoString (" ") == juce::String ("D A Bm G"));
    }

    setSong (context, nullptr);
}

TEST_CASE ("The chord lane names its chords in the key set last when a track's key is chosen again as it was")
{
    // A lane without a key of its own at the song's start (one a file holds) is in the key set last on a track, which choosing
    // a track's key sets even where the track's key doesn't change.
    ChordScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::getTrackIDs (song);
    phazite::addLaneChord (screen.context, { beat (0.0), beat (8.0) }, { 1, 0, phazite::ChordType::major, 0 });

    {
        auto lane = song.getValues()->chordLane.get();
        lane.keys = {};
        const phazite::UndoStep step (song, "Keys");
        song.getValues()->setChordLane (song, lane);
    }

    const phazite::Key aMinor { 9, phazite::Scale::minor }, cMajor { 0, phazite::Scale::major };
    phazite::chooseTrackKey (screen.context, tracks[1], aMinor);
    phazite::chooseTrackKey (screen.context, tracks[0], cMajor);
    phazite::test::dispatchPendingMessages();
    const auto namesInC = screen.names();

    const auto paint = [&screen] { return screen.lane->createComponentSnapshot (screen.lane->getLocalBounds(), true); };
    const auto inC = paint();
    phazite::chooseTrackKey (screen.context, tracks[1], aMinor); // its key again, and the one set last
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.names() != namesInC); // as the model names them

    auto differing = 0;
    const auto now = paint();

    for (int y = 0; y < now.getHeight(); ++y)
        for (int x = 0; x < now.getWidth(); ++x)
            differing += now.getPixelAt (x, y) != inC.getPixelAt (x, y) ? 1 : 0;

    CHECK (differing > 0);
}

TEST_CASE ("A chord made longer by its edge shows so in the frame the drag ends, before the playlist hears of it")
{
    ChordScreen screen;
    phazite::addLaneChord (screen.context, { beat (0.0), beat (4.0) }, { 1, 0, phazite::ChordType::major, 0 });
    phazite::test::dispatchPendingMessages();

    phazite::test::Mouse mouse (*screen.lane);
    mouse.press (screen.at (4.0).translated (-2, 0));
    mouse.dragTo (screen.at (5.0));
    mouse.dragTo (screen.at (6.0));
    mouse.release();
    REQUIRE (phazite::getLaneChords (screen.context).front().range.getEnd().inBeats() == doctest::Approx (6.0));

    const auto paint = [&screen] { return screen.lane->createComponentSnapshot (screen.lane->getLocalBounds(), true); };
    const auto shown = paint();
    phazite::test::dispatchPendingMessages();
    const auto heard = paint();
    auto differing = 0;

    for (int y = 0; y < shown.getHeight(); ++y)
        for (int x = 0; x < shown.getWidth(); ++x)
            differing += shown.getPixelAt (x, y) != heard.getPixelAt (x, y) ? 1 : 0;

    CHECK (differing == 0);
}
