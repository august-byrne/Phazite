// SPDX-License-Identifier: AGPL-3.0-or-later
// What scrolls while something is held at its edge to be dropped (the owner, 2026-12-28): the playlist, for files from
// Explorer and the browser's items (src/ui/playlist/PlaylistDrops.cpp); every other view that scrolls
// (src/ui/input/DropScroll.h); how fast (src/ui/components/EdgeHold.h); and the browser's list, which takes no drop itself.
#include "AppScreen.h"
#include "EditorScreens.h"
#include "TestTracks.h"
#include "model/modulation/ModulationModel.h"
#include "model/presets/PresetModel.h"
#include "ui/browser/Browser.h"
#include "ui/components/EdgeHold.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/input/DropScroll.h"
#include "ui/input/LibraryDrag.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/DeviceLists.h"
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/MasterStrip.h"
#include "ui/mixer/MixerView.h"
#include "ui/mixer/ModulatorSlots.h"
#include "ui/playlist/TrackHeader.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
using phazite::test::PlaylistScreen;
constexpr double frame = 1.0 / 60.0;

// How many pixels differ between two pictures of the same window.
int countChanged (const juce::Image& before, const juce::Image& after)
{
    auto changed = 0;

    for (int y = 0; y < std::min (before.getHeight(), after.getHeight()); ++y)
        for (int x = 0; x < std::min (before.getWidth(), after.getWidth()); ++x)
            changed += before.getPixelAt (x, y) != after.getPixelAt (x, y) ? 1 : 0;

    return changed;
}

// Where a playlist's rows and view are, and its frames, a sixtieth of a second apart.
struct PlaylistFrames
{
    explicit PlaylistFrames (phazite::ui::Playlist& shown)
        : playlist (shown)
    {
        auto* header = phazite::test::findAll<phazite::ui::TrackHeader> (playlist).getFirst();
        REQUIRE (header != nullptr);
        headers = header->getParentComponent();
        auto* tracks = phazite::test::findComponentWithTitle (playlist, "Tracks");
        REQUIRE (tracks != nullptr);
        lanes = tracks->getParentComponent()->getBounds();
    }

    void show (int count)
    {
        for (int i = 0; i < count; ++i)
            playlist.showDisplayFrame (seconds += frame);
    }

    // How far the rows and the view are scrolled, in pixels.
    int getRows() const { return -headers->getY(); }
    double getAlong() const { return playlist.getView().start.inBeats() * playlist.getView().pixelsPerBeat; }

    phazite::ui::Playlist& playlist;
    juce::Component* headers = nullptr;
    juce::Rectangle<int> lanes; // in the playlist
    double seconds = 100.0;
};

// A playlist of many tracks, with a sound to drop on it, as Explorer drags one over it.
struct FileScreen
{
    FileScreen()
    {
        tracks = phazite::ensureTracks (screen.getSong(), 30);
        screen.getSong().getHistory().clear();
        phazite::test::deliverChanges();
        frames.emplace (screen.playlist);
    }

    void hold (juce::Point<int> at) { target.fileDragMove ({ sound.getFullPathName() }, at.x, at.y); }

    void drop (juce::Point<int> at)
    {
        target.filesDropped ({ sound.getFullPathName() }, at.x, at.y);
        phazite::test::waitForAudioWork (screen.context);
        phazite::test::deliverChanges();
    }

    // The track under a point of the playlist, by its header beside it.
    phazite::TrackID trackAt (juce::Point<int> at)
    {
        for (auto* header : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (const auto y = screen.playlist.getLocalArea (header, header->getLocalBounds()).getVerticalRange(); y.contains (at.y))
                return header->getTrack();

        return {};
    }

    juce::Image paint() { return screen.window.paintEverything (juce::SoftwareImageType()); }

    PlaylistScreen screen;
    std::vector<phazite::TrackID> tracks;
    juce::File sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Dropped.wav"), 1.0);
    juce::FileDragAndDropTarget& target = screen.playlist;
    std::optional<PlaylistFrames> frames;
};

// The whole window, and what is dragged in it with the mouse, from a press on a part of it.
struct DragScreen
{
    DragScreen()
    {
        screen.session.openAtStartup();
        phazite::test::dispatchPendingMessages();
    }

    phazite::Song& getSong() { return *phazite::findSong (screen.session.getContext()); }
    juce::Point<int> inShell (juce::Component& c, juce::Point<int> at) { return screen.shell.getLocalPoint (&c, at); }

    phazite::DeviceType findType (const juce::String& id)
    {
        for (const auto& type : phazite::getDeviceTypes (screen.session.getContext()))
            if (type.identity.identifier == id)
                return type;

        FAIL ("no such device");
        return {};
    }

    // As a row of the browser's or a track's header is dragged, its image a window of its own.
    void start (const juce::var& description, juce::Component& from)
    {
        image.emplace();
        const auto at = inShell (from, from.getLocalBounds().getCentre());
        mouse.press (at);
        mouse.dragTo (at.translated (8, 0));
        screen.shell.startDragging (description, &from, juce::ScaledImage(), false); // a real window would need a screen:
        image->show();                                                               // this one stands for it
        REQUIRE (screen.shell.isDragAndDropActive());
    }

    void showFrames (int count)
    {
        for (int i = 0; i < count; ++i)
            screen.window.showFrame (seconds += frame);
    }

    void waitForEnd()
    {
        REQUIRE (phazite::test::runTimersUntil ([this] { return ! screen.shell.isDragAndDropActive(); })); // its image gone
        image.reset();
        phazite::test::dispatchPendingMessages();
    }

    phazite::test::AppScreen screen;
    phazite::test::Mouse mouse { screen.shell };
    std::optional<phazite::test::DraggedImageWindow> image; // while something is dragged
    double seconds = 100.0;
};
} // namespace

TEST_CASE ("A file held at the playlist's right or left edge scrolls the song under it, and goes in at the beat under the pointer then")
{
    FileScreen screen;
    auto& frames = *screen.frames;
    const auto lanes = frames.lanes;
    const juce::Point<int> atRight (lanes.getRight() - 3, lanes.getY() + 20);
    screen.hold (atRight);
    CHECK (frames.getAlong() == 0.0); // the frames scroll, not the mouse's reports
    screen.hold (atRight.translated (1, 0));
    CHECK (frames.getAlong() == 0.0);

    // Held there, slowly at first, then faster, by whole pixels.
    frames.show (6);
    CHECK (frames.getAlong() < 10.0);
    frames.show (24);
    const auto early = frames.getAlong();
    frames.show (30);
    const auto later = frames.getAlong();
    CHECK (later > 300.0);
    CHECK (later - early > 2.0 * early); // in as long
    CHECK (frames.getAlong() == doctest::Approx (std::round (frames.getAlong())));
    CHECK (frames.getRows() == 0); // not at the top's edge

    // Dropped: in the view shown now.
    const auto under = screen.screen.playlist.getView().xToBeat (atRight.x - lanes.getX()).inBeats();
    screen.drop (atRight);
    const auto clips = phazite::getClips (screen.screen.context, screen.tracks[0]);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (std::floor (under)));

    // Let go, it scrolls no more.
    const auto along = frames.getAlong();
    frames.show (30);
    CHECK (frames.getAlong() == along);

    // Back, at the left edge, to the song's start and no further.
    const juce::Point<int> atLeft (lanes.getX() + 3, lanes.getY() + 20);
    screen.hold (atLeft);
    frames.show (30);
    CHECK (frames.getAlong() < along);
    frames.show (600);
    CHECK (frames.getAlong() == 0.0);
}

TEST_CASE ("A file held at the playlist's bottom or top edge scrolls the tracks under it, and goes on the track under the pointer then")
{
    FileScreen screen;
    auto& frames = *screen.frames;
    const auto lanes = frames.lanes;
    const juce::Point<int> atBottom (lanes.getX() + 200, lanes.getBottom() - 3);
    const auto before = screen.trackAt (atBottom);
    REQUIRE (before.isValid());
    screen.hold (atBottom);
    frames.show (60);
    CHECK (frames.getRows() > 100);
    CHECK (frames.getAlong() == 0.0);

    // What shows of where it would go is what the mouse's next report shows there.
    const auto shown = screen.paint();
    screen.hold (atBottom);
    CHECK (countChanged (shown, screen.paint()) == 0);

    const auto under = screen.trackAt (atBottom);
    REQUIRE (under.isValid());
    CHECK (under != before);
    screen.drop (atBottom);
    CHECK (phazite::getClips (screen.screen.context, under).size() == 1);

    // Up again, over the time bar too, which files pass on their way out.
    for (const auto y : { lanes.getY() + 3, 5 })
    {
        CAPTURE (y);
        screen.hold (atBottom);
        frames.show (60);
        const auto down = frames.getRows();
        REQUIRE (down > 100);
        screen.hold ({ atBottom.x, y });
        frames.show (45);
        CHECK (frames.getRows() < down);
        frames.show (300);
        CHECK (frames.getRows() == 0);
    }

    // And over the track headers, where a file goes on their track.
    screen.hold ({ lanes.getX() - 20, lanes.getBottom() - 3 });
    frames.show (60);
    CHECK (frames.getRows() > 100);
    CHECK (frames.getAlong() == 0.0);

    // To the end, below the last track: there it goes on a new one.
    screen.hold (atBottom);
    frames.show (900);
    const auto end = frames.getRows();
    frames.show (30);
    CHECK (frames.getRows() == end);
    CHECK_FALSE (screen.trackAt (atBottom).isValid());
    screen.drop (atBottom);
    const auto now = phazite::getTrackIDs (screen.screen.getSong());
    REQUIRE (now.size() == screen.tracks.size() + 1);
    CHECK (phazite::getClips (screen.screen.context, now.back()).size() == 1);
}

TEST_CASE ("A file that passes over the playlist's edge on its way in scrolls next to nothing, and one over what stays put nothing")
{
    FileScreen screen;
    auto& frames = *screen.frames;
    const auto lanes = frames.lanes;

    // From below, over the bottom edge's whole zone in six frames, and to the right and back.
    for (int i = 0; i < 6; ++i)
    {
        screen.hold ({ lanes.getRight() - 60, lanes.getBottom() - 1 - i * 6 });
        frames.show (1);
    }

    CHECK (frames.getRows() <= 2);

    // Inside, away from every edge: nothing, however long.
    screen.hold (lanes.getCentre());
    frames.show (300);
    CHECK (frames.getRows() <= 2);
    CHECK (frames.getAlong() == 0.0);

    // Over the track headers, beside the lanes' left edge: nothing along the song.
    screen.screen.playlist.setViewStart (phazite::test::beatAt (40.0));
    const auto along = frames.getAlong();
    REQUIRE (along > 0.0);
    screen.hold ({ lanes.getX() - 2, lanes.getCentreY() });
    frames.show (120);
    CHECK (frames.getAlong() == along);

    // Over the pinned tracks, which stay in view: nothing; just under them, the others scroll.
    phazite::setPinned (screen.screen.getSong(), screen.tracks[0], true);
    phazite::test::deliverChanges();
    const auto pinned = phazite::ui::TrackHeight::standard;
    screen.hold ({ lanes.getCentreX(), lanes.getBottom() - 3 });
    frames.show (60);
    const auto down = frames.getRows();
    REQUIRE (down > 100);

    for (const auto y : { 3, pinned - 3 })
    {
        screen.hold ({ lanes.getCentreX(), lanes.getY() + y });
        frames.show (120);
        CHECK (frames.getRows() == down);
    }

    screen.hold ({ lanes.getCentreX(), lanes.getY() + pinned + 3 });
    frames.show (120);
    CHECK (frames.getRows() < down);
}

TEST_CASE ("A file held at the playlist's edge that leaves, or another project opening under it, ends the scrolling")
{
    FileScreen screen;
    auto& frames = *screen.frames;
    const auto lanes = frames.lanes;
    const auto before = screen.paint();
    const juce::Point<int> atBottom (lanes.getCentreX(), lanes.getBottom() - 3);

    SUBCASE ("It leaves")
    {
        screen.hold (atBottom);
        frames.show (30);
        REQUIRE (frames.getRows() > 0);
        screen.target.fileDragExit ({ screen.sound.getFullPathName() });
        const auto rows = frames.getRows();
        frames.show (60);
        CHECK (frames.getRows() == rows);
    }

    SUBCASE ("It is dropped while a window blocks this one, which refuses it: JUCE tells nothing of that")
    {
        auto* peer = screen.screen.window.getPeer();
        REQUIRE (peer != nullptr);
        juce::ComponentPeer::DragInfo info;
        info.files.add (screen.sound.getFullPathName());
        info.position = screen.screen.window.getLocalPoint (&screen.screen.playlist, atBottom);
        peer->handleDragMove (info);
        frames.show (30);
        const auto rows = frames.getRows();
        REQUIRE (rows > 0);

        juce::Component card;
        screen.screen.window.addAndMakeVisible (card);
        card.enterModalState (false);
        frames.show (30);
        CHECK (frames.getRows() == rows);
        peer->handleDragDrop (info);
        phazite::test::dispatchPendingMessages();
        card.exitModalState (0);
        phazite::test::dispatchPendingMessages();
        const auto shown = screen.paint();
        frames.show (60);
        CHECK (frames.getRows() == rows);
        screen.target.fileDragExit (info.files); // as if it had left: nothing of it was there any more
        CHECK (countChanged (shown, screen.paint()) == 0);
    }

    SUBCASE ("Another project opens, and nothing of the file shows in it")
    {
        const auto other = phazite::createSong();
        phazite::ensureTracks (*other, 30);
        setSong (screen.screen.context, other.get());
        phazite::test::deliverChanges();
        const auto empty = screen.paint();
        setSong (screen.screen.context, screen.screen.song.get());
        phazite::test::deliverChanges();
        screen.hold (atBottom);
        setSong (screen.screen.context, other.get());
        phazite::test::deliverChanges();
        frames.show (60);
        CHECK (countChanged (empty, screen.paint()) == 0);
        setSong (screen.screen.context, screen.screen.song.get());
        phazite::test::deliverChanges();
    }

    // Held again, it scrolls again, slowly at first.
    screen.hold (atBottom);
    const auto rows = frames.getRows();
    frames.show (3);
    CHECK (frames.getRows() - rows <= 1);
    frames.show (60);
    CHECK (frames.getRows() > rows + 50);
}

TEST_CASE ("An item from the browser held at the playlist's edge scrolls it: a sound the song and the tracks, an effect the tracks alone")
{
    DragScreen window;
    auto& screen = window.screen;
    phazite::ensureTracks (window.getSong(), 40);
    phazite::test::dispatchPendingMessages();
    auto& playlist = screen.showView<phazite::ui::Playlist> ("view.playlist");
    auto& browser = screen.showView<phazite::ui::Browser> ("view.browser");
    auto* search = phazite::test::findAll<juce::TextEditor> (browser).getFirst();
    REQUIRE (search != nullptr);
    PlaylistFrames frames (playlist);
    const auto lanes = frames.lanes;
    const auto corner = window.inShell (playlist, { lanes.getRight() - 3, lanes.getBottom() - 3 });

    SUBCASE ("A sound, until it is dropped")
    {
        const auto file = phazite::test::writeSound (screen.temp.folder.getChildFile ("Kick.wav"), 1.0);
        window.start (phazite::ui::toDragDescription ({ .kind = phazite::LibraryItem::Kind::sound, .name = "Kick", .file = file }),
                      *search);
        window.mouse.dragTo (corner);
        window.showFrames (60);
        const auto along = frames.getAlong();
        const auto rows = frames.getRows();
        CHECK (along > 300.0);
        CHECK (rows > 100);
        window.mouse.release();
        phazite::test::waitForAudioWork (screen.session.getContext());
        window.waitForEnd();
        window.showFrames (60);
        CHECK (frames.getAlong() == along);
        CHECK (frames.getRows() == rows);
    }

    SUBCASE ("An effect, until Escape")
    {
        window.start (phazite::ui::toDragDescription (
                          { .kind = phazite::LibraryItem::Kind::effect, .name = "EQ", .device = window.findType ("phaziteEq") }),
                      *search);
        window.mouse.dragTo (corner);
        window.showFrames (60);
        const auto rows = frames.getRows();
        CHECK (rows > 100);
        CHECK (frames.getAlong() == 0.0);

        {
            const phazite::test::ScopedDisplay display; // the image fades by a copy scaled for its display
            screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        }

        CHECK_FALSE (screen.shell.isDragAndDropActive());
        window.showFrames (60);
        CHECK (frames.getRows() == rows);
        window.mouse.release();
    }

    SUBCASE ("A sound whose drag ends as its row goes from the list, which JUCE doesn't tell: it scrolls no more")
    {
        juce::Component list;
        auto row = std::make_unique<juce::Component>();
        screen.shell.addAndMakeVisible (list);
        list.setBounds (400, 300, 20, 20);
        list.addAndMakeVisible (*row);
        row->setBounds (list.getLocalBounds());
        const auto file = phazite::test::writeSound (screen.temp.folder.getChildFile ("Kick.wav"), 1.0);
        window.start (phazite::ui::toDragDescription ({ .kind = phazite::LibraryItem::Kind::sound, .name = "Kick", .file = file }), list);
        window.mouse.dragTo (corner);
        window.showFrames (30);
        CHECK (frames.getAlong() > 0.0);
        CHECK (frames.getRows() > 0);

        // The row pressed, which JUCE hears the mouse through; the list it is dragged from stays. Wherever the pointer goes
        // then, its button down still, and once it is up.
        row.reset();
        const auto along = frames.getAlong();
        const auto rows = frames.getRows();
        window.mouse.dragTo (window.inShell (playlist, lanes.getCentre()));
        window.showFrames (60);
        CHECK (frames.getAlong() == along);
        CHECK (frames.getRows() == rows);
        window.mouse.release();
        window.waitForEnd();
        window.showFrames (60);
        CHECK (frames.getAlong() == along);
        CHECK (frames.getRows() == rows);
    }

    SUBCASE ("An effect whose drag ends as what it was dragged from goes, which JUCE doesn't tell: nothing of it stays")
    {
        // The playlist's part of the window: elsewhere in it, what the project's first save brings can show meanwhile.
        const auto paint = [&]
        {
            return screen.window.paintEverything (juce::SoftwareImageType())
                .getClippedImage (screen.shell.getLocalArea (&playlist, playlist.getLocalBounds()));
        };
        const auto before = paint();
        auto from = std::make_unique<juce::Component>();
        screen.shell.addAndMakeVisible (*from);
        from->setBounds (400, 300, 20, 20);
        window.start (phazite::ui::toDragDescription (
                          { .kind = phazite::LibraryItem::Kind::effect, .name = "EQ", .device = window.findType ("phaziteEq") }),
                      *from);
        window.mouse.dragTo (window.inShell (playlist, lanes.getCentre()));
        CHECK (countChanged (before, paint()) > 0);
        from.reset();
        window.showFrames (1);
        window.waitForEnd();
        CHECK (countChanged (before, paint()) == 0);
        window.mouse.release();
    }
}

//==============================================================================
TEST_CASE ("A track's header dropped on the browser's list saves the track as a preset, and the list neither takes files nor scrolls")
{
    DragScreen window;
    auto& screen = window.screen;
    const auto track = phazite::ensureTracks (window.getSong(), 1).front();
    phazite::setTrackName (window.getSong(), track, "Lead");
    phazite::test::dispatchPendingMessages();
    auto& browser = screen.showView<phazite::ui::Browser> ("view.browser");
    auto* search = phazite::test::findAll<juce::TextEditor> (browser).getFirst();
    REQUIRE (search != nullptr);

    // Over the list, whose rows take nothing: the browser it is in takes it. (Pressed elsewhere than on the header, which would
    // drag it too: Playlist::trackDraggedOut().)
    window.start (phazite::ui::makeTrackDrag (track), *search);
    auto& tree = browser.getTree();
    window.mouse.dragTo (window.inShell (tree, tree.getLocalBounds().getCentre()));
    window.mouse.release();
    window.waitForEnd();
    const auto saved = screen.temp.folder.getChildFile ("Presets")
                           .getChildFile (phazite::trackPresetsFolder)
                           .getChildFile (juce::String ("Lead") + phazite::presetExtension);
    CHECK (phazite::test::dispatchMessagesUntil ([&saved] { return saved.existsAsFile(); }));

    // Files from Explorer aren't for it: the pointer says so.
    auto& files = static_cast<juce::FileDragAndDropTarget&> (tree);
    CHECK_FALSE (files.isInterestedInFileDrag ({ saved.getFullPathName() }));

    // The preset shows where it belongs, selected. Its row held as the track is saved again, that one shows once it is let go.
    const auto shows = [&browser] (const juce::String& name)
    { return browser.getSelectedItem().has_value() && browser.getSelectedItem()->name == name; };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return shows ("Lead"); }));
    const auto* row = tree.getSelectedItem (0);
    window.mouse.pause();
    window.mouse.press (window.inShell (tree, row->getItemPosition (true).withHeight (row->getItemHeight()).getCentre()));
    static_cast<juce::DragAndDropTarget&> (browser).itemDropped ({ phazite::ui::makeTrackDrag (track), search, {} });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return browser.isHoldingBack() || shows ("Lead(2)"); }));
    CHECK (juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse() != nullptr);
    CHECK (shows ("Lead"));
    window.mouse.release();
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return shows ("Lead(2)"); }));
}

TEST_CASE (
    "What the library finds while a row of the browser's is dragged is listed once the drag is over, so that the row stays till then")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& library = screen.services.library;
    auto& browser = screen.showView<phazite::ui::Browser> ("view.browser");
    auto& tree = browser.getTree();
    const auto folder = screen.temp.folder.getChildFile ("My Sounds");
    const auto sound = phazite::test::writeSound (folder.getChildFile ("Zebra.wav"), 1.0);
    const auto waitForIndex = [&library]
    {
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
        phazite::test::dispatchPendingMessages();
    };
    const auto findRow = [&tree] (const juce::String& name) -> juce::TreeViewItem*
    {
        for (int i = 0; i < tree.getNumRowsInTree(); ++i)
            if (tree.getItemOnRow (i)->getAccessibilityName().startsWith (name))
                return tree.getItemOnRow (i);

        return nullptr;
    };
    library.addUserFolder (folder);
    waitForIndex();
    browser.getSearchField().setText ("zebra", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return findRow ("Zebra") != nullptr; }));
    phazite::test::dispatchPendingMessages();

    // Its row, dragged as the list drags it, but with its image in the browser (one of its own window would need a screen).
    auto* row = findRow ("Zebra");
    const auto at = screen.shell.getLocalPoint (&tree, row->getItemPosition (true).withHeight (row->getItemHeight()).getCentre());
    phazite::test::Mouse mouse (screen.shell);
    mouse.press (at);
    mouse.dragTo (at.translated (0, 2)); // the list drags it itself from farther on
    browser.startDragging (phazite::ui::toDragDescription ({ .kind = phazite::LibraryItem::Kind::sound, .name = "Zebra", .file = sound }),
                           &tree, juce::ScaledImage(), false);
    REQUIRE (browser.isDragAndDropActive());
    const auto pressed = [] { return juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse(); };
    REQUIRE (pressed() != nullptr);

    phazite::test::writeSound (folder.getChildFile ("Quagga.wav"), 1.0);
    phazite::test::writeSound (folder.getChildFile ("Zebra Two.wav"), 1.0);
    library.refresh();
    waitForIndex();
    REQUIRE (library.findItem (folder.getChildFile ("Zebra Two.wav").getFullPathName()).has_value());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&browser] { return ! browser.isWaitingForRows(); }));
    CHECK (pressed() != nullptr); // what JUCE hears the mouse through: without it, the drag ends with nothing dropped
    CHECK (findRow ("Zebra") == row);

    mouse.release();
    REQUIRE (phazite::test::runTimersUntil ([&browser] { return ! browser.isDragAndDropActive(); }));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return findRow ("Zebra Two") != nullptr; }));
}

//==============================================================================
namespace
{
// The Devices view alone, of a track with devices, in a window short enough that what it shows scrolls.
struct DevicesScreen
{
    DevicesScreen (const std::vector<juce::String>& effects, const juce::String& instrument, int height)
        : window (view, 1200, height)
    {
        track = phazite::ensureTracks (*song, 1).front();
        setSong (context, song.get());

        if (instrument.isNotEmpty())
            REQUIRE (phazite::addDeviceTo (context, track, find (instrument)));

        for (const auto& effect : effects)
            phazite::addEffect (context, track, find (effect));

        context.getSongSelection().selectOnly (track);
        song->getHistory().clear();
        phazite::test::dispatchPendingMessages();
    }

    ~DevicesScreen() { setSong (context, nullptr); }

    phazite::DeviceType find (const juce::String& id) const
    {
        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.identity.identifier == id)
                return type;

        FAIL ("no such device");
        return {};
    }

    std::vector<phazite::DeviceID> getEffects() const
    {
        std::vector<phazite::DeviceID> ids;

        for (const auto& effect : phazite::getEffects (context, track))
            ids.push_back (effect.id);

        return ids;
    }

    juce::Point<int> inView (juce::Component& c, juce::Point<int> at) { return view.getLocalPoint (&c, at); }

    void showFrames (int count)
    {
        for (int i = 0; i < count; ++i)
        {
            window.showFrame (seconds += frame);
            phazite::test::dispatchPendingMessages(); // what is under the pointer now is looked for after each
        }
    }

    juce::Image paint() { return window.paintEverything (juce::SoftwareImageType()); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::DevicesView view { commands, context };
    phazite::test::TestWindow window;
    phazite::TrackID track;
    double seconds = 100.0;
};

// The view that scrolls a component, the innermost around it.
juce::Viewport& viewAround (juce::Component& c)
{
    auto* view = c.findParentComponentOfClass<juce::Viewport>();
    REQUIRE (view != nullptr);
    return *view;
}

juce::Component& findName (juce::Component& panel, const juce::String& name)
{
    for (auto* button : phazite::test::findAll<juce::TextButton> (panel))
        if (button->getTitle() == name)
            return *button;

    FAIL ("no name button");
    throw std::logic_error ("unreachable");
}
} // namespace

TEST_CASE ("An effect dragged by its name and held at the end of the column scrolls it, and goes where the pointer then is")
{
    DevicesScreen screen (std::vector<juce::String> (40, "phaziteEq"), {}, 380);
    const auto effects = screen.getEffects();
    auto* first = screen.view.findPanel (effects.front());
    REQUIRE (first != nullptr);
    auto& column = viewAround (*first);
    REQUIRE (column.getViewedComponent()->getHeight() > column.getHeight() + 100);
    auto& name = findName (*first, "EQ");

    // From its name down to the bottom edge, as the mouse carries it.
    phazite::test::Mouse mouse (screen.view);
    const auto start = screen.inView (name, name.getLocalBounds().getCentre());
    const auto atBottom = screen.inView (column, { 60, column.getHeight() - 2 });
    mouse.press (start);
    mouse.dragTo (start.translated (0, 10));
    mouse.dragTo (atBottom);
    CHECK (column.getViewPositionY() == 0);
    screen.showFrames (6);
    const auto soon = column.getViewPositionY();
    CHECK (soon <= 4);
    screen.showFrames (30);
    const auto scrolled = column.getViewPositionY();
    CHECK (scrolled > soon + 20);

    // The line that shows where it would go is where the mouse's next move there puts it.
    const auto shown = screen.paint();
    mouse.dragTo (atBottom.translated (0, -60));
    CHECK (countChanged (shown, screen.paint()) > 0);
    mouse.dragTo (atBottom);
    CHECK (countChanged (shown, screen.paint()) == 0);

    // Let go: beside the effect under the pointer, and the column scrolls no more.
    std::optional<phazite::DeviceID> under;

    for (const auto effect : effects)
        if (auto* panel = screen.view.findPanel (effect);
            panel != nullptr && panel->getLocalBounds().expanded (0, 4).contains (panel->getLocalPoint (&screen.view, atBottom)))
            under = effect;

    REQUIRE (under.has_value());
    mouse.release();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return screen.getEffects() != effects; }));
    const auto after = screen.getEffects();
    const auto moved = std::find (after.begin(), after.end(), effects.front()) - after.begin();
    const auto beside = std::find (after.begin(), after.end(), *under) - after.begin();
    CHECK (std::abs (moved - beside) == 1);
    const auto rests = column.getViewPositionY();
    screen.showFrames (60);
    CHECK (column.getViewPositionY() == rests);
}

TEST_CASE ("What is held scrolls a view only toward what takes it, and no further, and only while it is held")
{
    DevicesScreen screen (std::vector<juce::String> (16, "phaziteEq"), {}, 380);
    auto* first = screen.view.findPanel (screen.getEffects().front());
    REQUIRE (first != nullptr);
    auto& column = viewAround (*first);
    auto& name = findName (*first, "EQ");
    phazite::test::Mouse mouse (screen.view);
    const auto start = screen.inView (name, name.getLocalBounds().getCentre());
    const auto atBottom = screen.inView (column, { 60, column.getHeight() - 2 });
    const auto atTop = screen.inView (column, { 60, 1 });
    const auto carry = [&] (const juce::var& description)
    {
        mouse.press (start);
        mouse.dragTo (start.translated (0, 1)); // the name itself carries its effect from farther on
        screen.view.startDragging (description, &name, juce::ScaledImage(), false);
        REQUIRE (screen.view.isDragAndDropActive());
    };
    // Where the last of those that take an effect shows whole: held longer, one of them scrolls the column so far at least.
    const auto end = [&]
    {
        auto* last = screen.view.findPanel (screen.getEffects().back());
        REQUIRE (last != nullptr);
        return column.getViewedComponent()->getLocalArea (last, last->getLocalBounds()).getBottom() - column.getViewHeight();
    }();

    SUBCASE ("A track, which nothing here takes: nothing")
    {
        carry (phazite::ui::makeTrackDrag (screen.track));
        mouse.dragTo (atBottom);
        screen.showFrames (60);
        CHECK (column.getViewPositionY() == 0);
        mouse.release();
    }

    SUBCASE ("Another track's effect, which this list doesn't take: nothing")
    {
        const auto other = phazite::test::addTrackNamed (*screen.song, "Other");
        phazite::addEffect (screen.context, other, screen.find ("phaziteEq"));
        phazite::test::dispatchPendingMessages();
        carry (phazite::ui::describeEffectDrag (phazite::getEffects (screen.context, other).front().id));
        mouse.dragTo (atBottom);
        screen.showFrames (60);
        CHECK (column.getViewPositionY() == 0);
        mouse.release();
    }

    SUBCASE ("One of its own: to the end of the list and no further, then back until its first shows")
    {
        carry (phazite::ui::describeEffectDrag (screen.getEffects().front()));
        mouse.dragTo (atBottom);
        screen.showFrames (600);
        const auto rests = column.getViewPositionY();
        CHECK (rests > 100);
        CHECK (rests >= end);
        CHECK (rests <= column.getViewedComponent()->getHeight() - column.getViewHeight());
        screen.showFrames (60);
        CHECK (column.getViewPositionY() == rests);
        mouse.dragTo (atTop);
        screen.showFrames (600);
        const auto top = column.getViewedComponent()->getLocalPoint (first, juce::Point<int>()).y;
        CHECK (column.getViewPositionY() <= top);
        CHECK (column.getViewPositionY() >= top - 10);
        mouse.release();
    }

    SUBCASE ("Until Escape")
    {
        carry (phazite::ui::describeEffectDrag (screen.getEffects().front()));
        mouse.dragTo (atBottom);
        screen.showFrames (25);
        const auto rests = column.getViewPositionY();
        CHECK (rests > 0);
        CHECK (rests < end); // so there is more to scroll to

        {
            const phazite::test::ScopedDisplay display; // the image fades by a copy scaled for its display
            screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
        }

        REQUIRE_FALSE (screen.view.isDragAndDropActive());
        screen.showFrames (60);
        CHECK (column.getViewPositionY() == rests);
        mouse.release();
    }

    SUBCASE ("Until what was pressed goes, though the button is still down")
    {
        juce::Component list;
        auto row = std::make_unique<juce::Component>();
        screen.view.addAndMakeVisible (list);
        list.setBounds (0, 0, 20, 20);
        list.addAndMakeVisible (*row);
        row->setBounds (list.getLocalBounds());
        mouse.press ({ 5, 5 });
        mouse.dragTo ({ 5, 6 });
        screen.view.startDragging (phazite::ui::describeEffectDrag (screen.getEffects().front()), &list, juce::ScaledImage(), false);
        mouse.dragTo (atBottom);
        screen.showFrames (25);
        const auto rests = column.getViewPositionY();
        CHECK (rests > 0);
        CHECK (rests < end); // so there is more to scroll to
        row.reset();
        screen.showFrames (60);
        CHECK (column.getViewPositionY() == rests);
        mouse.release();
        phazite::test::runTimersUntil ([&screen] { return ! screen.view.isDragAndDropActive(); }); // before the list goes
    }

    SUBCASE ("What is dragged now, though the image of what was let go just before is still there")
    {
        carry (phazite::ui::makeTrackDrag (screen.track)); // nothing takes it
        mouse.release();
        auto* second = screen.view.findPanel (screen.getEffects()[1]);
        REQUIRE (second != nullptr);
        auto& secondName = findName (*second, "EQ");
        const auto at = screen.inView (secondName, secondName.getLocalBounds().getCentre());
        mouse.press (at);
        mouse.dragTo (at.translated (0, 1));
        const auto description = phazite::ui::describeEffectDrag (screen.getEffects()[1]);
        screen.view.startDragging (description, &secondName, juce::ScaledImage(), false);
        REQUIRE (screen.view.getNumCurrentDrags() == 2);
        mouse.dragTo (atBottom);
        screen.showFrames (25);
        CHECK (column.getViewPositionY() > 0);
        mouse.release();
    }

    SUBCASE ("Not under what blocks the view")
    {
        carry (phazite::ui::describeEffectDrag (screen.getEffects().front()));
        mouse.dragTo (atBottom);
        juce::Component card;
        screen.window.addAndMakeVisible (card);
        card.enterModalState (false);
        screen.showFrames (60);
        CHECK (column.getViewPositionY() == 0);
        card.exitModalState (0);
        phazite::test::dispatchPendingMessages();
        screen.showFrames (60);
        CHECK (column.getViewPositionY() > 0);
        mouse.release();
    }

    phazite::test::runTimersUntil ([&screen] { return ! screen.view.isDragAndDropActive(); }); // its image gone
}

TEST_CASE (
    "A modulator held at an edge of the device shown scrolls it toward the knobs it can modulate, and the column, which has none, stays")
{
    DevicesScreen screen (std::vector<juce::String> (12, "phaziteCompressor"), "phaziteSynth", 110);
    const auto synth = phazite::getInstrument (screen.context, screen.track);
    REQUIRE (synth.has_value());
    screen.view.setOpen (synth->id, true); // beside the column, where the effect added last showed
    const auto lfo = phazite::addModulator (screen.context, screen.track, phazite::ModulatorType::lfo);
    juce::Component* group = phazite::test::findAll<phazite::ui::ModulatorSlots> (screen.view).getFirst();
    REQUIRE (group != nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::test::findComponentWithTitle (*group, "Drag to modulate") != nullptr; }));
    auto* grip = phazite::test::findComponentWithTitle (*group, "Drag to modulate");
    auto& column = viewAround (*grip);
    column.setViewPosition (0, 100000); // to its end, where the modulators are
    const auto end = column.getViewPositionY();
    REQUIRE (end > 100);

    phazite::test::DraggedImageWindow image;
    phazite::test::Mouse mouse (screen.view);
    const auto start = screen.inView (*grip, grip->getLocalBounds().getCentre());
    mouse.press (start);
    mouse.dragTo (start.translated (0, 1)); // the grip itself carries it from farther on
    auto* carrier = juce::DragAndDropContainer::findParentDragContainerFor (grip);
    REQUIRE (carrier != nullptr);
    carrier->startDragging (phazite::ui::makeModulatorDrag (lfo), grip, juce::ScaledImage(), false);
    image.show();
    REQUIRE (carrier->isDragAndDropActive());

    // At the column's top, whose devices' mixes no modulator moves.
    mouse.dragTo (screen.inView (column, { 60, 2 }));
    screen.showFrames (45);
    CHECK (column.getViewPositionY() == end);

    // At the bottom of the device shown, whose last knobs a short window hides.
    REQUIRE (screen.view.getShownBody() != nullptr);
    auto& body = viewAround (*screen.view.getShownBody());
    REQUIRE (body.getViewPositionY() == 0);
    const auto isHidden = [&body] (const phazite::ui::Knob* knob)
    {
        return body.getViewedComponent()->isParentOf (knob) && knob->isShowing()
               && body.getLocalArea (knob, knob->getLocalBounds()).getY() >= body.getHeight();
    };
    const auto countHidden = [&]
    {
        const auto knobs = phazite::test::findAll<phazite::ui::Knob> (*body.getViewedComponent());
        return std::count_if (knobs.begin(), knobs.end(), isHidden);
    };
    REQUIRE (countHidden() > 0);
    mouse.dragTo (screen.inView (body, { body.getWidth() / 2, body.getHeight() - 2 }));
    screen.showFrames (60);
    CHECK (body.getViewPositionY() > 20);
    CHECK (countHidden() == 0);
    mouse.release();
    phazite::test::runTimersUntil ([carrier] { return ! carrier->isDragAndDropActive(); });
}

TEST_CASE ("Files dragged in from another program and held at the edge of the device shown scroll it, while the mouse's button is down")
{
    DevicesScreen screen ({}, "phaziteDrums", 110);
    REQUIRE (screen.view.getShownBody() != nullptr);
    auto& body = viewAround (*screen.view.getShownBody());
    CAPTURE (body.getViewedComponent()->getHeight());
    CAPTURE (body.getHeight());
    REQUIRE (body.getViewedComponent()->getHeight() > body.getHeight() + 50);

    // The pointer as the system has it, and JUCE's reports of the files as it moves (none while it holds still).
    phazite::ui::DropScroll::Pointer pointer;
    const juce::SharedResourcePointer<phazite::ui::DropScroll> dropScroll;
    const auto readPointer = std::exchange (dropScroll->readPointer, [&pointer] { return pointer; });
    const phazite::test::TemporaryFolder temp;
    const juce::StringArray sound { temp.folder.getChildFile ("Kick.wav").getFullPathName() };
    auto* peer = screen.window.getPeer();
    REQUIRE (peer != nullptr);
    const auto hold = [&] (juce::Point<int> inView, const juce::StringArray& files)
    {
        pointer = { .position = screen.view.localPointToGlobal (inView), .isDown = true };
        juce::ComponentPeer::DragInfo info;
        info.files = files;
        info.position = screen.window.getLocalPoint (&screen.view, inView);
        peer->handleDragMove (info);
    };

    const auto atBottom = screen.inView (body, { body.getWidth() / 2, body.getHeight() - 2 });

    SUBCASE ("A sound, which its pads take")
    {
        hold ({ 4, 4 }, sound); // in over the view's corner, on its way
        hold (atBottom, sound);
        screen.showFrames (45);
        const auto down = body.getViewPositionY();
        CHECK (down > 20);

        // Up again at its top.
        hold (screen.inView (body, { body.getWidth() / 2, 2 }), sound);
        screen.showFrames (45);
        CHECK (body.getViewPositionY() < down);

        // Dropped, or let go elsewhere: no more.
        hold (atBottom, sound);
        pointer.isDown = false;
        const auto rests = body.getViewPositionY();
        screen.showFrames (60);
        CHECK (body.getViewPositionY() == rests);
    }

    SUBCASE ("Two, where a pad takes one: nothing")
    {
        const juce::StringArray two { sound[0], temp.folder.getChildFile ("Snare.wav").getFullPathName() };
        hold ({ 4, 4 }, two);
        hold (atBottom, two);
        screen.showFrames (60);
        CHECK (body.getViewPositionY() == 0);
    }

    pointer.isDown = false;
    screen.showFrames (1);
    juce::ComponentPeer::DragInfo gone;
    gone.files = sound;
    peer->handleDragExit (gone);
    dropScroll->readPointer = readPointer;
}

TEST_CASE ("A device held at the mixer's edge scrolls its channels, and goes on the one under the pointer; a strip's own effect stays")
{
    DragScreen window;
    auto& screen = window.screen;
    phazite::ensureTracks (window.getSong(), 60);
    const auto tracks = phazite::getTrackIDs (window.getSong());
    phazite::addEffect (screen.session.getContext(), tracks.front(), window.findType ("phaziteReverb"));
    phazite::test::dispatchPendingMessages();
    auto& mixer = screen.showView<phazite::ui::MixerView> ("view.mixer");
    auto& browser = screen.showView<phazite::ui::Browser> ("view.browser");
    auto* strip = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer).getFirst();
    REQUIRE (strip != nullptr);
    auto& view = viewAround (*strip);
    REQUIRE (view.getViewedComponent()->getWidth() > view.getWidth() * 2);
    const auto atRight = window.inShell (view, { view.getWidth() - 2, 60 });

    SUBCASE ("An effect from the browser")
    {
        auto* search = phazite::test::findAll<juce::TextEditor> (browser).getFirst();
        REQUIRE (search != nullptr);
        window.start (phazite::ui::toDragDescription (
                          { .kind = phazite::LibraryItem::Kind::effect, .name = "EQ", .device = window.findType ("phaziteEq") }),
                      *search);
        window.mouse.dragTo (atRight);
        window.showFrames (60);
        phazite::test::dispatchPendingMessages();
        CHECK (view.getViewPositionX() > 300);

        // The strip under the pointer now, which is dropped on.
        phazite::ui::ChannelStrip* under = nullptr;

        for (auto* each : phazite::test::findAll<phazite::ui::ChannelStrip> (mixer))
            if (each->getLocalBounds().contains (each->getLocalPoint (&screen.shell, atRight)))
                under = each;

        REQUIRE (under != nullptr);
        const auto track = under->getTrack();
        CHECK (track != tracks.front());
        window.mouse.release();
        phazite::test::dispatchPendingMessages();
        CHECK (phazite::getEffects (screen.session.getContext(), track).size() == 1);
    }

    SUBCASE ("An effect of a strip's own, which no other takes")
    {
        auto& name = findName (*strip, "Reverb");
        const auto start = window.inShell (name, name.getLocalBounds().getCentre());
        window.mouse.press (start);
        window.mouse.dragTo (start.translated (0, 10));
        window.mouse.dragTo (atRight);
        window.showFrames (90);
        CHECK (view.getViewPositionX() == 0);
        window.mouse.release();
    }

    window.waitForEnd();
}

TEST_CASE ("An effect dragged by its name goes from the Devices view to its strip in the mixer, whose list it scrolls, and back")
{
    DragScreen window;
    auto& screen = window.screen;
    auto& context = screen.session.getContext();
    const auto track = phazite::ensureTracks (window.getSong(), 1).front();

    for (int i = 0; i < 40; ++i)
        phazite::addEffect (context, track, window.findType ("phaziteEq"));

    context.getSongSelection().selectOnly (track);
    phazite::test::dispatchPendingMessages();
    auto& mixer = screen.showView<phazite::ui::MixerView> ("view.mixer");
    auto& devices = screen.showView<phazite::ui::DevicesView> ("view.devices");
    REQUIRE (mixer.isShowing()); // the one beside the other
    REQUIRE (devices.isShowing());
    auto* slots = phazite::test::findAll<phazite::ui::DeviceSlots> (mixer).getFirst();
    REQUIRE (slots != nullptr);
    auto& list = viewAround (*slots);
    REQUIRE (list.getViewedComponent()->getHeight() > list.getHeight() + 200);
    const auto getOrder = [&]
    {
        std::vector<phazite::DeviceID> ids;

        for (const auto& effect : phazite::getEffects (context, track))
            ids.push_back (effect.id);

        return ids;
    };
    const auto before = getOrder();
    auto* panel = devices.findPanel (before.front());
    REQUIRE (panel != nullptr);
    auto& name = findName (*panel, "EQ");

    const auto start = window.inShell (name, name.getLocalBounds().getCentre());
    window.mouse.press (start);
    window.mouse.dragTo (start.translated (0, 10));
    window.mouse.dragTo (window.inShell (list, { 20, list.getHeight() - 2 }));
    window.showFrames (60);
    phazite::test::dispatchPendingMessages();
    const auto scrolled = list.getViewPositionY();
    CHECK (scrolled > 50);

    // Below those that showed at first.
    window.mouse.release();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return getOrder() != before; }));
    const auto after = getOrder();
    const auto place = (int) (std::find (after.begin(), after.end(), before.front()) - after.begin());
    CHECK (place > list.getHeight() * 40 / list.getViewedComponent()->getHeight());
    CHECK (phazite::describeUndo (&window.getSong()) == juce::String ("Undo Move Device"));
    REQUIRE (phazite::test::runTimersUntil ([&devices] { return ! devices.isDragAndDropActive(); })); // its image gone

    // And from the strip to the Devices view's column: the first, onto the line of the fourth.
    list.setViewPosition (0, 0);
    auto* fourth = devices.findPanel (after[3]);
    REQUIRE (fourth != nullptr);
    viewAround (*fourth).setViewPosition (0, 0);
    juce::Component* highest = nullptr;

    for (auto* button : phazite::test::findAll<juce::TextButton> (*slots))
        if (button->getTitle() == "EQ" && (highest == nullptr || button->getScreenY() < highest->getScreenY()))
            highest = button;

    REQUIRE (highest != nullptr);
    const auto inStrip = window.inShell (*highest, highest->getLocalBounds().getCentre());
    window.mouse.pause();
    window.mouse.press (inStrip);
    window.mouse.dragTo (inStrip.translated (0, 10));
    window.mouse.dragTo (window.inShell (*fourth, { 60, fourth->getHeight() / 2 }));
    window.mouse.release();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return getOrder() != after; }));
    const auto now = getOrder();
    const auto moved = std::find (now.begin(), now.end(), after.front()) - now.begin();
    CHECK (moved >= 2);
    CHECK (moved <= 3);
    REQUIRE (phazite::test::runTimersUntil ([&mixer] { return ! mixer.isDragAndDropActive(); }));
}

//==============================================================================
namespace
{
// A view of something that takes whatever is dragged, and counts how often it is asked whether it does.
struct BareScreen : juce::Component,
                    juce::DragAndDropContainer
{
    struct Taker : juce::Component,
                   juce::DragAndDropTarget
    {
        bool isInterestedInDragSource (const SourceDetails&) override
        {
            ++asked;
            return true;
        }
        void itemDropped (const SourceDetails&) override {}

        int asked = 0;
    };

    BareScreen()
    {
        addAndMakeVisible (view);
        view.setViewedComponent (&taker, false);
        view.setBounds (0, 40, 300, 200);
    }

    Taker taker;
    juce::Viewport view;
};

// Its window, with something dragged in it.
struct BareWindow
{
    void show (int count)
    {
        for (int i = 0; i < count; ++i)
            window.showFrame (seconds += frame);
    }

    void hold (juce::Point<int> at)
    {
        mouse.press ({ 10, 10 }); // above the view
        mouse.dragTo ({ 20, 10 });
        screen.startDragging ("item", &screen, juce::ScaledImage(), false); // not user text: an item's description
        mouse.dragTo (at);
        phazite::test::dispatchPendingMessages();
    }

    void letGo()
    {
        mouse.release();
        phazite::test::runTimersUntil ([this] { return ! screen.isDragAndDropActive(); }); // its image gone
    }

    const juce::SharedResourcePointer<phazite::ui::DropScroll> dropScroll;
    BareScreen screen;
    phazite::test::TestWindow window { screen, 300, 240 };
    phazite::test::Mouse mouse { screen };
    double seconds = 100.0;
};
} // namespace

TEST_CASE (
    "What is held scrolls a view only the ways its bars do, and only where it goes on, or else what takes it isn't asked at each frame")
{
    BareWindow window;
    auto& screen = window.screen;
    const auto hold = [&] (juce::Point<int> size, bool upAndDown, bool sideways)
    {
        screen.taker.setSize (size.x, size.y);
        screen.view.setScrollBarsShown (upAndDown, sideways);
        screen.view.setViewPosition (0, 0);
        window.hold ({ 286, 226 }); // by the view's right and bottom edges
        screen.taker.asked = 0;
        window.show (45);
        const auto asked = std::exchange (screen.taker.asked, 0);
        window.letGo();
        return asked;
    };

    CHECK (hold ({ 900, 900 }, true, true) > 0);
    CHECK (screen.view.getViewPositionX() > 20);
    CHECK (screen.view.getViewPositionY() > 20);

    // Without a bar one way, nothing could bring it back.
    CHECK (hold ({ 900, 900 }, true, false) > 0);
    CHECK (screen.view.getViewPositionX() == 0);
    CHECK (screen.view.getViewPositionY() > 20);
    CHECK (hold ({ 900, 900 }, false, true) > 0);
    CHECK (screen.view.getViewPositionX() > 20);
    CHECK (screen.view.getViewPositionY() == 0);

    // All of it in view: nothing to find out.
    CHECK (hold ({ 300, 200 }, true, true) == 0);
    CHECK (screen.view.getViewPosition() == juce::Point<int>());
}

TEST_CASE ("What is held scrolls each view it comes to slowly at first, and none toward what a view inside it has out of its own sight")
{
    BareWindow window;
    auto& screen = window.screen;
    BareScreen::Taker taker;
    juce::Viewport other;
    other.setViewedComponent (&taker, false);
    taker.setSize (100, 900);

    SUBCASE ("From one view to the other beside it")
    {
        screen.addAndMakeVisible (other);
        other.setBounds (150, 40, 150, 200);
        screen.view.setBounds (0, 40, 150, 200);
        screen.taker.setSize (100, 900);
        window.hold ({ 60, 226 });
        window.show (45);
        CHECK (screen.view.getViewPositionY() > 20);
        window.mouse.dragTo ({ 210, 226 });
        window.show (4);
        CHECK (other.getViewPositionY() == 0);
        window.show (45);
        CHECK (other.getViewPositionY() > 20);
        window.letGo();
    }

    SUBCASE ("One view in the other")
    {
        juce::Component content;
        content.setSize (280, 900);
        content.addAndMakeVisible (other);
        other.setBounds (0, 0, 280, 100);
        screen.view.setViewedComponent (&content, false);

        // At the end of the one around, under the other: only that one has more of what takes it, past its own end.
        window.hold ({ 60, 226 });
        window.show (45);
        CHECK (screen.view.getViewPositionY() == 0);
        window.mouse.dragTo ({ 60, 40 + 98 }); // at that end
        window.show (45);
        CHECK (other.getViewPositionY() > 20);
        CHECK (screen.view.getViewPositionY() == 0);
        window.letGo();
        screen.view.setViewedComponent (nullptr, false);
    }
}

TEST_CASE ("The master reads the file of a preset held over it once a drag, though it is asked at each move and each frame")
{
    DragScreen window;
    auto& screen = window.screen;
    auto& context = screen.session.getContext();
    const auto track = phazite::ensureTracks (window.getSong(), 1).front();
    phazite::addEffect (context, track, window.findType ("phaziteEq"));
    const auto file = screen.temp.folder.getChildFile (juce::String ("Air") + phazite::presetExtension);
    REQUIRE (phazite::saveDevicePreset (context, phazite::getEffects (context, track).front().id, file));
    phazite::test::dispatchPendingMessages();
    auto* master = phazite::test::findAll<phazite::ui::MasterStrip> (screen.showView<phazite::ui::MixerView> ("view.mixer")).getFirst();
    REQUIRE (master != nullptr);
    const auto drag = [&file]
    { return phazite::ui::toDragDescription ({ .kind = phazite::LibraryItem::Kind::preset, .name = "Air", .file = file }); };
    const auto takes = [master] (const juce::var& description)
    { return static_cast<juce::DragAndDropTarget*> (master)->isInterestedInDragSource ({ description, master, {} }); };

    const auto first = drag();
    CHECK (takes (first));
    REQUIRE (file.deleteFile());
    CHECK (takes (first));        // the drag under way: as its file was
    CHECK_FALSE (takes (drag())); // another: read again
    REQUIRE (file.replaceWithText ("{}"));
    CHECK_FALSE (takes (drag()));
}

//==============================================================================
TEST_CASE ("What is held at an edge scrolls slowly at first, then the faster the nearer the edge, by whole steps, whatever the frames do")
{
    using phazite::ui::EdgeHold;

    // Which way, from where on: a zone at either end, a sixth of a small space at most; past an end as at it.
    for (const auto size : { 1200.0, 60.0 })
    {
        CAPTURE (size);
        const auto zone = std::min (32.0, size / 6.0);
        CHECK (EdgeHold::getDirection (0.0, size) == -1);
        CHECK (EdgeHold::getDirection (-50.0, size) == -1);
        CHECK (EdgeHold::getDirection (zone - 1.0, size) == -1);
        CHECK (EdgeHold::getDirection (zone + 1.0, size) == 0);
        CHECK (EdgeHold::getDirection (size / 2.0, size) == 0);
        CHECK (EdgeHold::getDirection (size - zone - 1.0, size) == 0);
        CHECK (EdgeHold::getDirection (size - zone + 1.0, size) == 1);
        CHECK (EdgeHold::getDirection (size + 50.0, size) == 1);
    }

    CHECK (EdgeHold::getDirection (0.0, 0.0) == 0);

    // How far a hold goes in so many seconds, at so many frames a second.
    const auto goes = [] (double position, double size, double seconds, double rate, int step = 1)
    {
        EdgeHold hold;
        auto along = 0.0;

        for (int i = 0; i <= juce::roundToInt (seconds * rate); ++i)
        {
            const auto pixels = hold.take (position, size, 50.0 + i / rate, step);
            CHECK (pixels == doctest::Approx (std::round (pixels / step) * step));
            along += pixels;
        }

        return along;
    };

    // By the time, not the frames; the other way likewise.
    const auto second = goes (1200.0, 1200.0, 1.0, 60.0);
    CHECK (second > 700.0);
    CHECK (second <= 1500.0);
    CHECK (goes (1200.0, 1200.0, 1.0, 240.0) == doctest::Approx (second).epsilon (0.03));
    CHECK (goes (0.0, 1200.0, 1.0, 60.0) == doctest::Approx (-second));
    CHECK (std::abs (goes (1200.0, 1200.0, 1.0, 60.0, 2) - second) <= 2.0); // steps of two pixels, as at 200 %

    // Slowly where the zone begins, a quarter of the speed half way in; and a tenth of a second is next to nothing.
    CHECK (goes (1200.0 - 16.0, 1200.0, 1.0, 60.0) == doctest::Approx (second / 4.0).epsilon (0.03));
    CHECK (goes (1200.0 - 31.0, 1200.0, 1.0, 60.0) < 3.0);
    CHECK (goes (1200.0, 1200.0, 0.1, 60.0) < 5.0);

    // Let go, or gone to the other edge, it starts slowly again; and a frame that comes a second late counts as a twentieth.
    EdgeHold hold;
    auto seconds = 10.0;
    const auto run = [&hold, &seconds] (double position, int frames)
    {
        auto along = 0.0;

        for (int i = 0; i < frames; ++i)
            along += hold.take (position, 1200.0, seconds += 1.0 / 60.0);

        return along;
    };

    CHECK (run (1200.0, 60) > 300.0);
    CHECK (std::abs (run (0.0, 6)) < 5.0);
    run (0.0, 60);
    hold.letGo();
    CHECK (std::abs (run (0.0, 6)) < 5.0);
    run (0.0, 60);
    seconds += 1.0;
    CHECK (std::abs (run (0.0, 1)) <= 75.0);
}
