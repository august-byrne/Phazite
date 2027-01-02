// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser and the plug-in picker, driven as the user would: places and folders, previews, search, favorites, and
// putting items into the song with Enter, a drop or the picker (roadmap step 1.5).
#include "ButtonIntentWalk.h"
#include "EditorScreens.h"
#include "HeldReads.h"
#include "InstrumentFiles.h"
#include "RealTimePlayback.h"
#include "SoundPackTestHelpers.h"
#include "TestCataloguePacks.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/Preview.h"
#include "player/plugins/internal/PluginHost.h"
#include "player/project/internal/Mp3Writer.h"
#include "player/transport/internal/Playback.h"
#include "services/CatalogueInstalls.h"
#include "services/Library.h"
#include "song/arrangement/internal/AudioClips.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/chords/ChordModel.h"
#include "song/chords/Progressions.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/internal/DeviceHandle.h"
#include "song/mixer/DeviceType.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Mixer.h"
#include "song/presets/PresetModel.h"
#include "song/presets/internal/Presets.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Playhead.h"
#include "song/transport/internal/Tempo.h"
#include "ui/browser/Browser.h"
#include "ui/browser/PluginPicker.h"
#include "ui/input/LibraryDrag.h"
#include "ui/playlist/Playlist.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/app.h>
#include <PhaziteText/ui-shell.h>

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>

namespace
{
const juce::KeyPress downKey (juce::KeyPress::downKey), returnKey (juce::KeyPress::returnKey), escapeKey (juce::KeyPress::escapeKey);

// Phazite Sounds, installed in a folder of packs: a few sounds, the list that names the pack, and Phazite's record of it.
juce::File writeSoundPack (const juce::File& packs)
{
    const auto folder = packs.getChildFile ("Phazite Sounds");
    phazite::test::writeSound (folder.getChildFile ("Drums/Kick.wav"), 0.3);
    phazite::test::writeSound (folder.getChildFile ("Drums/Snare.wav"), 0.3);
    phazite::test::writeSound (folder.getChildFile ("Loops/Break 120 BPM.wav"), 4.0);
    folder.getChildFile ("sources.json").replaceWithText (R"({ "pack": "Phazite Sounds", "version": 1 })");
    phazite::test::markInstalled (folder, "Phazite Sounds");
    return packs;
}

// The rows of a browser's tree, as screen readers read them.
juce::StringArray getRows (phazite::ui::Browser& browser)
{
    juce::StringArray rows;
    auto& tree = browser.getTree();

    for (int i = 0; i < tree.getNumRowsInTree(); ++i)
        rows.add (tree.getItemOnRow (i)->getAccessibilityName());

    return rows;
}

// Where the first row of that name is, in the tree.
juce::Rectangle<int> getRow (phazite::ui::Browser& browser, const juce::String& name)
{
    auto& tree = browser.getTree();

    for (int i = 0; i < tree.getNumRowsInTree(); ++i)
        if (auto* item = tree.getItemOnRow (i); item->getAccessibilityName().upToFirstOccurrenceOf (",", false, false) == name)
            return item->getItemPosition (true).withHeight (item->getItemHeight()); // without the rows under it

    FAIL_CHECK ("no row called " << name);
    return {};
}

// A browser in a window, over that library, with a project to put sounds into. Enter and double-clicks put them into
// placed.
struct BrowserScreen
{
    // With folders of the user's too, as the settings give them as Phazite starts, if any.
    explicit BrowserScreen (juce::StringArray userFolders = {})
        : foldersGiven ((settings.set (phazite::Settings::browserFolders, userFolders), true))
    {
        // As the window does: the command its Get More Plug-ins row is named after, and the browser's own.
        registry.add ({ .id = "browser.getMore", .name = phazite::text::ui::shell::commands::browser::getMore::name, .perform = [] {} });
        browser.addCommands (registry);
        setSong (context, song.get());
        browser.onPlace = [this] (const phazite::LibraryItem& item, std::function<void()>)
        {
            placed.push_back (item);
            return phazite::ui::PresetPick::put;
        };

        REQUIRE (phazite::test::runTimersUntil ([this] { return ! library.isIndexing(); }));
        phazite::test::dispatchPendingMessages();
    }

    ~BrowserScreen() { previewer.stop(); }

    juce::StringArray getRows() { return ::getRows (browser); }
    juce::Rectangle<int> getRow (const juce::String& name) { return ::getRow (browser, name); }

    phazite::test::TemporaryFolder temp;
    phazite::SoundPack soundPack { writeSoundPack (temp.folder) };
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // with the song open
    phazite::Settings settings;
    const bool foldersGiven;
    phazite::Library library { phazite::test::getEngineContext(), settings, soundPack.getFolder() };
    std::unique_ptr<phazite::Previewer> previewerOwner = phazite::createPreviewer (phazite::test::getEngineContext());
    phazite::Previewer& previewer = *previewerOwner;
    phazite::CommandRegistry registry;
    phazite::ui::Browser browser { library, previewer, soundPack, settings, context };
    phazite::test::TestWindow window { browser, 320, 700 };
    std::vector<phazite::LibraryItem> placed;
};
} // namespace

TEST_CASE ("A loop playing stops at a click on it, a one-shot plays again, and starting or stopping the song stops either")
{
    BrowserScreen screen;
    phazite::test::Mouse mouse (screen.browser.getTree());
    const auto click = [&] (const char* row)
    {
        mouse.click (screen.getRow (row).getCentre());
        phazite::test::dispatchPendingMessages();
    };

    // A loop, in time with the song, plays until it is clicked again; then it plays again.
    click ("Loops");
    click ("Break 120 BPM");
    REQUIRE (screen.previewer.isPlaying());
    CHECK (screen.previewer.isInTime());
    click ("Break 120 BPM");
    CHECK_FALSE (screen.previewer.isPlaying());
    click ("Break 120 BPM");
    CHECK (screen.previewer.isPlaying());

    // The song started: it stops.
    phazite::playOrStop (*screen.song);
    CHECK (phazite::test::runTimersUntil ([&screen] { return ! screen.previewer.isPlaying(); }));

    // One started while the song plays plays on, until the song stops.
    click ("Break 120 BPM");
    phazite::test::runTimersUntil ([] { return false; }, 300); // an absence: the timers run, and a stop would come at their first tick
    CHECK (screen.previewer.isPlaying());
    phazite::playOrStop (*screen.song);
    CHECK (phazite::test::runTimersUntil ([&screen] { return ! screen.previewer.isPlaying(); }));

    // A one-shot clicked again plays again from its start.
    click ("Drums");
    click ("Kick");
    REQUIRE (screen.previewer.isPlaying());
    click ("Kick");
    CHECK (screen.previewer.isPlaying());
    CHECK (screen.previewer.getFile().getFileName() == juce::String ("Kick.wav"));
}

TEST_CASE ("A loop playing stops when what holds the browser hides it, though the browser itself stays visible")
{
    // Known bug 109: hiding the left panel, which holds the browser, left a looping preview playing with nothing in view to
    // stop it.
    BrowserScreen screen;
    phazite::test::Mouse mouse (screen.browser.getTree());

    for (const auto* row : { "Loops", "Break 120 BPM" })
    {
        mouse.click (screen.getRow (row).getCentre());
        phazite::test::dispatchPendingMessages();
    }

    REQUIRE (screen.previewer.isPlaying());
    CHECK (screen.browser.isTicking());

    // Its window hidden, as the left panel is: the browser's own flag doesn't change. It stops at once, and its timer rests
    // until it is seen again.
    screen.window.setVisible (false);
    CHECK (screen.browser.isVisible());
    CHECK_FALSE (screen.previewer.isPlaying());
    CHECK_FALSE (screen.browser.isTicking());

    screen.window.setVisible (true);
    CHECK (screen.browser.isTicking());
}

TEST_CASE ("The sound selected shows under the tree: its waveform, whether it is a loop, how long it lasts and its format")
{
    BrowserScreen screen;
    phazite::test::Mouse mouse (screen.browser.getTree());
    const auto click = [&] (const char* row)
    {
        mouse.click (screen.getRow (row).getCentre());
        phazite::test::dispatchPendingMessages();
    };

    // A folder: nothing.
    click ("Loops");
    CHECK_FALSE (screen.browser.getSoundView().isVisible());

    // A loop of 4 seconds at 120 BPM: two bars; the tree makes room for it.
    click ("Break 120 BPM");
    REQUIRE (screen.browser.getSoundView().isVisible());
    auto details = screen.browser.getSoundView().getDetails();
    CHECK (details.startsWith ("Loop"));
    CHECK (details.contains ("120 BPM"));
    CHECK (details.contains ("2 bars"));
    CHECK (details.contains ("4.00 s"));
    CHECK (details.contains ("kHz"));
    CHECK (screen.browser.getTree().getBottom() <= screen.browser.getSoundView().getY());

    // A kick: a one-shot, to the hundredth of a second.
    click ("Drums");
    click ("Kick");
    details = screen.browser.getSoundView().getDetails();
    CHECK (details.startsWith ("One-shot"));
    CHECK (details.contains ("0.30 s"));
}

TEST_CASE ("The sound selected shows its waveform from its start to its end, an MP3's at a low rate too")
{
    // Two seconds at 24 kHz, silent until the last half second. JUCE's own reader takes such a file for twice as long.
    phazite::test::TemporaryFolder temp;
    constexpr double sampleRate = 24000.0;
    juce::AudioBuffer<float> sound (2, 48000);
    sound.clear();

    for (int i = 36000; i < sound.getNumSamples(); ++i)
        for (int channel = 0; channel < 2; ++channel)
            sound.setSample (channel, i, 0.8f * (float) std::sin (0.1 * i));

    phazite::LibraryItem item;
    item.kind = phazite::LibraryItem::Kind::sound;
    item.file = temp.folder.getChildFile ("Late.mp3");
    const auto writer = phazite::Mp3Writer::create (item.file, sampleRate, 64);
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    REQUIRE (writer->finish());

    phazite::ui::SoundView view;
    view.setSize (240, 120);
    view.show (item);
    CHECK (view.getDetails().contains ("2.00 s"));

    // How much of a column of the view the waveform fills, some way along it.
    const auto getInk = [&view] (double along)
    {
        const auto picture = view.createComponentSnapshot (view.getLocalBounds(), false, 1.0f);
        const auto x = juce::roundToInt (along * view.getWidth());
        int inked = 0;

        for (int y = 0; y < picture.getHeight(); ++y)
            inked += picture.getPixelAt (x, y) == phazite::ui::getPalette (view).accent ? 1 : 0;

        return inked;
    };

    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return getInk (0.9) > view.getHeight() / 3; })); // its levels are read
    CHECK (getInk (0.8) > view.getHeight() / 3);

    for (const auto along : { 0.1, 0.4, 0.45, 0.6, 0.7 })
    {
        INFO (along);
        CHECK (getInk (along) <= 4); // a line for each channel
    }
}

TEST_CASE ("The browser shows its places, plays a sound when clicked, and Enter puts it into the song")
{
    BrowserScreen screen;

    // Sounds are open at first, with Phazite Sounds' folders.
    CHECK (screen.getRows()
           == juce::StringArray { "Favorites", "Recent", "Collections", "Sounds", "Drums", "Loops", "Get More Sound Packs...",
                                  "Instruments", "Effects", "Track Presets", "Add Folder..." });

    // One click opens a folder; a click on a sound plays it.
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages(); // the tree shows the rows of a folder it opens
    CHECK (screen.getRows().contains ("Kick"));

    mouse.click (screen.getRow ("Kick").getCentre());
    CHECK (screen.previewer.getFile().getFileName() == juce::String ("Kick.wav"));
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Kick"));

    // The arrow keys move through the sounds, and play each.
    screen.window.pressKey (downKey);
    CHECK (screen.previewer.getFile().getFileName() == juce::String ("Snare.wav"));

    // Enter puts the sound into the song, and Recent lists it once its import has put it there (the playlist says so).
    screen.window.pressKey (returnKey);
    REQUIRE (screen.placed.size() == 1);
    CHECK (screen.placed[0].name == juce::String ("Snare"));
    CHECK (screen.library.getRecent().empty());
    screen.browser.notePlaced (screen.placed[0].file);
    REQUIRE (! screen.library.getRecent().empty());
    CHECK (screen.library.getRecent()[0].name == juce::String ("Snare"));

    // Esc stops the sound.
    screen.window.pressKey (escapeKey);
    CHECK_FALSE (screen.previewer.isPlaying());

    // A folder's sound dragged into the song and dropped there is noted too.
    auto kick = screen.library.findItem (screen.soundPack.getFolder().getChildFile ("Drums/Kick.wav").getFullPathName());
    REQUIRE (kick.has_value());
    const auto description = phazite::ui::toDragDescription (*kick);
    screen.browser.dragOperationEnded ({ description, &screen.browser, {} }); // dropped where nothing took it
    CHECK (screen.library.getRecent()[0].name == juce::String ("Snare"));
    phazite::ui::markPlaced (description);
    screen.browser.dragOperationEnded ({ description, &screen.browser, {} });
    CHECK (screen.library.getRecent()[0].name == juce::String ("Kick"));
}

TEST_CASE ("The browser's search finds sounds and devices, and the star keeps favorites")
{
    BrowserScreen screen;
    auto& search = screen.browser.getSearchField();

    // The rows once a search has run: a text field tells of changes asynchronously, and the search runs in the background
    // (known bug 128), its results posted to the message thread.
    const auto rowsFor = [&screen, &search] (const juce::String& query, const juce::StringArray& expected)
    {
        search.setText (query, true);
        phazite::test::dispatchMessagesUntil ([&screen, &expected] { return screen.getRows() == expected; });
        return screen.getRows();
    };

    CHECK (rowsFor ("break", { "Break 120 BPM, 120 BPM" }) == juce::StringArray { "Break 120 BPM, 120 BPM" });
    CHECK (rowsFor ("reverb", { "Reverb, Effect" }) == juce::StringArray { "Reverb, Effect" });
    CHECK (rowsFor ("nothing is called this", { "Nothing matches \"nothing is called this\"" })
           == juce::StringArray { "Nothing matches \"nothing is called this\"" });

    // Without a search, the places are back as they were.
    search.setText ({}, true);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getRows().contains ("Drums"));

    // A click on the far right of a row selects it, but doesn't star it.
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages(); // the tree shows the rows of a folder it opens
    auto kick = screen.getRow ("Kick");
    mouse.click ({ kick.getRight() - 12, kick.getCentreY() });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Kick"));
    CHECK_FALSE (screen.library.isFavorite (*screen.browser.getSelectedItem()));

    // Its star then makes it a favorite, which Favorites shows.
    mouse.click ({ kick.getRight() - 12, kick.getCentreY() });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.library.isFavorite (*screen.browser.getSelectedItem()));

    mouse.click (screen.getRow ("Favorites").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getRows()[1] == juce::String ("Kick, favorite"));

    // Its star there takes it out again.
    kick = screen.getRow ("Kick");
    mouse.click ({ kick.getRight() - 12, kick.getCentreY() });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.library.getFavorites().empty());
    CHECK (screen.getRows()[1].startsWith ("Nothing yet"));
}

TEST_CASE ("Performance gate: a key typed in the browser's search looks through none of the library on the message thread")
{
    BrowserScreen screen;
    auto& search = screen.browser.getSearchField();
    const auto before = phazite::Library::getItemsSearchedOnMessageThread();

    // Each key's search runs in the background, and its rows come once it is done (known bug 128).
    for (const auto* typed : { "b", "br", "bre", "brea", "break" })
        search.setText (typed, true);

    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Break 120 BPM, 120 BPM"); }));
    CHECK (phazite::Library::getItemsSearchedOnMessageThread() == before);
}

namespace
{
// How many rows are called so.
int countOf (const juce::StringArray& rows, const juce::String& name)
{
    return (int) std::count (rows.begin(), rows.end(), name);
}

// How many folders say they are being read: those whose drive hasn't answered for a few seconds say so instead.
int countReading (const juce::StringArray& rows)
{
    return countOf (rows, "Reading this folder...") + countOf (rows, "This drive isn't answering...");
}

// Until the folders being read for the browser are read, and what came of them is shown.
void waitForFolders (BrowserScreen& screen)
{
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen]
        { return ! screen.library.isReadingFolders() && ! screen.browser.isReadingFolders() && ! screen.browser.isWaitingForRows(); }));
    phazite::test::dispatchPendingMessages(); // what a read posted as it ended
}
} // namespace

TEST_CASE ("Performance gate: a folder opened in the browser reads no folder from the disk on the message thread")
{
    // Opening a place or a folder read it from the disk on the message thread (Library::listFolder()): a folder of tens of
    // thousands of files, or one on a network drive slow to wake, held the window. A folder of a place the index walked
    // whole comes from the index; any other is read on a listing thread.
    BrowserScreen screen;
    const auto before = phazite::Library::getFileQueriesOnMessageThread();

    for (const auto fromIndex : { true, false })
    {
        CAPTURE (fromIndex);
        screen.library.setListsFromIndex (fromIndex);
        auto& tree = screen.browser.getTree();
        phazite::test::Mouse mouse (tree);

        // Sounds, open at first: closed and opened again; then its Drums folder.
        mouse.click (screen.getRow ("Sounds").getCentre());
        phazite::test::dispatchPendingMessages();
        mouse.click (screen.getRow ("Sounds").getCentre());
        waitForFolders (screen);
        REQUIRE (screen.getRows().contains ("Drums"));
        mouse.click (screen.getRow ("Drums").getCentre());
        waitForFolders (screen);
        CHECK (screen.getRows().contains ("Kick"));
        CHECK (screen.getRows().contains ("Snare"));

        mouse.click (screen.getRow ("Drums").getCentre()); // closed again, for the next round
        phazite::test::dispatchPendingMessages();
    }

    CHECK (phazite::Library::getFileQueriesOnMessageThread() == before); // the folders opened: none

    // Favorites, Recent and a collection: each member asked of the disk once, whether it is there (the user's own lists,
    // bounded by them); what it is, from the index.
    const auto kick = screen.library.findItem (screen.soundPack.getFolder().getChildFile ("Drums/Kick.wav").getFullPathName());
    REQUIRE (kick.has_value());
    screen.library.setFavorite (*kick, true);
    screen.library.noteUsed (*kick);
    screen.library.setInCollection (*kick, screen.library.addCollection ("Mine"), true);
    const phazite::BrowserModel model { screen.library, screen.soundPack };
    const auto queries = phazite::Library::getFileQueriesOnMessageThread();
    CHECK (model.getContents ({ phazite::BrowserPlace::Kind::favorites, "Favorites", {} }).items.size() == 1);
    CHECK (model.getContents ({ phazite::BrowserPlace::Kind::recent, "Recent", {} }).items.size() == 1);
    CHECK (model.getContents ({ phazite::BrowserPlace::Kind::collection, "Mine", {} }).items.size() == 1);
    CHECK (phazite::Library::getFileQueriesOnMessageThread() - queries == 3);
    screen.library.setListsFromIndex (true);
}

TEST_CASE (
    "A folder whose drive doesn't answer says it is being read, holds up neither the search nor its keys, and a key waits for its rows alone")
{
    // Its read held on its listing thread, as a network drive that is slow to wake holds it.
    BrowserScreen screen;
    screen.library.setListsFromIndex (false);
    const auto drums = screen.soundPack.getFolder().getChildFile ("Drums");
    const phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, { drums });

    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getRows().contains ("Reading this folder..."));
    CHECK (screen.browser.isReadingFolders());
    CHECK_FALSE (screen.browser.isWaitingForRows()); // the search's and the filters' rows: none to come

    // Down from the search field acts at once, on the search's rows, as the folder's read is held.
    auto& search = screen.browser.getSearchField();
    search.grabKeyboardFocus();
    search.setText ("snare", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Snare"); }));
    screen.window.pressKey (downKey);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Snare"));
    search.setText ({}, true);
    phazite::test::dispatchPendingMessages();

    // Enter on the folder being read waits for its rows; a click elsewhere first drops it: it never acts on what is
    // selected then.
    mouse.click (screen.getRow ("Drums").getCentre()); // closed
    mouse.click (screen.getRow ("Drums").getCentre()); // opened: read again, held
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.browser.isReadingFolders());
    tree.grabKeyboardFocus();
    screen.window.pressKey (returnKey);
    mouse.click (screen.getRow ("Recent").getCentre()); // something else first
    held.letGo();
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Kick"));                                  // Drums open
    CHECK (screen.getRows().contains ("What you put into the song shows here")); // Recent open still: no Enter closed it
}

TEST_CASE ("A key waits for the rows of a folder being read only a moment: later, it is dropped")
{
    BrowserScreen screen;
    screen.library.setListsFromIndex (false);
    const auto drums = screen.soundPack.getFolder().getChildFile ("Drums");
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, { drums });

    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages();
    tree.grabKeyboardFocus();
    screen.window.pressKey (downKey); // on Drums, being read

    clock.advance (5000.0); // a drive that took five seconds to wake
    held.letGo();
    waitForFolders (screen);
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Drums")); // not moved on by a key five seconds old
}

TEST_CASE (
    "A folder whose drive doesn't answer takes one listing thread: reopened and looked at again, it joins its read, and other folders open")
{
    // A dead drive's folder opened again and again, and looked at again, each joining the one read in flight; four user
    // folders, each a root of its own, open meanwhile.
    phazite::test::TemporaryFolder others;
    juce::StringArray folders;

    for (int i = 0; i < 4; ++i)
    {
        const auto folder = others.folder.getChildFile ("Other " + juce::String (i));
        phazite::test::writeSound (folder.getChildFile ("Hat " + juce::String (i) + ".wav"), 0.1);
        folders.add (folder.getFullPathName());
    }

    BrowserScreen screen (folders);
    screen.library.setListsFromIndex (false);
    const auto drums = screen.soundPack.getFolder().getChildFile ("Drums");
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, { drums });

    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages();

    for (int i = 0; i < 10; ++i)
    {
        mouse.click (screen.getRow ("Drums").getCentre()); // closed
        mouse.click (screen.getRow ("Drums").getCentre()); // opened again
        clock.advance (6000.0);
        screen.browser.lookAgainAtOpenFolders (false);
        phazite::test::dispatchPendingMessages();
    }

    for (int i = 0; i < 4; ++i)
    {
        CAPTURE (i);
        mouse.click (screen.getRow ("Other " + juce::String (i)).getCentre());
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen, i] { return screen.getRows().contains ("Hat " + juce::String (i)); }));
    }

    CHECK (held.countHeldReads() == 1); // Drums once: the others joined it (the root's other folders read beside it, once it was stuck)
    CHECK (countReading (screen.getRows()) == 1);
}

TEST_CASE ("Folders open within a folder still being read open again once it is in: as the browser is made again, and through a filter")
{
    phazite::test::TemporaryFolder temp;
    phazite::SoundPack soundPack { writeSoundPack (temp.folder) };
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, soundPack.getFolder());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    const auto rowsOf = [] (phazite::ui::Browser& browser) { return ::getRows (browser); };

    // Drums opened within Sounds; the browser goes, keeping what is open.
    {
        phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
        phazite::test::TestWindow window { browser, 320, 700 };
        phazite::test::dispatchPendingMessages();
        phazite::test::Mouse mouse (browser.getTree());
        mouse.click (getRow (browser, "Drums").getCentre());
        phazite::test::dispatchPendingMessages();
        REQUIRE (rowsOf (browser).contains ("Kick"));
    }

    // Made again, every folder read held: Sounds says it is being read; once let go, Drums is open within it.
    library.setListsFromIndex (false);
    phazite::test::HeldReads held (library);
    phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
    phazite::test::TestWindow window { browser, 320, 700 };
    phazite::test::dispatchPendingMessages();
    CHECK (rowsOf (browser).contains ("Reading this folder..."));
    held.letGo();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isReadingFolders() && rowsOf (browser).contains ("Kick"); }));

    // A filter set and taken away, the reads held again: the folders open before it open again once read.
    std::optional<juce::PopupMenu> menu;
    browser.getFilterBar().askMenu (phazite::ui::FilterBar::Filter::loops, [&menu] (juce::PopupMenu made) { menu = std::move (made); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&menu] { return menu.has_value(); }));
    REQUIRE (phazite::test::runMenuItem (*menu, { "Loops" }));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isWaitingForRows(); }));

    phazite::test::HeldReads heldAgain (library);
    phazite::test::Mouse clear (browser.getFilterBar().getClearButton());
    clear.click (browser.getFilterBar().getClearButton().getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    heldAgain.letGo();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isReadingFolders() && rowsOf (browser).contains ("Kick"); }));
    library.setListsFromIndex (true);
}

TEST_CASE ("Folders open within a folder still being read as the index changes open once it is in")
{
    phazite::test::TemporaryFolder temp;
    phazite::SoundPack soundPack { writeSoundPack (temp.folder) };
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, soundPack.getFolder());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());

    // Drums opened within Sounds; the browser goes, keeping what is open.
    {
        phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
        phazite::test::TestWindow window { browser, 320, 700 };
        phazite::test::dispatchPendingMessages();
        phazite::test::Mouse mouse (browser.getTree());
        mouse.click (getRow (browser, "Drums").getCentre());
        phazite::test::dispatchPendingMessages();
        REQUIRE (getRows (browser).contains ("Kick"));
    }

    // Made again, every folder read held; the index changes meanwhile, which lists the folders being read again.
    library.setListsFromIndex (false);
    phazite::test::HeldReads held (library);
    phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
    phazite::test::TestWindow window { browser, 320, 700 };
    phazite::test::dispatchPendingMessages();
    REQUIRE (getRows (browser).contains ("Reading this folder..."));
    library.noteDevicesChanged();
    phazite::test::dispatchPendingMessages(); // the index's change told
    CHECK (getRows (browser).contains ("Reading this folder..."));

    held.letGo();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isReadingFolders() && getRows (browser).contains ("Kick"); }));
    library.setListsFromIndex (true);
}

TEST_CASE ("The browser gone while filters are set opens the folders open before them the next time")
{
    phazite::test::TemporaryFolder temp;
    phazite::SoundPack soundPack { writeSoundPack (temp.folder) };
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, soundPack.getFolder());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());

    // Drums opened within Sounds, then the Loops filter set, under which places list sounds alone; the browser goes.
    {
        phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
        phazite::test::TestWindow window { browser, 320, 700 };
        phazite::test::dispatchPendingMessages();
        phazite::test::Mouse mouse (browser.getTree());
        mouse.click (getRow (browser, "Drums").getCentre());
        phazite::test::dispatchPendingMessages();
        REQUIRE (getRows (browser).contains ("Kick"));

        std::optional<juce::PopupMenu> menu;
        browser.getFilterBar().askMenu (phazite::ui::FilterBar::Filter::loops, [&menu] (juce::PopupMenu made) { menu = std::move (made); });
        REQUIRE (phazite::test::dispatchMessagesUntil ([&menu] { return menu.has_value(); }));
        REQUIRE (phazite::test::runMenuItem (*menu, { "Loops" }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isWaitingForRows(); }));
        REQUIRE_FALSE (getRows (browser).contains ("Kick"));
    }

    // Made again, without filters: Drums open within Sounds.
    phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
    phazite::test::TestWindow window { browser, 320, 700 };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isReadingFolders(); }));
    CHECK (getRows (browser).contains ("Kick"));
}

TEST_CASE ("A file added to an indexed folder from outside shows as the folder opens, and search and the filters find it; one removed goes")
{
    // An indexed folder opens from the index at once, and is read from the disk all the same: what changed outside Phazite
    // (Explorer, another program bouncing a sample into the folder) shows, and the index is patched for search and filters.
    BrowserScreen screen;
    const auto before = phazite::Library::getFileQueriesOnMessageThread();
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    const auto drums = screen.soundPack.getFolder().getChildFile ("Drums");

    // Nothing changed: the folder's rows, made once, and none made again as its read finds the same.
    auto made = phazite::ui::Browser::countRowsMade();
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getRows().contains ("Kick")); // from the index, at once
    waitForFolders (screen);
    CHECK (phazite::ui::Browser::countRowsMade() - made == 2); // Kick and Snare
    mouse.click (screen.getRow ("Drums").getCentre());         // closed
    phazite::test::dispatchPendingMessages();

    // A clap added, a snare removed, outside: opened again, the index's rows first, then what the folder holds now.
    phazite::test::writeSound (drums.getChildFile ("Clap.wav"), 0.2);
    REQUIRE (drums.getChildFile ("Snare.wav").deleteFile());
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Clap"));
    CHECK_FALSE (screen.getRows().contains ("Snare"));
    CHECK (screen.getRows().contains ("Kick"));

    // Search finds it, and the Type filter counts it; the snare is gone from both.
    const phazite::BrowserModel model { screen.library, screen.soundPack };
    CHECK (model.countSoundsOfType ("Clap") == 1);
    CHECK (model.countSoundsOfType ("Snare") == 0);
    screen.browser.getSearchField().setText ("clap", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Clap"); }));
    screen.browser.getSearchField().setText ("snare", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.browser.isWaitingForRows(); }));
    CHECK_FALSE (screen.getRows().contains ("Snare"));
    screen.browser.getSearchField().setText ({}, true);
    phazite::test::dispatchPendingMessages();

    CHECK (phazite::Library::getFileQueriesOnMessageThread() == before);
}

TEST_CASE ("Two folders changed outside at once are both found by search: neither patch is lost to the other")
{
    BrowserScreen screen;
    phazite::test::HeldClock clock;
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    mouse.click (screen.getRow ("Loops").getCentre());
    waitForFolders (screen);

    const auto pack = screen.soundPack.getFolder();
    phazite::test::writeSound (pack.getChildFile ("Drums/Clap.wav"), 0.2);
    phazite::test::writeSound (pack.getChildFile ("Loops/Groove 100 BPM.wav"), 0.5);
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Clap"));
    CHECK (screen.getRows().contains ("Groove 100 BPM, 100 BPM"));

    for (const auto* word : { "clap", "groove" })
    {
        CAPTURE (word);
        screen.browser.getSearchField().setText (word, true);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.browser.isWaitingForRows(); }));
        CHECK (screen.getRows().size() >= 1);
        CHECK_FALSE (screen.getRows()[0].startsWith ("Nothing matches"));
    }
}

TEST_CASE ("Open folders looked at again keep their selection and their open folders, show what came, and make no row where nothing did")
{
    // As the browser takes the keys again, or Phazite comes to the front: the open folders read again, what changed brought
    // up to date in place; at most once in a few seconds.
    BrowserScreen screen;
    phazite::test::HeldClock clock;
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    mouse.click (screen.getRow ("Kick").getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.browser.getSelectedItem().has_value());
    REQUIRE (screen.browser.getSelectedItem()->name == juce::String ("Kick"));

    // Nothing changed: nothing made, and nothing read again so soon.
    const auto made = phazite::ui::Browser::countRowsMade();
    screen.browser.lookAgainAtOpenFolders (false);
    CHECK_FALSE (screen.library.isReadingFolders());
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    CHECK (phazite::ui::Browser::countRowsMade() == made);

    // A sound added beside Drums, and one named as the kick in another format: their rows alone, each once, in place; Drums
    // open still, Kick selected still.
    phazite::test::writeSound (screen.soundPack.getFolder().getChildFile ("Zap.wav"), 0.2);
    REQUIRE (screen.soundPack.getFolder()
                 .getChildFile ("Drums/Kick.wav")
                 .copyFileTo (screen.soundPack.getFolder().getChildFile ("Drums/Kick.flac")));
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Zap"));
    CHECK (phazite::ui::Browser::countRowsMade() - made == 2);
    CHECK (screen.getRows().contains ("Kick"));
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Kick"));

    // Again, with nothing new: the two kicks stay as they are, none made twice.
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    CHECK (phazite::ui::Browser::countRowsMade() - made == 2);
    CHECK (countOf (screen.getRows(), "Kick") == 2);
}

TEST_CASE ("Open folders changed outside while the browser couldn't be seen show what came as it is seen again")
{
    // Its timer, which hears Phazite come to the front, rests while it can't be seen: the left panel closed, files added in
    // Explorer, the panel opened again.
    BrowserScreen screen;
    phazite::test::HeldClock clock; // which doesn't move: the look as it is seen is the one that finds the new sound
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    REQUIRE_FALSE (screen.getRows().contains ("Clap"));

    screen.window.setVisible (false);
    phazite::test::writeSound (screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav"), 0.2);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.library.isReadingFolders());

    screen.window.setVisible (true);
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Clap"));
}

TEST_CASE ("The search taken away shows the places as they were, their folders open and their row selected; the same words again, "
           "their results as they were")
{
    BrowserScreen screen;
    phazite::test::Mouse mouse (screen.browser.getTree());
    const auto selected = [&screen]
    { return screen.browser.getSelectedItem().has_value() ? screen.browser.getSelectedItem()->name : juce::String ("none"); };
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    mouse.click (screen.getRow ("Kick").getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (selected() == juce::String ("Kick"));

    // A search, a row of its results selected.
    auto& search = screen.browser.getSearchField();
    search.setText ("snare", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.browser.isWaitingForRows(); }));
    REQUIRE (screen.getRows().contains ("Snare"));
    CHECK (selected() == juce::String ("none"));
    mouse.click (screen.getRow ("Snare").getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (selected() == juce::String ("Snare"));

    // Its words taken away: the places, Drums open, Kick selected.
    search.setText ({}, true);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getRows().contains ("Kick"));
    CHECK (selected() == juce::String ("Kick"));

    // The same words again: their results, Snare selected.
    search.setText ("snare", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.browser.isWaitingForRows(); }));
    CHECK (selected() == juce::String ("Snare"));
}

TEST_CASE ("A place listed anew selects again the row selected in it once its folder's rows are in, without playing it")
{
    // Favorites, holding Drums, open, and Kick in it selected; then a favorite added from a row's menu, which lists Favorites
    // anew, Drums's read held as a drive asleep holds it.
    BrowserScreen screen;
    waitForFolders (screen);
    const auto pack = screen.soundPack.getFolder();
    const auto drums = pack.getChildFile ("Drums");

    for (int i = 1; i <= 40; ++i) // enough rows under Kick for the view to scroll
        phazite::test::writeSound (drums.getChildFile ("Tom " + juce::String (i).paddedLeft ('0', 2) + ".wav"), 0.05 + 0.001 * i);

    screen.library.setFavorite (screen.library.makeFileItem (drums, pack), true);
    const auto addToFavorites = [&screen, &pack] (const juce::String& path)
    {
        const auto menu = screen.browser.getItemMenu (screen.library.makeFileItem (pack.getChildFile (path), pack), false);

        for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
            if (item.getItem().text.endsWith ("Favorites") && item.getItem().action != nullptr)
                item.getItem().action();
    };

    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Favorites").getCentre());
    waitForFolders (screen);
    mouse.click (screen.getRow ("Drums").getCentre()); // the first: Favorites' own
    waitForFolders (screen);
    mouse.click (screen.getRow ("Kick").getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.browser.getSelectedItem().has_value());
    REQUIRE (screen.browser.getSelectedItem()->file == drums.getChildFile ("Kick.wav"));
    screen.previewer.stop();
    REQUIRE (screen.getRows().contains ("Tom 40"));
    tree.getViewport()->setViewPosition (0, 120);
    const auto scrolled = tree.getViewport()->getViewPositionY();
    REQUIRE (scrolled == 120);

    {
        screen.library.setListsFromIndex (false);
        phazite::test::HeldReads held (screen.library, { drums });
        addToFavorites ("Loops/Break 120 BPM.wav");
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Reading this folder..."); }));
        CHECK (tree.getNumSelectedItems() == 0);

        // Its rows in: Kick selected again, as the keys' row, its folder open, the view where it was, and nothing played.
        held.letGo();
        waitForFolders (screen);
        REQUIRE (screen.browser.getSelectedItem().has_value());
        CHECK (screen.browser.getSelectedItem()->file == drums.getChildFile ("Kick.wav"));
        CHECK (screen.getRows().contains ("Break 120 BPM, 120 BPM, favorite")); // the favorite added
        CHECK (tree.getViewport()->getViewPositionY() == scrolled);
        CHECK_FALSE (screen.previewer.isPlaying());
    }

    // The kick gone from the disk as Favorites is listed anew: nothing selected.
    REQUIRE (drums.getChildFile ("Kick.wav").deleteFile());
    addToFavorites ("Loops/Break 120 BPM.wav"); // taken out again
    phazite::test::dispatchPendingMessages();   // Favorites listed anew, later (Browser::refreshPlace())
    waitForFolders (screen);
    CHECK_FALSE (screen.getRows().contains ("Kick"));
    CHECK (tree.getNumSelectedItems() == 0);
    CHECK_FALSE (screen.previewer.isPlaying());
    screen.library.setListsFromIndex (true);
}

TEST_CASE ("The places shown anew keep the row selected: a user's folder removed, and the index changed while filters are set")
{
    // Two of the user's folders; Kick, in Sounds' Drums, selected.
    phazite::test::TemporaryFolder others;
    const auto mine = others.folder.getChildFile ("Mine"), theirs = others.folder.getChildFile ("Theirs");
    phazite::test::writeSound (mine.getChildFile ("Clap.wav"), 0.2);
    phazite::test::writeSound (theirs.getChildFile ("Rim.wav"), 0.2);
    BrowserScreen screen ({ mine.getFullPathName(), theirs.getFullPathName() });
    waitForFolders (screen);
    const auto selected = [&screen]
    { return screen.browser.getSelectedItem().has_value() ? screen.browser.getSelectedItem()->name : juce::String ("none"); };

    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    mouse.click (screen.getRow ("Kick").getCentre());
    phazite::test::dispatchPendingMessages();
    screen.previewer.stop();
    REQUIRE (selected() == juce::String ("Kick"));

    // A folder removed from its menu: the places made anew, Kick selected still, nothing played.
    const auto menu = screen.browser.getItemMenu (screen.library.makeFileItem (theirs, theirs), true);

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
        if (item.getItem().text == juce::String ("Remove from the Browser"))
            item.getItem().action();

    waitForFolders (screen);
    REQUIRE_FALSE (screen.getRows().contains ("Theirs"));
    CHECK (selected() == juce::String ("Kick"));
    CHECK_FALSE (screen.previewer.isPlaying());

    // Loops alone, the loop selected; the index changes, which lists the places again with the filter: selected still.
    phazite::BrowserFilters loops;
    loops.loops = true;
    screen.browser.setFilters (loops);
    waitForFolders (screen);

    if (! screen.getRows().joinIntoString ("|").contains ("Break 120 BPM"))
    {
        mouse.click (screen.getRow ("Sounds").getCentre()); // its place opened
        waitForFolders (screen);
    }

    mouse.click (screen.getRow ("Break 120 BPM").getCentre());
    phazite::test::dispatchPendingMessages();
    screen.previewer.stop();
    REQUIRE (selected() == juce::String ("Break 120 BPM"));

    screen.library.noteDevicesChanged();
    phazite::test::dispatchPendingMessages(); // the index's change told
    waitForFolders (screen);
    CHECK (selected() == juce::String ("Break 120 BPM"));
    CHECK_FALSE (screen.previewer.isPlaying());
}

TEST_CASE ("A row the mouse holds stays under it whatever is to be listed meanwhile, which is once it is let go")
{
    // The library's thread waits where it is told to: what it finds then comes only while a row is held.
    BrowserScreen screen;
    auto& browser = screen.browser;
    auto& tree = browser.getTree();
    const auto going = std::make_shared<std::atomic<bool>> (true);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    screen.library.setBeforeSearch (
        [going]
        {
            while (! going->load())
                juce::Thread::sleep (1);
        });

    const auto use = [&] (const juce::String& path) { browser.notePlaced (screen.soundPack.getFolder().getChildFile (path)); };
    const auto waitForRows = [&]
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isHoldingBack() && ! screen.library.isIndexing(); }));
        waitForFolders (screen);
    };

    // Presses the first row of that name, and lets what is to be listed come: no row is made meanwhile, and what JUCE hears the
    // mouse through is there still, without which no drag starts, and one under way ends with nothing dropped. Then lets it go.
    phazite::test::Mouse mouse (tree);
    const auto hold = [&] (const juce::String& name, const std::function<void()>& meanwhile)
    {
        INFO (name);
        mouse.press (screen.getRow (name).getCentre());
        const auto made = phazite::ui::Browser::countRowsMade();
        const auto isMade = [made] { return phazite::ui::Browser::countRowsMade() != made; };
        meanwhile();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return browser.isHoldingBack() || isMade(); }));
        phazite::test::dispatchPendingMessages();
        CHECK_FALSE (isMade());
        CHECK (juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse() != nullptr);
        screen.window.paintEverything (juce::SoftwareImageType()); // reads the row held

        mouse.release();
        waitForRows();
        CHECK (isMade());
        mouse.pause();
        screen.previewer.stop();
    };

    // Recent, as a sound dropped before comes into the song: its row goes above those there.
    mouse.click (screen.getRow ("Recent").getCentre());
    use ("Drums/Kick.wav");
    use ("Drums/Snare.wav");
    phazite::test::dispatchPendingMessages();
    hold ("Kick", [&] { use ("Loops/Break 120 BPM.wav"); });
    CHECK (screen.getRows()[screen.getRows().indexOf ("Recent") + 1].startsWith ("Break 120 BPM"));

    // With a filter set, every place: asked for while the row is held, and just before, the places coming while it is.
    phazite::BrowserFilters oneShots;
    oneShots.loops = false;
    browser.setFilters (oneShots);
    waitForRows();
    hold ("Kick", [&] { use ("Drums/Snare.wav"); });
    *going = false;
    use ("Drums/Kick.wav");
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isWaitingForRows());
    hold ("Kick", [&] { *going = true; });

    // The results of the newest words typed, those before still showing.
    browser.setFilters ({});
    browser.getSearchField().setText ("ki", true);
    phazite::test::dispatchPendingMessages();
    waitForRows();
    *going = false;
    browser.getSearchField().setText ("kick", true);
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isWaitingForRows());
    hold ("Kick", [&] { *going = true; });

    // Every place, as a sound pack comes or goes.
    browser.getSearchField().setText ({}, true);
    phazite::test::dispatchPendingMessages();
    waitForRows();
    const auto rows = screen.getRows();
    hold ("Kick", [&] { browser.packChanged (screen.soundPack); });
    CHECK (screen.getRows() == rows);

    // What was added in Explorer to the folder it is in, which is looked at again as Phazite comes to the front, perhaps by the
    // very press.
    const auto drums = screen.soundPack.getFolder().getChildFile ("Drums");
    mouse.click (screen.getRow ("Recent").getCentre()); // closed: Drums' own Kick is the first
    mouse.click (screen.getRow ("Loops").getCentre());
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForRows();
    phazite::test::writeSound (drums.getChildFile ("Clap.wav"), 0.2);
    hold ("Kick", [&] { browser.lookAgainAtOpenFolders (true); });
    CHECK (screen.getRows().contains ("Clap"));

    // A folder above it, opened before and slow to read.
    mouse.click (screen.getRow ("Drums").getCentre()); // closed
    screen.library.setListsFromIndex (false);          // read from the disk, as one the index hasn't whole
    phazite::test::HeldReads reads (screen.library, { drums });
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isReadingFolders());
    hold ("Break 120 BPM", [&] { reads.letGo(); });
    CHECK (screen.getRows().contains ("Clap"));

    // One that the press itself opens shows its rows at once: they move none that is held.
    mouse.click (screen.getRow ("Drums").getCentre()); // closed
    REQUIRE_FALSE (screen.getRows().contains ("Clap"));
    mouse.pause();
    mouse.press (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    CHECK_FALSE (browser.isHoldingBack());
    CHECK (screen.getRows().contains ("Clap"));
    mouse.release();
    screen.library.setListsFromIndex (true);
}

TEST_CASE ("A folder selected and open that goes from its folder outside leaves nothing selected, and comes back closed and unselected")
{
    BrowserScreen screen;
    phazite::test::HeldClock clock;
    phazite::test::Mouse mouse (screen.browser.getTree());
    const auto fills = screen.soundPack.getFolder().getChildFile ("Drums/Fills");
    phazite::test::writeSound (fills.getChildFile ("Fill.wav"), 0.2);

    // Drums open, looked at again: its Fills folder, opened and selected with a click.
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    REQUIRE (screen.getRows().contains ("Fills"));
    mouse.click (screen.getRow ("Fills").getCentre());
    waitForFolders (screen);
    REQUIRE (screen.getRows().contains ("Fill"));
    REQUIRE (screen.browser.getSelectedItem().has_value());
    REQUIRE (screen.browser.getSelectedItem()->name == juce::String ("Fills"));

    // Taken away in Explorer, and Drums looked at again: gone, nothing selected, Drums open still.
    REQUIRE (fills.deleteRecursively());
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    CHECK_FALSE (screen.getRows().contains ("Fills"));
    CHECK_FALSE (screen.getRows().contains ("Fill"));
    CHECK (screen.getRows().contains ("Kick"));
    CHECK (screen.browser.getTree().getNumSelectedItems() == 0);

    // Back: a new row, closed and not selected.
    phazite::test::writeSound (fills.getChildFile ("Fill.wav"), 0.2);
    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Fills"));
    CHECK_FALSE (screen.getRows().contains ("Fill"));
    CHECK (screen.browser.getTree().getNumSelectedItems() == 0);

    // A filter set and taken away, which opens again the folders open before it: Fills isn't, its row having gone. (Set as
    // its menu sets it: a menu's counts are cancelled by the index's patch for the new sound, which may come later.)
    phazite::BrowserFilters loops;
    loops.loops = true;
    screen.browser.setFilters (loops);
    waitForFolders (screen);
    REQUIRE_FALSE (screen.getRows().contains ("Fills"));
    screen.browser.setFilters ({});
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Fills"));
    CHECK_FALSE (screen.getRows().contains ("Fill"));
}

TEST_CASE ("A folder closed while its rows are being read forgets the folders asked to be open within it")
{
    phazite::test::TemporaryFolder temp;
    phazite::SoundPack soundPack { writeSoundPack (temp.folder) };
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, soundPack.getFolder());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());

    // Drums opened within Sounds; the browser goes, keeping what is open.
    {
        phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
        phazite::test::TestWindow window { browser, 320, 700 };
        phazite::test::dispatchPendingMessages();
        phazite::test::Mouse mouse (browser.getTree());
        mouse.click (getRow (browser, "Drums").getCentre());
        phazite::test::dispatchPendingMessages();
        REQUIRE (getRows (browser).contains ("Kick"));
    }

    // Made again, every folder read held: Sounds, being read, closed by a click, then its read let go and Sounds opened
    // again: Drums closed in it.
    library.setListsFromIndex (false);
    std::optional<phazite::test::HeldReads> held (std::in_place, library);
    phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
    phazite::test::TestWindow window { browser, 320, 700 };
    phazite::test::Mouse mouse (browser.getTree());
    phazite::test::dispatchPendingMessages();
    REQUIRE (getRows (browser).contains ("Reading this folder..."));
    mouse.click (getRow (browser, "Sounds").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (getRows (browser).contains ("Reading this folder..."));
    held.reset();

    mouse.click (getRow (browser, "Sounds").getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! browser.isReadingFolders() && getRows (browser).contains ("Drums"); }));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (getRows (browser).contains ("Kick"));
    library.setListsFromIndex (true);
}

TEST_CASE ("A folder opened while filters are set is closed again as they are taken away")
{
    BrowserScreen screen;
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    const auto isOpen = [&tree] (const juce::String& name)
    {
        for (int i = 0; i < tree.getNumRowsInTree(); ++i)
            if (auto* item = tree.getItemOnRow (i); item->getAccessibilityName().upToFirstOccurrenceOf (",", false, false) == name)
                return item->isOpen();

        return false;
    };

    // Drums open within Sounds, then Sounds closed; the Loops filter set, and Sounds opened under it.
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    mouse.click (screen.getRow ("Sounds").getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (isOpen ("Sounds"));

    phazite::BrowserFilters loops;
    loops.loops = true;
    screen.browser.setFilters (loops);
    waitForFolders (screen);
    mouse.click (screen.getRow ("Sounds").getCentre());
    waitForFolders (screen);
    REQUIRE (isOpen ("Sounds"));

    // Taken away: Sounds closed, as it was before them.
    screen.browser.setFilters ({});
    waitForFolders (screen);
    CHECK_FALSE (isOpen ("Sounds"));
    CHECK_FALSE (screen.getRows().contains ("Drums"));
}

TEST_CASE ("Down pressed in the tree while the search's results are to come goes to the first of them once they are in")
{
    BrowserScreen screen;
    const phazite::test::HeldClock clock; // the key never too old to run
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    tree.grabKeyboardFocus();

    // The search held on the library's thread, let go however the test ends: Down waits, on Drums still.
    const auto letGo = std::make_shared<std::atomic<bool>> (false);
    const juce::ScopeGuard alwaysLetGo { [letGo] { *letGo = true; } };
    screen.library.setBeforeSearch (
        [letGo]
        {
            while (! letGo->load())
                juce::Thread::sleep (1);
        });

    screen.browser.getSearchField().setText ("snare", true);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.browser.isWaitingForRows());
    screen.window.pressKey (downKey);
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Drums"));

    *letGo = true;
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen] { return screen.browser.getSelectedItem().has_value() && screen.browser.getSelectedItem()->name == "Snare"; }));
    screen.library.setBeforeSearch (nullptr);
}

TEST_CASE ("Performance gate: the open folders looked at again make no row and read no folder on the message thread")
{
    // Fifty open folders: a focus change reads at most mostLookedAgain of them, each on a listing thread, and makes nothing.
    phazite::test::TemporaryFolder temp;
    const auto many = temp.folder.getChildFile ("Many");

    for (int i = 0; i < 50; ++i)
        phazite::test::writeSound (many.getChildFile ("Folder " + juce::String (i) + "/Sound " + juce::String (i) + ".wav"), 0.05);

    BrowserScreen screen (juce::StringArray { many.getFullPathName() });
    phazite::test::HeldClock clock;
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Many").getCentre());
    waitForFolders (screen);

    const auto openAll = [] (juce::TreeViewItem* item)
    {
        for (int i = 0; i < item->getNumSubItems(); ++i)
            if (auto* sub = item->getSubItem (i); sub->mightContainSubItems() && sub->getUniqueName().contains ("Folder "))
                sub->setOpen (true);
    };

    for (int i = 0; i < tree.getRootItem()->getNumSubItems(); ++i)
        if (tree.getRootItem()->getSubItem (i)->getUniqueName().contains ("Many"))
            openAll (tree.getRootItem()->getSubItem (i));

    waitForFolders (screen);
    REQUIRE (screen.getRows().contains ("Sound 49"));

    const phazite::test::HeldReads counted (screen.library);
    counted.goOn->store (true);
    const auto made = phazite::ui::Browser::countRowsMade();
    const auto queries = phazite::Library::getFileQueriesOnMessageThread();
    clock.advance (6000.0);
    const auto looked = screen.browser.lookAgainAtOpenFolders (false);
    CHECK (phazite::Library::getFileQueriesOnMessageThread() == queries);
    waitForFolders (screen);
    CHECK (phazite::ui::Browser::countRowsMade() == made);
    CHECK (looked > 0);
    CHECK (looked <= 16); // Browser::mostLookedAgain: the timer's own looks (a focus change under load) aren't counted here
}

TEST_CASE ("A folder that links back to one it is in opens, and is looked at again, without the patch following it")
{
    // A junction inside Drums to Phazite Sounds itself: the walk meets it inside itself and lists nothing under it; opened,
    // it is read from the disk, and the index isn't patched through it (which followed it to the path's limit).
    BrowserScreen screen;
    const auto pack = screen.soundPack.getFolder();

    if (! phazite::test::linkFolder (pack.getChildFile ("Drums/Back"), pack))
    {
        MESSAGE ("No link could be made here: nothing to follow.");
        return;
    }

    screen.library.refresh();
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.library.isIndexing(); }));
    phazite::test::dispatchPendingMessages();
    const auto filesBefore = screen.library.getWholeIndex()->files.size();

    phazite::test::HeldClock clock;
    auto& tree = screen.browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);
    mouse.click (screen.getRow ("Back").getCentre());
    waitForFolders (screen);
    CHECK (countOf (screen.getRows(), "Loops") == 2); // what it leads to, from the disk

    clock.advance (6000.0);
    screen.browser.lookAgainAtOpenFolders (false);
    waitForFolders (screen);
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.library.isIndexing(); }));
    CHECK (screen.library.getWholeIndex()->files.size() == filesBefore);
}

TEST_CASE ("A user's folder within another is indexed once: search finds each sound in it once")
{
    BrowserScreen screen;
    screen.library.addUserFolder (screen.soundPack.getFolder().getChildFile ("Drums")); // within Phazite Sounds
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.library.isIndexing(); }));
    phazite::test::dispatchPendingMessages();

    screen.browser.getSearchField().setText ("kick", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.browser.isWaitingForRows(); }));
    const auto rows = screen.getRows();
    CHECK (countOf (rows, "Kick") == 1);
}

TEST_CASE ("Performance gate: a folder's listing reads no sound's header for its rows; a patch of the index reads its new files' alone")
{
    // A reviewer, of the known bugs' round (2026-11-16): a folder's read opened every new WAV to read its loop data before its
    // rows came, and the library's going waited for it. Its rows come from what is known of its files (the index, the facts
    // read before, their names); a folder the index holds whole and that changed reads what is new in it, as it patches.
    BrowserScreen screen;
    waitForFolders (screen);
    phazite::test::TemporaryFolder others;
    const auto outside = others.folder.getChildFile ("Outside"); // no place's: the index holds nothing of it

    for (int i = 0; i < 20; ++i)
        phazite::test::writeSound (outside.getChildFile ("Hit " + juce::String (i) + ".wav"), 0.05);

    auto headers = phazite::Library::getHeadersReadByListings();
    std::optional<std::vector<phazite::LibraryItem>> listed;
    const auto listing = screen.library.checkListing (outside, [&listed] (std::optional<std::vector<phazite::LibraryItem>> items)
                                                      { listed = items.value_or (std::vector<phazite::LibraryItem>()); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return listed.has_value() && ! screen.library.isReadingFolders(); }));
    CHECK (listed->size() == 20);
    CHECK (phazite::Library::getHeadersReadByListings() == headers);

    // A clap saved into Drums from outside: its header alone, as the index takes it in.
    const auto clap = screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav");
    phazite::test::writeSound (clap, 0.2);
    headers = phazite::Library::getHeadersReadByListings();
    const auto patching = screen.library.checkListing (clap.getParentDirectory(), [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return ! screen.library.isReadingFolders() && screen.library.getWholeIndex()->find (clap.getFullPathName()).has_value(); }));
    CHECK (phazite::Library::getHeadersReadByListings() - headers == 1);
}

TEST_CASE ("The library goes at once while a patch of its index is stuck reading a new sound's header: the read is left behind")
{
    // Stuck: inside the header's read stuckMilliseconds past, by the clock held here; one that isn't, the library's going
    // waits for (LibraryTests.cpp).
    phazite::test::TemporaryFolder temp;
    phazite::SoundPack soundPack { writeSoundPack (temp.folder) };
    phazite::test::HeldClock clock;
    phazite::Settings settings;
    auto library = std::make_unique<phazite::Library> (phazite::test::getEngineContext(), settings, soundPack.getFolder());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library->isIndexing(); }));

    // The header's read held, as a drive that stops answering holds it; given up only by a library that waited for it, so
    // that the test fails rather than hangs.
    const auto entered = std::make_shared<std::atomic<bool>> (false), going = std::make_shared<std::atomic<bool>> (false),
               done = std::make_shared<std::atomic<bool>> (false);
    library->setBeforeHeader (
        [entered, going, done] (const juce::File&)
        {
            *entered = true;
            const auto until = juce::Time::getMillisecondCounterHiRes() + phazite::test::hangTimeout;

            while (! going->load() && juce::Time::getMillisecondCounterHiRes() < until)
                juce::Thread::sleep (1);

            *done = true;
        });

    const auto drums = soundPack.getFolder().getChildFile ("Drums");
    phazite::test::writeSound (drums.getChildFile ("Clap.wav"), 0.2);
    const auto listing = library->checkListing (drums, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([entered] { return entered->load(); }));

    clock.advance (4000.0);
    library = nullptr;
    CHECK_FALSE (done->load()); // gone without waiting for it

    *going = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([done] { return done->load(); }));
}

TEST_CASE ("Phazite coming to the front looks again at the open folders in view, however soon: the user back from Explorer in two seconds")
{
    BrowserScreen screen;
    phazite::test::HeldClock clock;
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    waitForFolders (screen);

    // A clap saved into Drums in Explorer two seconds after it opened: the browser taking the keys again waits for its few
    // seconds; Phazite coming to the front doesn't.
    phazite::test::writeSound (screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav"), 0.2);
    clock.advance (2000.0);
    CHECK (screen.browser.lookAgainAtOpenFolders (false) == 0);
    CHECK (screen.browser.lookAgainAtOpenFolders (true) >= 1);
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Clap"));
}

TEST_CASE ("A folder whose drive stopped answering gives its root's turn on after a few seconds: another folder of that root opens")
{
    BrowserScreen screen;
    waitForFolders (screen);
    screen.library.setListsFromIndex (false);
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, { screen.soundPack.getFolder().getChildFile ("Drums") });
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.countHolding() == 1; })); // inside its system call

    // Loops, of the same root, waits its turn: Drums's read may yet answer.
    mouse.click (screen.getRow ("Loops").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (countOf (screen.getRows(), "Reading this folder...") == 2);

    // Drums's read inside the system for longer than a few seconds: Loops is read, with nothing more done.
    clock.advance (4000.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Break 120 BPM, 120 BPM"); }));
    // Drums's line, which says its drive isn't answering.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("This drive isn't answering..."); }));
    CHECK (countReading (screen.getRows()) == 1);

    held.letGo();
    waitForFolders (screen);
    CHECK (screen.getRows().contains ("Kick"));
    screen.library.setListsFromIndex (true);
}

TEST_CASE ("Four roots whose drives stopped answering leave a fifth root's folder a thread of its own")
{
    phazite::test::TemporaryFolder others;
    juce::StringArray folders;
    juce::Array<juce::File> dead;

    for (int i = 0; i < 5; ++i)
    {
        const auto folder = others.folder.getChildFile ("Other " + juce::String (i));
        phazite::test::writeSound (folder.getChildFile ("Hat " + juce::String (i) + ".wav"), 0.1);
        folders.add (folder.getFullPathName());

        if (i < 4)
            dead.add (folder);
    }

    BrowserScreen screen (folders);
    waitForFolders (screen);
    screen.library.setListsFromIndex (false);
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, dead);
    phazite::test::Mouse mouse (screen.browser.getTree());

    for (int i = 0; i < 4; ++i)
        mouse.click (screen.getRow ("Other " + juce::String (i)).getCentre());

    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.countHolding() == 4; })); // every listing thread

    clock.advance (4000.0);
    mouse.click (screen.getRow ("Other 4").getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Hat 4"); }));
    CHECK (countReading (screen.getRows()) == 4);
    screen.library.setListsFromIndex (true);
}

TEST_CASE (
    "A file deleted after a folder's read patched the index, and before the walk listed that folder, doesn't come back with the walk")
{
    BrowserScreen screen;
    waitForFolders (screen);
    const auto drums = screen.soundPack.getFolder().getChildFile ("Drums");
    const auto clap = drums.getChildFile ("Clap.wav");
    phazite::test::writeSound (clap, 0.2);

    // A walk held as it comes to Drums.
    const auto atDrums = std::make_shared<std::atomic<bool>> (false), going = std::make_shared<std::atomic<bool>> (false);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    screen.library.setBeforeWalkListing (
        [drums, atDrums, going] (const juce::File& folder)
        {
            if (folder != drums)
                return;

            *atDrums = true;

            while (! going->load())
                juce::Thread::sleep (1);
        });

    screen.library.refresh();
    REQUIRE (phazite::test::dispatchMessagesUntil ([atDrums] { return atDrums->load(); }));

    // Drums read meanwhile: the clap patched into the index.
    const auto listing = screen.library.checkListing (drums, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return ! screen.library.isReadingFolders() && screen.library.getWholeIndex()->find (clap.getFullPathName()).has_value(); }));

    // Deleted; then the walk lists Drums, and publishes what it found: no clap.
    REQUIRE (clap.deleteFile());
    *going = true;
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.library.isIndexing(); }));
    phazite::test::dispatchPendingMessages();
    screen.library.setBeforeWalkListing (nullptr);
    CHECK_FALSE (screen.library.getWholeIndex()->find (clap.getFullPathName()).has_value());
    const phazite::BrowserModel model { screen.library, screen.soundPack };
    CHECK (model.countSoundsOfType ("Clap") == 0);
}

TEST_CASE ("A folder patched within a user's folder that is inside another gets the outer folder's tags, as the walk gives them")
{
    phazite::test::TemporaryFolder others;
    const auto mine = others.folder.getChildFile ("Mine"), claps = mine.getChildFile ("Claps");
    phazite::test::writeSound (claps.getChildFile ("Hit A.wav"), 0.1);
    BrowserScreen screen (juce::StringArray { claps.getFullPathName(), mine.getFullPathName() }); // the inner one first
    waitForFolders (screen);
    const phazite::BrowserModel model { screen.library, screen.soundPack };
    REQUIRE (model.countSoundsOfType ("Clap") == 1); // its folder's word, from the outer folder

    phazite::test::writeSound (claps.getChildFile ("Hit B.wav"), 0.1);
    const auto listing = screen.library.checkListing (claps, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            return ! screen.library.isReadingFolders()
                   && screen.library.getWholeIndex()->find (claps.getChildFile ("Hit B.wav").getFullPathName()).has_value();
        }));
    CHECK (model.countSoundsOfType ("Clap") == 2);
}

TEST_CASE ("Four roots whose drives stopped answering, opened with a fifth root's folder at the same moment, leave the fifth a thread")
{
    // As the browser restores every open folder as Phazite starts: the fifth's read was put in the four's queue before any of
    // them had been stuck for long, and stayed there.
    phazite::test::TemporaryFolder others;
    juce::StringArray folders;
    juce::Array<juce::File> dead;

    for (int i = 0; i < 5; ++i)
    {
        const auto folder = others.folder.getChildFile ("Other " + juce::String (i));
        phazite::test::writeSound (folder.getChildFile ("Hat " + juce::String (i) + ".wav"), 0.1);
        folders.add (folder.getFullPathName());

        if (i < 4)
            dead.add (folder);
    }

    BrowserScreen screen (folders);
    waitForFolders (screen);
    screen.library.setListsFromIndex (false);
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, dead);
    phazite::test::Mouse mouse (screen.browser.getTree());

    for (int i = 0; i < 5; ++i)
        mouse.click (screen.getRow ("Other " + juce::String (i)).getCentre());

    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.countHolding() == 4; }));
    clock.advance (4000.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Hat 4"); }));
    screen.library.setListsFromIndex (true);
}

TEST_CASE ("Past the spare threads, a folder whose read has waited a few seconds says its drive isn't answering")
{
    // One user's folder, every folder in it on a drive that doesn't answer: the four listing threads, then spare ones up to
    // the roots of the reads out and one (two here), each taken as the one before has been stuck for a few seconds. The next
    // waits, and its listing, once late, says so; as does each stuck one.
    phazite::test::TemporaryFolder others;
    const auto dead = others.folder.getChildFile ("Dead");
    juce::Array<juce::File> subfolders;

    for (int i = 0; i < 7; ++i)
    {
        subfolders.add (dead.getChildFile ("Folder " + juce::String (i)));
        phazite::test::writeSound (subfolders.getLast().getChildFile ("Sound.wav"), 0.05);
    }

    BrowserScreen screen (juce::StringArray { dead.getFullPathName() });
    waitForFolders (screen);
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, subfolders);
    std::vector<std::unique_ptr<phazite::Library::FolderListing>> listings;

    for (int i = 0; i < 6; ++i)
    {
        CAPTURE (i);
        listings.push_back (screen.library.checkListing (subfolders[i], [] (std::optional<std::vector<phazite::LibraryItem>>) {}));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&held, i] { return held.countHolding() == i + 1; }));
        clock.advance (4000.0);
    }

    // The seventh: no thread for it; late after a few seconds.
    listings.push_back (screen.library.checkListing (subfolders[6], [] (std::optional<std::vector<phazite::LibraryItem>>) {}));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (listings.back()->isLate());
    clock.advance (4000.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&listings] { return listings.back()->isLate(); }));
    CHECK (held.countHolding() == 6);
    CHECK (listings.front()->isLate());
}

TEST_CASE ("A folder's rows come while a new sound's header is read for the index")
{
    // A reviewer, of the known bugs' round (2026-11-16): a few thousand sounds bounced into a folder held its rows back until
    // each one's header had been read.
    BrowserScreen screen;
    waitForFolders (screen);
    const auto entered = std::make_shared<std::atomic<bool>> (false), going = std::make_shared<std::atomic<bool>> (false);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    screen.library.setBeforeHeader (
        [entered, going] (const juce::File&)
        {
            *entered = true;

            while (! going->load())
                juce::Thread::sleep (1);
        });

    phazite::test::writeSound (screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav"), 0.2);
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Clap"); }));
    // Its header being read still: the row shows from the folder's listing, and the reader, on its own thread, may
    // not have reached the header yet when it does (seen under CI's thread sanitizer): waited for, since once in it
    // stays there until the test lets it go.
    REQUIRE (phazite::test::dispatchMessagesUntil ([entered] { return entered->load(); }));
    CHECK_FALSE (
        screen.library.getWholeIndex()->find (screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav").getFullPathName()).has_value());

    *going = true;
    waitForFolders (screen);
    screen.library.setBeforeHeader (nullptr);
    CHECK (
        screen.library.getWholeIndex()->find (screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav").getFullPathName()).has_value());
}

TEST_CASE ("A new sound's header that doesn't answer counts as stuck: its root's next folder is read after a few seconds")
{
    // A drive whose folders answer from a cache while its files hang: the patch's header read held its root's turn for ever.
    BrowserScreen screen;
    waitForFolders (screen);
    screen.library.setListsFromIndex (false);
    phazite::test::HeldClock clock;
    const auto entered = std::make_shared<std::atomic<bool>> (false), going = std::make_shared<std::atomic<bool>> (false);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    screen.library.setBeforeHeader (
        [entered, going] (const juce::File&)
        {
            *entered = true;

            while (! going->load())
                juce::Thread::sleep (1);
        });

    phazite::test::writeSound (screen.soundPack.getFolder().getChildFile ("Drums/Clap.wav"), 0.2);
    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Drums").getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([entered] { return entered->load(); }));

    // Loops, of the same root, waits; once the header's read has been held a few seconds, it is read.
    mouse.click (screen.getRow ("Loops").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.getRows().contains ("Break 120 BPM, 120 BPM"));
    clock.advance (4000.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Break 120 BPM, 120 BPM"); }));

    *going = true;
    waitForFolders (screen);
    screen.library.setBeforeHeader (nullptr);
    screen.library.setListsFromIndex (true);
}

TEST_CASE ("Presets in a folder the index doesn't hold show what each is, and a file that isn't a preset doesn't show")
{
    // As in a library larger than the index holds, and in the first seconds of every start: the rows were made without the
    // presets' headers, so a track's showed as an effect's, without its tag, and a file that wasn't one was listed.
    BrowserScreen screen;
    waitForFolders (screen);
    phazite::test::TemporaryFolder others;
    const auto folder = others.folder.getChildFile ("Presets");
    REQUIRE (folder.createDirectory());
    REQUIRE (folder.getChildFile ("Warm.phazitepreset")
                 .replaceWithText (
                     R"({ "kind": "device", "device": { "type": "phaziteEq", "name": "EQ", "instrument": false, "parameters": {} } })"));
    REQUIRE (folder.getChildFile ("Lead Track.phazitepreset").replaceWithText (R"({ "kind": "track", "track": { "name": "Lead" } })"));
    REQUIRE (folder.getChildFile ("Broken.phazitepreset").replaceWithText ("not a preset"));

    std::optional<std::vector<phazite::LibraryItem>> listed;
    const auto listing = screen.library.checkListing (folder, [&listed] (std::optional<std::vector<phazite::LibraryItem>> items)
                                                      { listed = items.value_or (std::vector<phazite::LibraryItem>()); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return listed.has_value() && ! screen.library.isReadingFolders(); }));

    juce::StringArray names;

    for (const auto& item : *listed)
    {
        names.add (item.name);
        CAPTURE (item.name);
        REQUIRE (item.preset.has_value());
        CHECK (item.tags.contains (item.name == juce::String ("Warm") ? "EQ" : "Track"));
    }

    CHECK (names == juce::StringArray { "Lead Track", "Warm" });
}

TEST_CASE ("The plug-in picker finds a device as its name is typed, and Enter adds it")
{
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {});
    std::optional<phazite::LibraryItem> chosen;
    phazite::ui::PluginPicker picker (library, [&chosen] (const phazite::LibraryItem& item) { chosen = item; });
    phazite::test::TestWindow window (picker, 520, 400);
    phazite::test::checkButtonIntents (picker, "the plug-in picker");

    // Instruments, then effects.
    const auto& all = picker.getResults();
    REQUIRE (all.size() >= 2);
    CHECK (all.front().kind == phazite::LibraryItem::Kind::instrument);
    CHECK (all.back().kind == phazite::LibraryItem::Kind::effect);

    auto& search = picker.getSearchField();
    search.grabKeyboardFocus();
    search.setText ("rev", true);
    phazite::test::dispatchPendingMessages(); // a text field tells of changes asynchronously
    REQUIRE (! picker.getResults().empty());
    CHECK (picker.getResults()[0].name == juce::String ("Reverb"));

    window.pressKey (returnKey);
    phazite::test::dispatchPendingMessages();
    REQUIRE (chosen.has_value());
    CHECK (chosen->name == juce::String ("Reverb"));

    // Nothing to pick, nothing picked.
    chosen.reset();
    search.setText ("nothing is called this", true);
    phazite::test::dispatchPendingMessages();
    CHECK (picker.getResults().empty());
    window.pressKey (returnKey);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (chosen.has_value());
}

TEST_CASE ("Items from the browser go onto the playlist: dropped on a track or below the tracks, or at the play start")
{
    const auto song = phazite::createSong();                             // 120 BPM, 4/4
    phazite::ProjectContext context (phazite::test::getEngineContext()); // the open project, as the app has it
    auto& selection = getSelection (context);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands (registry);
    phazite::ui::Playlist playlist (commands, context);
    phazite::test::TestWindow window (playlist, 1000, 600);
    setSong (context, song.get());
    phazite::test::dispatchPendingMessages();

    auto* lanes = phazite::test::findComponentWithTitle (playlist, "Tracks");
    REQUIRE (lanes != nullptr);
    const auto track = phazite::getTrackIDs (*song)[0];
    juce::DragAndDropTarget& target = playlist;
    const auto startOf = [&song] (phazite::ClipID clip) { return phazite::getClipRange (*song, clip).getStart().inBeats(); };

    // A sound dropped on the first track at beat 4.
    phazite::test::TemporaryFolder temp;
    phazite::LibraryItem kick;
    kick.name = "Kick";
    kick.file = phazite::test::writeSound (temp.folder.getChildFile ("Kick.wav"), 0.3);
    const auto sound = phazite::ui::toDragDescription (kick);
    const auto beat4 = juce::roundToInt (playlist.getView().beatToX (phazite::BeatPosition::fromBeats (4.0)));
    const juce::DragAndDropTarget::SourceDetails onTrack (sound, &playlist, playlist.getLocalPoint (lanes, juce::Point<int> (beat4, 10)));

    juce::Array<juce::File> landed; // the browser's sounds in the song, as the playlist tells it
    playlist.onBrowserSoundPlaced = [&landed] (const juce::File& file) { landed.add (file); };
    REQUIRE (target.isInterestedInDragSource (onTrack));
    target.itemDropped (onTrack);
    CHECK (landed.isEmpty());                  // not yet: once it is in the song
    phazite::test::waitForAudioWork (context); // a sound is read in the background, its clip added once it is (known bug 123)
    const auto kickClips = phazite::getClips (*song, track);
    REQUIRE (kickClips.size() == 1);
    CHECK (startOf (kickClips[0]) == doctest::Approx (4.0));
    CHECK (landed == juce::Array<juce::File> { kick.file });
    CHECK (selection.getClips() == std::vector { kickClips[0] }); // the selection was the drop's still: the new clip

    // An instrument dropped below the tracks gets a track of its own.
    phazite::LibraryItem synth;
    synth.kind = phazite::LibraryItem::Kind::instrument;
    synth.device = phazite::getDeviceTypes (context).at (0);
    synth.name = synth.device->name;
    REQUIRE (synth.device->isInstrument);
    const auto device = phazite::ui::toDragDescription (synth);
    const juce::DragAndDropTarget::SourceDetails below (device, &playlist, playlist.getLocalPoint (lanes, juce::Point<int> (beat4, 500)));

    REQUIRE (target.isInterestedInDragSource (below));
    target.itemDropped (below);
    const auto tracks = phazite::getTrackIDs (*song);
    REQUIRE (tracks.size() == 2);
    CHECK (phazite::getInstrument (*song, tracks[1]).isValid());
    CHECK (phazite::ui::wasPlaced (device));

    // A loop that knows its tempo follows the song's, as it played in the preview: two bars at 120 BPM span two bars
    // at 100.
    phazite::setTempo (*song, 100.0);
    phazite::LibraryItem breakLoop;
    breakLoop.name = "Break 120 BPM";
    breakLoop.file = phazite::test::writeSound (temp.folder.getChildFile ("Break 120 BPM.wav"), 4.0);
    const auto beat16 = juce::roundToInt (playlist.getView().beatToX (phazite::BeatPosition::fromBeats (16.0)));
    target.itemDropped (
        { phazite::ui::toDragDescription (breakLoop), &playlist, playlist.getLocalPoint (lanes, juce::Point<int> (beat16, 10)) });
    phazite::test::waitForAudioWork (context);
    const auto withLoop = phazite::getClips (*song, track);
    REQUIRE (withLoop.size() == 2);
    const auto loopID = withLoop[0] == kickClips[0] ? withLoop[1] : withLoop[0];
    CHECK (phazite::isAudioClip (*song, loopID));
    CHECK (phazite::getClipTempo (*song, loopID) == doctest::Approx (120.0)); // it follows the song's tempo, from its own
    CHECK (startOf (loopID) == doctest::Approx (16.0));
    CHECK (phazite::getClipRange (*song, loopID).getLength().inBeats() == doctest::Approx (8.0));

    // Enter in the browser puts a sound on the selected track, where Space plays from.
    phazite::movePlayhead (*song, phazite::BeatPosition::fromBeats (8.0));
    selection.selectOnly (track);
    REQUIRE (playlist.placeFile (kick.file));

    // Something other than the user changes the selection while it reads: the new clip doesn't replace that.
    selection.deselectAll();
    phazite::test::waitForAudioWork (context);
    CHECK (selection.getClips().empty());
    CHECK (selection.getTracks().empty());
    const auto clips = phazite::getClips (*song, track);
    REQUIRE (clips.size() == 3);
    CHECK (std::any_of (clips.begin(), clips.end(), [&startOf] (phazite::ClipID clip) { return std::abs (startOf (clip) - 8.0) < 0.001; }));

    setSong (context, nullptr);
}

TEST_CASE ("An SFZ file in a folder of the user's is a row of its own, beside its recordings, never previewed; Enter and a "
           "double-click put it into the song")
{
    phazite::test::TemporaryFolder mine;
    const auto folder = mine.folder.getChildFile ("My Sounds");
    phazite::test::writeTone (folder.getChildFile ("piano.wav"), 261.63, 0.2);
    const auto piano = phazite::test::writeText (folder.getChildFile ("Piano.sfz"), "<region> sample=piano.wav\n");
    BrowserScreen screen ({ folder.getFullPathName() });
    waitForFolders (screen);

    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("My Sounds").getCentre());
    waitForFolders (screen);
    const auto rows = screen.getRows();
    INFO (rows.joinIntoString (" | ").toStdString());
    CHECK (rows.contains ("Piano, SFZ"));
    CHECK (rows.contains ("piano")); // its recording, a sound as any

    // Selected, it says what it is and isn't played.
    mouse.click (screen.getRow ("Piano").getCentre());
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->kind == phazite::LibraryItem::Kind::instrumentFile);
    CHECK_FALSE (screen.previewer.isPlaying());
    CHECK (screen.previewer.getFile() != piano);

    // Enter, then a double-click, put it into the song: as AppShell does (AppShellTests.cpp), a track of its own.
    screen.window.pressKey (returnKey);
    REQUIRE (screen.placed.size() == 1);
    CHECK (screen.placed[0].kind == phazite::LibraryItem::Kind::instrumentFile);
    CHECK (screen.placed[0].file == piano);
    waitForFolders (screen);                                                     // the recent items, which list it now
    mouse.doubleClick (screen.getRow ("Piano").getCentre().translated (-40, 0)); // apart from the click, not a third click
    REQUIRE (screen.placed.size() == 2);
    CHECK (screen.placed[1].file == piano);
    CHECK_FALSE (screen.previewer.isPlaying());
}

TEST_CASE ("An SFZ instrument from the browser goes onto the playlist: on a track in place of its instrument, below the tracks "
           "on a new one, and below a track of audio, as the hint bar says while it is dragged")
{
    phazite::test::PlaylistScreen screen;
    auto& song = screen.getSong();
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    phazite::LibraryItem item;
    item.kind = phazite::LibraryItem::Kind::instrumentFile;
    item.name = "Grand";
    item.file = grand;
    juce::DragAndDropTarget& target = screen.playlist;
    phazite::test::UndoCheck undo (song);

    const auto dragged = [&item] { return phazite::ui::toDragDescription (item); };
    const auto over = [&screen] (const juce::var& description, juce::Point<int> inLanes)
    {
        return juce::DragAndDropTarget::SourceDetails (description, &screen.playlist,
                                                       screen.playlist.getLocalPoint (screen.lanes, inLanes));
    };

    // On the first track, which plays notes: it takes the instrument, a sampler playing it.
    CHECK (phazite::takesInstrumentDropped (screen.context, screen.tracks[0]));
    const auto onFirst = dragged();
    REQUIRE (target.isInterestedInDragSource (over (onFirst, screen.at (2.0, 0))));
    target.itemDragMove (over (onFirst, screen.at (2.0, 0)));
    CHECK (screen.playlist.getDragReadout().isEmpty());
    undo.check ("an SFZ instrument dropped on a track", [&] { target.itemDropped (over (onFirst, screen.at (2.0, 0))); });
    const auto sampler = phazite::getInstrument (song, screen.tracks[0]);
    REQUIRE (sampler.isValid());
    CHECK (phazite::makeDeviceHandle (song, sampler).getInstrumentFile() == grand);
    CHECK (phazite::ui::wasPlaced (onFirst));
    CHECK (phazite::getTrackIDs (song).size() == 3);

    // A track of audio holds no instrument: the hint bar says so while it is over it, and it goes on a new track below it.
    screen.addAudioClip (1, 0.0, 1.0);
    CHECK_FALSE (phazite::takesInstrumentDropped (screen.context, screen.tracks[1]));
    const auto onAudio = dragged();
    target.itemDragMove (over (onAudio, screen.at (2.0, 1)));
    CHECK (screen.playlist.getDragReadout()
           == "Goes on a new track below " + phazite::getTrackName (song, screen.tracks[1]) + ": a track of audio holds no instrument");
    undo.check ("an SFZ instrument dropped on a track of audio", [&] { target.itemDropped (over (onAudio, screen.at (2.0, 1))); });
    CHECK (screen.playlist.getDragReadout().isEmpty());
    CHECK_FALSE (phazite::getInstrument (song, screen.tracks[1]).isValid());
    REQUIRE (phazite::getTrackIDs (song).size() == 4);

    // Below the tracks: a new one.
    const auto below = dragged();
    const juce::Point<int> underTracks (screen.xOf (2.0), screen.lanes->getHeight() - 4);
    target.itemDragMove (over (below, underTracks));
    CHECK (screen.playlist.getDragReadout().isEmpty());
    undo.check ("an SFZ instrument dropped below the tracks", [&] { target.itemDropped (over (below, underTracks)); });
    const auto tracks = phazite::getTrackIDs (song);
    REQUIRE (tracks.size() == 5);
    CHECK (phazite::makeDeviceHandle (song, phazite::getInstrument (song, tracks.back())).getInstrumentFile() == grand);

    undo.walkBackAndForth();
}

TEST_CASE ("What the hint bar says of an SFZ instrument held over a track or a device's line, frozen or not, for every kind of place")
{
    using phazite::ui::describeInstrumentDrop;
    using Kind = phazite::ui::InstrumentDropPlace::Kind;

    // A track that takes it: nothing to say, but that a frozen one plays live again.
    CHECK (describeInstrumentDrop ({ .kind = Kind::track, .trackName = "Keys", .takes = true, .frozen = false }).isEmpty());
    CHECK (describeInstrumentDrop ({ .kind = Kind::track, .trackName = "Keys", .takes = true, .frozen = true })
           == juce::String ("Goes on Keys in place of its instrument, and unfreezes it"));

    // A place that takes none: the new track below it, and why, frozen or not (it stays as it is).
    for (const auto frozen : { false, true })
    {
        CAPTURE (frozen);
        CHECK (describeInstrumentDrop ({ .kind = Kind::track, .trackName = "Drums", .takes = false, .frozen = frozen })
               == juce::String ("Goes on a new track below Drums: a track of audio holds no instrument"));
        CHECK (describeInstrumentDrop ({ .kind = Kind::folder, .trackName = "Band", .takes = false, .frozen = frozen })
               == juce::String ("Goes on a new track below Band: a folder holds no instrument"));

        // A device's line that isn't a Sampler's.
        CHECK (describeInstrumentDrop ({ .kind = Kind::deviceLine, .takes = false, .frozen = frozen })
               == juce::String ("An SFZ instrument goes on a Sampler: drop it on a Sampler's line"));
    }

    // A Sampler's line: nothing to say, but that a frozen track plays live again.
    CHECK (describeInstrumentDrop ({ .kind = Kind::deviceLine, .takes = true, .frozen = false }).isEmpty());
    CHECK (describeInstrumentDrop ({ .kind = Kind::deviceLine, .takes = true, .frozen = true })
           == juce::String ("Goes on this Sampler, and unfreezes its track"));
}

TEST_CASE ("Until Phazite Sounds are installed, the browser offers them, and lists them once a click has downloaded them")
{
    phazite::test::PackRelease source;
    phazite::test::TemporaryFolder packs;
    phazite::SoundPack soundPack (packs.folder, source.release);
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, soundPack.getFolder());
    const auto previewerOwner = phazite::createPreviewer (phazite::test::getEngineContext());
    auto& previewer = *previewerOwner;
    const phazite::ProjectContext noProject (phazite::test::getEngineContext());
    phazite::ui::Browser browser (library, previewer, soundPack, settings, noProject);
    phazite::test::TestWindow window (browser, 320, 700);
    bool pageShown = false;
    browser.onShowSoundPack = [&pageShown] { pageShown = true; };
    phazite::test::dispatchPendingMessages();

    // Sounds has a row that downloads them, which says how large they are.
    const auto rows = getRows (browser);
    const auto place = rows.indexOf ("Sounds");
    REQUIRE (place >= 0);
    REQUIRE (rows.size() > place + 2);
    CHECK (rows[place + 1].startsWith (soundPack.canDownload() ? "Download (" : "Get Them ("));
    CHECK (rows[place + 2] == juce::String ("Free drums, loops and effects to start with"));

    // A click downloads them. Where Phazite can't download, it shows the page instead, and the user installs the zip
    // downloaded in a browser.
    phazite::test::Mouse mouse (browser.getTree());
    mouse.click (getRow (browser, rows[place + 1]).getCentre());
    CHECK (pageShown != soundPack.canDownload());

    if (! soundPack.canDownload())
        soundPack.installFromFile (source.zip);

    REQUIRE (phazite::test::waitForSoundPack (soundPack));
    REQUIRE (soundPack.isInstalled());

    // Sounds lists their folders now, the download's row gone (after the pack's change message, which its thread posts
    // after it sets the state), and search finds them once they are indexed.
    CHECK (phazite::test::dispatchMessagesUntil ([&browser] { return getRows (browser).contains ("Drums"); }));
    const auto installed = getRows (browser);
    CHECK (installed[installed.indexOf ("Sounds") + 1] == juce::String ("Drums"));
    CHECK_FALSE (installed.joinIntoString ("|").contains ("Download ("));
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK_FALSE (library.search ("kick").empty());
}

namespace
{
// Phazite Sounds 1 as an earlier Phazite installed it, Drums and Loops, in a browser with a song open; and the zip of the
// release this one installs, which has Bells and Drums.
struct OldSoundsScreen
{
    OldSoundsScreen()
    {
        setSong (context, song.get());
        REQUIRE (soundPack.hasUpdate());
        REQUIRE (waitForIndex());
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return getRows (browser).contains ("Loops"); }));
    }

    ~OldSoundsScreen() { previewer->stop(); }

    static juce::File writeNewSounds (const juce::File& folder)
    {
        phazite::test::writeSound (folder.getChildFile ("Bells/Chime.wav"), 0.3);
        phazite::test::writeSound (folder.getChildFile ("Drums/Kick.wav"), 0.4);
        return folder;
    }

    bool waitForIndex()
    {
        return phazite::test::runTimersUntil ([this] { return ! library.isIndexing(); });
    }

    void click (const juce::String& row)
    {
        phazite::test::Mouse (browser.getTree()).click (getRow (browser, row).getCentre());
        phazite::test::dispatchPendingMessages();
    }

    phazite::test::TemporaryFolder packs, made;
    const juce::File old = writeSoundPack (packs.folder);
    const juce::File zip = phazite::test::zipFolder (writeNewSounds (made.folder.getChildFile ("pack")),
                                                     made.folder.getChildFile ("Phazite-Sounds-2.zip"), "Phazite Sounds/");
    phazite::SoundPack soundPack { packs.folder, phazite::test::makeRelease (zip), {}, phazite::PluginInstalls::deleteInstead };
    phazite::Settings settings;
    phazite::Library library { phazite::test::getEngineContext(), settings, soundPack.getFolder() };
    const std::unique_ptr<phazite::Previewer> previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    const phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::ui::Browser browser { library, *previewer, soundPack, settings, context };
    phazite::test::TestWindow window { browser, 320, 700 };
};
} // namespace

TEST_CASE ("Phazite Sounds updated: the browser lists the new version's folders and finds its sounds, and the old ones no more; an update "
           "cancelled leaves it all as it was, and the same version installed again after its folder went is listed again")
{
    OldSoundsScreen screen;
    auto& soundPack = screen.soundPack;

    // Cancelled as it unpacks: version 1, as before.
    std::atomic<bool> unpacking { false };
    phazite::test::holdUnpacking (soundPack, unpacking);
    soundPack.installFromFile (screen.zip);
    REQUIRE (phazite::test::runTimersUntil ([&unpacking] { return unpacking.load(); }));
    soundPack.cancel();
    REQUIRE (phazite::test::waitForSoundPack (soundPack));
    phazite::test::dispatchPendingMessages();
    CHECK (soundPack.hasUpdate());
    CHECK (getRows (screen.browser).contains ("Loops"));
    CHECK_FALSE (screen.library.search ("snare").empty());
    REQUIRE (screen.waitForIndex());

    // Updated between two messages, so that the browser hears of the whole of it at once.
    soundPack.setBeforeUnpacking (nullptr);
    soundPack.installFromFile (screen.zip);
    REQUIRE (phazite::test::waitForSoundPackSilently (soundPack));
    INFO ("the pack says: " << soundPack.getError());
    REQUIRE_FALSE (soundPack.hasUpdate());
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return getRows (screen.browser).contains ("Bells"); }));
    CHECK_FALSE (getRows (screen.browser).contains ("Loops"));
    REQUIRE (screen.waitForIndex());
    CHECK_FALSE (screen.library.search ("chime").empty());
    CHECK (screen.library.search ("snare").empty());

    // Its folder deleted by hand, and the same version installed again.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&soundPack] { return soundPack.getFolder().deleteRecursively(); }));
    screen.library.refresh();
    REQUIRE (screen.waitForIndex());
    CHECK (screen.library.search ("chime").empty());
    soundPack.installFromFile (screen.zip);
    REQUIRE (phazite::test::waitForSoundPack (soundPack));
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.library.search ("chime").empty(); }));
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return getRows (screen.browser).contains ("Bells"); }));
}

TEST_CASE ("Phazite Sounds are updated, installed again and removed while they are heard: what plays of theirs stops, a loop from "
           "elsewhere plays on")
{
    // On a device that plays all the while, as the app's does. A sound heard to its end, and the loop after it, over and over.
    const phazite::test::RealTimePlayback device;
    OldSoundsScreen screen;
    auto& previewer = *screen.previewer;
    screen.click ("Drums");
    screen.click ("Kick");
    REQUIRE (previewer.getFile().getFileName() == juce::String ("Kick.wav"));
    CHECK (phazite::test::runTimersUntil ([&previewer] { return ! previewer.isPlaying(); }));
    screen.click ("Loops");
    screen.click ("Break 120 BPM");
    REQUIRE (previewer.isPlaying());
    REQUIRE (previewer.isInTime());

    // Updated meanwhile: on Windows no folder moves while one of its files is open.
    screen.soundPack.download();
    REQUIRE (phazite::test::waitForSoundPack (screen.soundPack));
    CHECK (screen.soundPack.getError() == juce::String());
    CHECK_FALSE (screen.soundPack.hasUpdate());
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return getRows (screen.browser).contains ("Bells"); }));
    CHECK_FALSE (previewer.isPlaying());

    // Installed again between two messages, while a MIDI file in its folder plays, which isn't kept open.
    const auto chords = screen.soundPack.getFolder().getChildFile ("Chords.mid");
    REQUIRE (phazite::writeProgressionPreview (screen.context, phazite::getBuiltInProgressions().front(), {}, chords));
    REQUIRE (previewer.play (chords, screen.context));
    screen.soundPack.download();
    REQUIRE (phazite::test::waitForSoundPackSilently (screen.soundPack));
    CHECK (screen.soundPack.getError() == juce::String());
    REQUIRE (previewer.isPlaying());
    CHECK (phazite::test::dispatchMessagesUntil ([&previewer] { return ! previewer.isPlaying(); }));

    // Removed while a loop of the user's own plays.
    const auto own = phazite::test::writeSound (screen.made.folder.getChildFile ("Own Loop 120 BPM.wav"), 4.0);
    REQUIRE (previewer.play (own, screen.context));
    screen.soundPack.remove();
    REQUIRE (phazite::test::waitForSoundPack (screen.soundPack));
    CHECK (screen.soundPack.getError() == juce::String());
    CHECK (screen.soundPack.getState() == phazite::SoundPack::State::notInstalled);
    CHECK (previewer.isPlaying());
    CHECK (previewer.getFile() == own);
}

TEST_CASE ("A dragged item says what it is, and remembers being placed")
{
    // A sound: its file and its key, and no device.
    phazite::LibraryItem kick;
    kick.name = "Kick";
    kick.file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Kick.wav");

    const auto sound = phazite::ui::toDragDescription (kick);
    CHECK (phazite::ui::getDraggedFile (sound).value_or (juce::File()) == kick.file);
    CHECK (phazite::ui::getDraggedKey (sound) == kick.getKey());
    CHECK_FALSE (phazite::ui::getDraggedDevice (sound).has_value());

    // Whatever puts it into the song marks it, and every copy of the description sees that.
    const auto copy = sound;
    CHECK_FALSE (phazite::ui::wasPlaced (copy));
    phazite::ui::markPlaced (sound);
    CHECK (phazite::ui::wasPlaced (copy));

    // A device: which plug-in it is, whether it is an instrument with it.
    phazite::PluginIdentity plugin;
    plugin.format = "VST3";
    plugin.name = "Test Synth";
    plugin.maker = "Test Maker";
    plugin.identifier = "Test Synth.vst3";
    plugin.uid = -1234;
    plugin.instrument = true;

    phazite::LibraryItem synth;
    synth.kind = phazite::LibraryItem::Kind::instrument;
    synth.name = plugin.name;
    synth.device = phazite::makeDeviceType (plugin);

    const auto dragged = phazite::ui::toDragDescription (synth);
    const auto device = phazite::ui::getDraggedDevice (dragged);
    REQUIRE (device.has_value());
    CHECK (device->identity == plugin);
    CHECK (device->name == juce::String ("Test Synth"));
    CHECK (device->isInstrument);
    CHECK (device->category == juce::String ("Instrument"));
    CHECK (phazite::ui::getDraggedKey (dragged) == synth.getKey());
    CHECK_FALSE (phazite::ui::getDraggedFile (dragged).has_value());

    // A file is only taken with its full path.
    auto* relative = new juce::DynamicObject();
    relative->setProperty ("file", "Kick.wav");
    CHECK_FALSE (phazite::ui::getDraggedFile (juce::var (relative)).has_value());
}

TEST_CASE ("A device's presets menu lists Phazite's and the user's as one, as Swap does: folders first, each holding both's of its "
           "name, then by name; and loads the one chosen")
{
    // Phazite's presets, in a folder of their own, and the user's: an EQ's in each (one in a folder Phazite's has too), and a
    // compressor's that doesn't belong.
    phazite::test::TemporaryFolder temp;
    const auto factory = temp.folder.getChildFile ("Factory"), own = temp.folder.getChildFile ("Presets");
    const auto writePreset = [] (const juce::File& file, const juce::String& type, const juce::String& name, float lowShelf)
    {
        const auto text = "{ \"kind\": \"device\", \"device\": { \"type\": \"" + type + "\", \"name\": \"" + name
                          + "\", \"instrument\": false, \"parameters\": { \"band2Gain\": " + juce::String (lowShelf) + " } } }";
        REQUIRE (file.getParentDirectory().createDirectory());
        REQUIRE (file.replaceWithText (text));
    };

    writePreset (factory.getChildFile ("EQ/Mixing/Warm Lows.phazitepreset"), "phaziteEq", "EQ", 4.0f);
    writePreset (factory.getChildFile ("EQ/Mastering/Gentle Tilt.phazitepreset"), "phaziteEq", "EQ", 1.0f);
    writePreset (own.getChildFile ("EQ/Mine.phazitepreset"), "phaziteEq", "EQ", -2.0f);
    writePreset (own.getChildFile ("EQ/Mixing/Bright Air.phazitepreset"), "phaziteEq", "EQ", 2.0f);
    writePreset (own.getChildFile ("EQ/Squash.phazitepreset"), "phaziteCompressor", "Compressor", 0.0f);

    phazite::Settings settings;
    phazite::Library library { phazite::test::getEngineContext(), settings, {}, own, factory };
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    juce::File loaded;
    const auto menu = phazite::ui::makeDevicePresetMenu (library, "EQ", "EQ", [&loaded] (const juce::File& file) { loaded = file; });

    // The folders first, each a submenu, the user's Mixing one with Phazite's; then the presets by name, the compressor's left
    // out. No heading sets the user's apart, as none does in the browser.
    juce::StringArray top, mixing;
    juce::PopupMenu::Item* warm = nullptr;

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
    {
        top.add (item.getItem().isSectionHeader ? "[" + item.getItem().text + "]" : item.getItem().text);

        if (item.getItem().text == "Mixing" && item.getItem().subMenu != nullptr)
            for (juce::PopupMenu::MenuItemIterator inside (*item.getItem().subMenu); inside.next();)
            {
                mixing.add (inside.getItem().text);

                if (inside.getItem().text == "Warm Lows")
                    warm = &inside.getItem();
            }
    }

    CHECK (top == juce::StringArray { "Mastering", "Mixing", "Mine" });
    CHECK (mixing == juce::StringArray { "Bright Air", "Warm Lows" });
    REQUIRE (warm != nullptr);
    REQUIRE (warm->action != nullptr);
    warm->action();
    CHECK (loaded == factory.getChildFile ("EQ/Mixing/Warm Lows.phazitepreset"));

    // None for a device without presets.
    CHECK (phazite::ui::makeDevicePresetMenu (library, "Reverb", "Reverb", [] (const juce::File&) {}).getNumItems() == 0);
}

TEST_CASE ("A device's row opens to its presets by its chevron; a click elsewhere, Enter and a double-click still act on the device")
{
    // Phazite's presets for the synth and the user's; none for the sampler.
    phazite::test::TemporaryFolder temp;
    const auto factory = temp.folder.getChildFile ("Factory"), own = temp.folder.getChildFile ("Presets");
    const auto writePreset = [] (const juce::File& file)
    {
        REQUIRE (file.getParentDirectory().createDirectory());
        REQUIRE (file.replaceWithText (
            R"({ "kind": "device", "device": { "type": "phaziteSynth", "name": "Synth", "instrument": true, "parameters": {} } })"));
    };

    writePreset (factory.getChildFile ("Synth/Bass/Acid Bass.phazitepreset"));
    writePreset (own.getChildFile ("Synth/My Synth.phazitepreset"));

    phazite::SoundPack soundPack { temp.folder.getChildFile ("Packs") }; // not installed
    phazite::Settings settings;
    phazite::Library library { phazite::test::getEngineContext(), settings, {}, own, factory };
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    const phazite::ProjectContext noProject (phazite::test::getEngineContext());
    const auto previewerOwner = phazite::createPreviewer (phazite::test::getEngineContext());
    phazite::ui::Browser browser { library, *previewerOwner, soundPack, settings, noProject };
    phazite::test::TestWindow window { browser, 320, 700 };
    std::vector<phazite::LibraryItem> placed;
    browser.onPlace = [&placed] (const phazite::LibraryItem& item, std::function<void()>)
    {
        placed.push_back (item);
        return phazite::ui::PresetPick::put;
    };

    phazite::test::dispatchPendingMessages();
    auto& tree = browser.getTree();
    phazite::test::Mouse mouse (tree);
    mouse.click (getRow (browser, "Instruments").getCentre());
    phazite::test::dispatchPendingMessages();

    const auto findRow = [&tree] (const juce::String& name) -> juce::TreeViewItem*
    {
        for (int i = 0; i < tree.getNumRowsInTree(); ++i)
            if (auto* item = tree.getItemOnRow (i); item->getAccessibilityName().upToFirstOccurrenceOf (",", false, false) == name)
                return item;

        return nullptr;
    };

    // The synth's row can open; the sampler's, without presets, can't.
    REQUIRE (findRow ("Synth") != nullptr);
    REQUIRE (findRow ("Sampler") != nullptr);
    CHECK (findRow ("Synth")->mightContainSubItems());
    CHECK_FALSE (findRow ("Sampler")->mightContainSubItems());

    // A click on its name selects it and leaves it closed; one on its chevron opens it: Phazite's kind of sound, then the
    // user's preset, in one list.
    mouse.click (getRow (browser, "Synth").getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (findRow ("Synth")->isOpen());
    REQUIRE (browser.getSelectedItem().has_value());
    CHECK (browser.getSelectedItem()->name == juce::String ("Synth"));

    const auto synthRow = getRow (browser, "Synth");
    namespace SideBar = phazite::ui::SideBar;
    mouse.click ({ synthRow.getX() + SideBar::rowChevron + SideBar::chevronSize / 2, synthRow.getCentreY() });
    phazite::test::dispatchPendingMessages();
    REQUIRE (findRow ("Synth")->isOpen());
    const auto rows = getRows (browser);
    const auto at = rows.indexOf ("Synth"); // not "Synth, Instrument": Instruments, over it, says that
    REQUIRE (at >= 0);
    CHECK (rows[at + 1] == juce::String ("Bass"));
    CHECK (rows[at + 2] == juce::String ("My Synth")); // nor whose preset it is, under its device

    // Enter on the device's row adds the device, as a double-click does; a preset's double-click puts the preset in.
    tree.grabKeyboardFocus();
    window.pressKey (returnKey);
    REQUIRE (placed.size() == 1);
    CHECK (placed[0].device.has_value());
    CHECK (findRow ("Synth")->isOpen()); // Enter didn't close it

    mouse.doubleClick (getRow (browser, "Synth").getCentre());
    REQUIRE (placed.size() == 2);
    CHECK (placed[1].name == juce::String ("Synth"));

    mouse.doubleClick (getRow (browser, "My Synth").getCentre());
    REQUIRE (placed.size() == 3);
    CHECK (placed[2].kind == phazite::LibraryItem::Kind::preset);
    CHECK (placed[2].file == own.getChildFile ("Synth/My Synth.phazitepreset"));

    // A preset saved for the sampler, which had none: once the index has it, the sampler's row opens to it, and it is
    // selected there.
    const auto saved = own.getChildFile ("Sampler/Soft Keys.phazitepreset");
    REQUIRE (saved.getParentDirectory().createDirectory());
    REQUIRE (saved.replaceWithText (
        R"({ "kind": "device", "device": { "type": "phaziteSampler", "name": "Sampler", "instrument": true, "parameters": {} } })"));
    browser.presetSaved (saved);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&browser, &saved] { return browser.getSelectedItem().has_value() && browser.getSelectedItem()->file == saved; }));
    REQUIRE (findRow ("Sampler") != nullptr);
    CHECK (findRow ("Sampler")->mightContainSubItems());
    CHECK (findRow ("Sampler")->isOpen());
    CHECK (findRow ("Synth")->isOpen()); // what was open stays open

    // One that came from outside: once the index has it, its device's row can open, Instruments brought up to date in place.
    const auto came = own.getChildFile ("FM/Bell.phazitepreset");
    REQUIRE (came.getParentDirectory().createDirectory());
    REQUIRE (came.replaceWithText (
        R"({ "kind": "device", "device": { "type": "phaziteFm", "name": "FM", "instrument": true, "parameters": {} } })"));
    REQUIRE (findRow ("FM") != nullptr);
    CHECK_FALSE (findRow ("FM")->mightContainSubItems());
    auto* synthBefore = findRow ("Synth");
    library.refresh();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! library.isIndexing() && findRow ("FM")->mightContainSubItems(); }));
    CHECK (findRow ("Synth") == synthBefore); // its row kept, not made again
    CHECK (findRow ("Synth")->isOpen());
}

TEST_CASE ("The browser is laid out as VS Code's Explorer: its title, its rows' height, each level further in, the outline after keys")
{
    namespace ListRow = phazite::ui::ListRow;
    namespace SideBar = phazite::ui::SideBar;
    BrowserScreen screen;
    auto& tree = screen.browser.getTree();

    // Its title along the top, the search under it, and the tree as wide as the panel.
    const auto titles = phazite::test::findAll<phazite::ui::ViewTitle> (screen.browser);
    REQUIRE (titles.size() == 1);
    CHECK (titles[0]->getName() == juce::String ("Browser"));
    CHECK (titles[0]->getBounds() == screen.browser.getLocalBounds().withHeight (SideBar::titleHeight));
    CHECK (screen.browser.getSearchField().getY() >= titles[0]->getBottom());
    CHECK (screen.browser.getSearchField().getHeight() == SideBar::controlHeight);
    CHECK (tree.getX() == 0);
    CHECK (tree.getWidth() == screen.browser.getWidth());

    // Rows as tall as VS Code's, each level a step further in, the first at the tree's edge.
    CHECK (screen.getRow ("Sounds").getHeight() == ListRow::height);
    CHECK (screen.getRow ("Sounds").getX() == 0);
    CHECK (screen.getRow ("Drums").getX() == SideBar::indent);

    // The selected row's outline, at the row's inset edge, in the focus colour: not after a click, which selects it; once
    // the keys move the selection, there.
    const auto focus = phazite::ui::getPalette (tree).focus;
    const auto edgeOf = [&screen, &tree] (const juce::String& name)
    {
        juce::Image image (juce::Image::ARGB, tree.getWidth(), tree.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            tree.paintEntireComponent (g, false);
        }

        return image.getPixelAt ((int) ListRow::inset, screen.getRow (name).getCentreY());
    };

    phazite::test::Mouse mouse (tree);
    mouse.click (screen.getRow ("Drums").getCentre()); // a folder: it opens
    phazite::test::dispatchPendingMessages();
    REQUIRE (tree.hasKeyboardFocus (true));
    CHECK (edgeOf ("Drums") != focus);
    screen.window.pressKey (downKey);
    REQUIRE (screen.browser.getSelectedItem().has_value());
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Kick"));
    CHECK (edgeOf ("Kick") == focus);
}

TEST_CASE ("Enter in the search acts on the newest text's results, which it waits for; the same text after the index changed is "
           "looked for again")
{
    BrowserScreen screen;
    auto& search = screen.browser.getSearchField();
    search.grabKeyboardFocus();
    search.setText ("break", true);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.getRows().contains ("Break 120 BPM, 120 BPM"); }));

    // The next text's search held until let go: Enter meanwhile waits for its results, and acts on them.
    std::atomic<bool> letGo { false };
    screen.library.setBeforeSearch (
        [&letGo]
        {
            while (! letGo)
                juce::Thread::sleep (1);
        });

    search.setText ("kick", true);
    phazite::test::dispatchPendingMessages(); // the field tells of its change, and the search starts
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK_FALSE (screen.browser.getTree().hasKeyboardFocus (true));

    letGo = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.browser.getSelectedItem().has_value(); }));
    screen.library.setBeforeSearch (nullptr);
    CHECK (screen.browser.getSelectedItem()->name == juce::String ("Kick"));
    CHECK (screen.browser.getTree().hasKeyboardFocus (true));

    // The text taken away, the index made again with another kick: the same text finds it, not the rows from before.
    search.setText ({}, true);
    phazite::test::dispatchPendingMessages();
    phazite::test::writeSound (screen.soundPack.getFolder().getChildFile ("Drums/Kick Two.wav"), 0.3);
    screen.library.refresh();
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.library.isIndexing(); }, 60000));
    phazite::test::dispatchPendingMessages(); // the index's change told
    search.setText ("kick", true);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen]
        {
            const auto rows = screen.getRows();
            return std::any_of (rows.begin(), rows.end(), [] (const juce::String& row) { return row.startsWith ("Kick Two"); });
        }));
}

TEST_CASE ("Typing on after Enter, before the results are in, keeps the keys in the search field")
{
    BrowserScreen screen;
    auto& search = screen.browser.getSearchField();
    search.grabKeyboardFocus();

    std::atomic<bool> letGo { false };
    screen.library.setBeforeSearch (
        [&letGo]
        {
            while (! letGo)
                juce::Thread::sleep (1);
        });

    search.setText ("kick", true);
    phazite::test::dispatchPendingMessages();
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey)); // waits for "kick"'s results
    search.setText ("kicks", true);                                      // and typing goes on
    phazite::test::dispatchPendingMessages();

    letGo = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.getRows().contains ("Drums"); }));
    phazite::test::dispatchPendingMessages();
    screen.library.setBeforeSearch (nullptr);
    CHECK (search.hasKeyboardFocus (true));
    CHECK_FALSE (screen.browser.getTree().hasKeyboardFocus (true));
}

namespace
{
// A device's preset, as Phazite writes its first element.
void writeDevicePreset (const juce::File& file, const juce::String& type, const juce::String& device, bool instrument)
{
    REQUIRE (file.getParentDirectory().createDirectory());
    REQUIRE (file.replaceWithText ("{ \"kind\": \"device\", \"device\": { \"type\": \"" + type + "\", \"name\": \"" + device
                                   + "\", \"instrument\": " + (instrument ? "true" : "false") + ", \"parameters\": {} } }"));
}

// Phazite's presets for the synth (a kind of sound, Bass) and the user's (one), the library of them, and the browser on it
// once made.
struct PresetScreen
{
    PresetScreen()
    {
        writeDevicePreset (factory.getChildFile ("Synth/Bass/Acid Bass.phazitepreset"), "phaziteSynth", "Synth", true);
        writeDevicePreset (own.getChildFile ("Synth/My Synth.phazitepreset"), "phaziteSynth", "Synth", true);
        refresh();
    }

    void refresh()
    {
        library.refresh();
        REQUIRE (phazite::test::runTimersUntil ([this] { return ! library.isIndexing(); }));
    }

    void makeBrowser()
    {
        browser = std::make_unique<phazite::ui::Browser> (library, *previewer, soundPack, settings, noProject);
        window = std::make_unique<phazite::test::TestWindow> (*browser, 320, 700);
        phazite::test::dispatchPendingMessages();
    }

    void goBrowser()
    {
        window = nullptr;
        browser = nullptr;
    }

    juce::TreeViewItem* findRow (const juce::String& name) const
    {
        auto& tree = browser->getTree();

        for (int i = 0; i < tree.getNumRowsInTree(); ++i)
            if (auto* item = tree.getItemOnRow (i); item->getAccessibilityName().upToFirstOccurrenceOf (",", false, false) == name)
                return item;

        return nullptr;
    }

    void click (const juce::String& name) const
    {
        phazite::test::Mouse mouse (browser->getTree());
        mouse.click (getRow (*browser, name).getCentre());
        phazite::test::dispatchPendingMessages();
    }

    void clickChevron (const juce::String& name) const
    {
        namespace SideBar = phazite::ui::SideBar;
        const auto row = getRow (*browser, name);
        phazite::test::Mouse mouse (browser->getTree());
        mouse.click ({ row.getX() + SideBar::rowChevron + SideBar::chevronSize / 2, row.getCentreY() });
        phazite::test::dispatchPendingMessages();
    }

    juce::StringArray rows() const { return getRows (*browser); }

    // What the browser shows and the library holds, for a wait that ended at its limit: the rows, the files the index and the
    // disk have in a folder, and whether the library is indexing or reading folders.
    juce::String describe (const juce::File& folder) const
    {
        juce::StringArray indexed, onDisk;

        if (const auto listed = library.getWholeIndex()->listChildren (folder))
            for (const auto& item : *listed)
                indexed.add (item.file.getFileName());
        else
            indexed.add ("(not held whole)");

        for (const auto& each : folder.findChildFiles (juce::File::findFilesAndDirectories, false))
            onDisk.add (each.getFileName());

        return "rows: " + rows().joinIntoString (" | ") + "\nthe index's files in " + folder.getFullPathName() + ": "
               + indexed.joinIntoString (" | ") + "\non the disk: " + onDisk.joinIntoString (" | ") + "\nindexing: "
               + (library.isIndexing() ? "yes" : "no") + ", reading folders: " + (library.isReadingFolders() ? "yes" : "no");
    }

    phazite::test::TemporaryFolder temp;
    const juce::File factory = temp.folder.getChildFile ("Factory"), own = temp.folder.getChildFile ("Presets");
    phazite::SoundPack soundPack { temp.folder.getChildFile ("Packs") }; // not installed
    phazite::Settings settings;
    phazite::Library library { phazite::test::getEngineContext(), settings, {}, own, factory };
    const phazite::ProjectContext noProject { phazite::test::getEngineContext() };
    const std::unique_ptr<phazite::Previewer> previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    std::unique_ptr<phazite::ui::Browser> browser;
    std::unique_ptr<phazite::test::TestWindow> window;
};

// A folder's listings held, on their listing thread, until the library's index is as a test waits for it to be (a preset
// renamed or deleted, patched in by notePresetSaved()): so that the index changes before the disk is read again, as it may
// on any machine (on CI's Linux it did), and a look at the folder that finds the disk as the index has it tells nothing.
struct ListingsHeldUntil
{
    ListingsHeldUntil (const phazite::Library& held, const juce::File& folder, std::function<bool (const phazite::LibraryIndex&)> ready)
        : library (held)
    {
        library.setBeforeListing (
            [&held, path = folder.getFullPathName(), ready, shared = counts] (const juce::File& listed)
            {
                if (listed.getFullPathName() != path)
                    return;

                ++shared->held;
                const auto start = juce::Time::getMillisecondCounterHiRes();

                while (! ready (*held.getWholeIndex()))
                {
                    if (juce::Time::getMillisecondCounterHiRes() - start >= phazite::test::hangTimeout)
                    {
                        ++shared->atLimit;
                        return;
                    }

                    juce::Thread::sleep (1);
                }
            });
    }

    ~ListingsHeldUntil() { library.setBeforeListing (nullptr); }

    // For a wait that failed: how many listings of the folder were held, and how many of them let go at the limit, the index
    // never as it waited.
    juce::String describe() const
    {
        return "listings held: " + juce::String (counts->held.load()) + ", let go at the limit: " + juce::String (counts->atLimit.load());
    }

    struct Counts
    {
        std::atomic<int> held { 0 }, atLimit { 0 };
    };

    const phazite::Library& library;
    const std::shared_ptr<Counts> counts = std::make_shared<Counts>();

    JUCE_DECLARE_NON_COPYABLE (ListingsHeldUntil)
};

// A plug-in the scan found, in the engine's list (which every test shares): taken away again as it goes.
struct ScannedPlugin
{
    explicit ScannedPlugin (const juce::String& name)
    {
        description.name = name;
        description.pluginFormatName = "VST3";
        description.fileOrIdentifier = "C:/Plug-ins/" + name + ".vst3";
        getKnown().addType (description);
    }

    ~ScannedPlugin() { getKnown().removeType (description); }

    static juce::KnownPluginList& getKnown() { return phazite::getPluginHost (phazite::test::getEngineContext()).getKnownPlugins(); }

    juce::PluginDescription description;
};
} // namespace

TEST_CASE ("An open device's row lists its presets again as one is saved for it elsewhere, what is open and selected in it kept")
{
    PresetScreen screen;
    screen.makeBrowser();
    screen.click ("Instruments");
    screen.clickChevron ("Synth");
    screen.click ("Bass");
    screen.click ("My Synth");
    REQUIRE (screen.rows().contains ("Acid Bass"));
    REQUIRE (screen.browser->getSelectedItem().has_value());
    REQUIRE (screen.browser->getSelectedItem()->name == juce::String ("My Synth"));

    // Saved from a plug-in's window, as it saves one (app/PluginWindow.cpp): written, and the library told.
    writeDevicePreset (screen.own.getChildFile ("Synth/Second.phazitepreset"), "phaziteSynth", "Synth", true);
    writeDevicePreset (screen.own.getChildFile ("Synth/Strayed.phazitepreset"), "phaziteEq", "EQ", false);
    screen.library.notePresetSaved (screen.own.getChildFile ("Synth/Second.phazitepreset"));
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.library.isIndexing() && ! screen.library.isReadingFolders(); }));
    phazite::test::dispatchPendingMessages(); // the index's change told

    CHECK (screen.rows().contains ("Second"));
    CHECK (screen.rows().contains ("Strayed, EQ")); // another device's, saved in the Synth's folder, says whose it is
    CHECK (screen.rows().contains ("Acid Bass"));   // Bass open still
    REQUIRE (screen.browser->getSelectedItem().has_value());
    CHECK (screen.browser->getSelectedItem()->name == juce::String ("My Synth"));
}

TEST_CASE ("A preset of the user's is renamed over its row and deleted from its menu, its row following; Phazite's own have "
           "neither; favorites and collections keep it renamed")
{
    // Removed as the tests remove a preset's files (deleted, not to the system's bin, which Linux CI hasn't).
    phazite::setPresetFileRemoval ([] (const juce::File& gone) { return gone.deleteRecursively(); });
    const juce::ScopeGuard asTheAppDoes { [] { phazite::setPresetFileRemoval (nullptr); } };

    PresetScreen screen;
    auto& library = screen.library;
    screen.makeBrowser();
    auto& browser = *screen.browser;
    screen.click ("Instruments");
    screen.clickChevron ("Synth");
    screen.click ("Bass");
    const auto shows = [&screen] (const juce::String& name)
    {
        for (const auto& row : screen.rows())
            if (row.upToFirstOccurrenceOf (",", false, false) == name)
                return true;

        return false;
    };

    REQUIRE (shows ("My Synth"));
    REQUIRE (shows ("Acid Bass"));

    // Phazite's own preset's menu has neither; the user's has both.
    const auto shipped = library.findItem (screen.factory.getChildFile ("Synth/Bass/Acid Bass.phazitepreset").getFullPathName());
    const auto mine = library.findItem (screen.own.getChildFile ("Synth/My Synth.phazitepreset").getFullPathName());
    REQUIRE (shipped.has_value());
    REQUIRE (mine.has_value());
    CHECK (phazite::test::findMenuItem (browser.getItemMenu (*shipped, false), { "Rename..." }) == nullptr);
    CHECK (phazite::test::findMenuItem (browser.getItemMenu (*shipped, false), { "Delete Preset" }) == nullptr);
    CHECK (phazite::test::findMenuItem (browser.getItemMenu (*mine, false), { "Delete Preset" }) != nullptr);

    // A favorite, and in a collection.
    library.setFavorite (*mine, true);
    library.addCollection ("Leads");
    library.setInCollection (*mine, "Leads", true);

    // Rename... names it in a field over its row: its row shows its new name, once the disk is looked at again.
    REQUIRE (phazite::test::runMenuItem (browser.getItemMenu (*mine, false), { "Rename..." }));
    auto* field = browser.getNameField();
    REQUIRE (field != nullptr);
    CHECK (field->getText() == juce::String ("My Synth"));
    CHECK (field->getY() == getRow (browser, "My Synth").getY() + browser.getTree().getY());
    CHECK (phazite::ui::isFloating (*field)); // the row's own name doesn't show through it
    field->selectAll();
    field->insertTextAtCaret ("Lead Synth");
    phazite::test::dispatchPendingMessages();
    const auto renamed = screen.own.getChildFile ("Synth/Lead Synth.phazitepreset");
    std::optional<ListingsHeldUntil> held;
    held.emplace (library, renamed.getParentDirectory(),
                  [old = mine->file.getFullPathName(), now = renamed.getFullPathName()] (const phazite::LibraryIndex& index)
                  { return ! index.find (old).has_value() && index.find (now).has_value(); });
    screen.window->pressKey (returnKey);
    const auto renamedShown = phazite::test::dispatchMessagesUntil (
        [&] { return shows ("Lead Synth") && ! shows ("My Synth") && ! library.isIndexing() && ! library.isReadingFolders(); });
    REQUIRE_MESSAGE (renamedShown, (screen.describe (renamed.getParentDirectory()) + "\n" + held->describe()));
    CHECK (renamed.existsAsFile());
    CHECK_FALSE (mine->file.exists());
    CHECK (shows ("Acid Bass"));

    // Still a favorite and in its collection, under its new name.
    const auto now = library.findItem (renamed.getFullPathName());
    REQUIRE (now.has_value());
    CHECK (library.isFavorite (*now));
    CHECK (library.isInCollection (*now, "Leads"));
    REQUIRE (library.getFavorites().size() == 1);
    CHECK (library.getFavorites()[0].file == renamed);
    REQUIRE (library.getCollection ("Leads").size() == 1);
    CHECK (library.getCollection ("Leads")[0].file == renamed);

    // Deleted, as Delete Preset does once asked: its row goes, and neither its favorites nor its collection show it.
    held.emplace (library, renamed.getParentDirectory(),
                  [gone = renamed.getFullPathName()] (const phazite::LibraryIndex& index) { return ! index.find (gone).has_value(); });
    browser.deletePreset (renamed);
    CHECK_FALSE (renamed.exists());
    const auto deletedGone = phazite::test::dispatchMessagesUntil (
        [&] { return ! shows ("Lead Synth") && ! library.isIndexing() && ! library.isReadingFolders(); });
    REQUIRE_MESSAGE (deletedGone, (screen.describe (renamed.getParentDirectory()) + "\n" + held->describe()));
    CHECK (shows ("Acid Bass"));
    CHECK (library.getFavorites().empty());
    CHECK (library.getCollection ("Leads").empty());
}

TEST_CASE ("A preset of the user's renamed in its case alone shows one row, of its new name")
{
    // On Windows the two names are one file, and on Linux two: either way the index ends with the new spelling alone, and so do
    // the rows, the index patched before the folder is read again (ListingsHeldUntil).
    PresetScreen screen;
    auto& library = screen.library;
    screen.makeBrowser();
    auto& browser = *screen.browser;
    screen.click ("Instruments");
    screen.clickChevron ("Synth");
    const auto countRows = [&screen] (const juce::String& name)
    {
        auto count = 0;

        for (const auto& row : screen.rows())
            if (row.upToFirstOccurrenceOf (",", false, false).equalsIgnoreCase (name))
                ++count;

        return count;
    };

    REQUIRE (countRows ("My Synth") == 1);
    const auto mine = library.findItem (screen.own.getChildFile ("Synth/My Synth.phazitepreset").getFullPathName());
    REQUIRE (mine.has_value());
    REQUIRE (phazite::test::runMenuItem (browser.getItemMenu (*mine, false), { "Rename..." }));
    auto* field = browser.getNameField();
    REQUIRE (field != nullptr);
    field->selectAll();
    field->insertTextAtCaret ("my synth");
    phazite::test::dispatchPendingMessages();
    const auto renamed = screen.own.getChildFile ("Synth/my synth.phazitepreset");
    const ListingsHeldUntil held (library, renamed.getParentDirectory(),
                                  [old = mine->file.getFullPathName(), now = renamed.getFullPathName()] (const phazite::LibraryIndex& index)
                                  { return ! index.find (old).has_value() && index.find (now).has_value(); });
    screen.window->pressKey (returnKey);

    const auto shownAsNew = [&screen]
    {
        for (const auto& row : screen.rows())
            if (row.upToFirstOccurrenceOf (",", false, false) == "my synth")
                return true;

        return false;
    };

    const auto newShown = phazite::test::dispatchMessagesUntil (
        [&] { return shownAsNew() && countRows ("my synth") == 1 && ! library.isIndexing() && ! library.isReadingFolders(); });
    REQUIRE_MESSAGE (newShown, (screen.describe (renamed.getParentDirectory()) + "\n" + held.describe()));
    phazite::test::dispatchPendingMessages();
    CHECK_MESSAGE (countRows ("my synth") == 1, screen.describe (renamed.getParentDirectory()));

    // The folder holds the new name alone.
    juce::StringArray names;

    for (const auto& each : screen.own.getChildFile ("Synth").findChildFiles (juce::File::findFiles, false))
        names.add (each.getFileName());

    CHECK (names == juce::StringArray { "my synth.phazitepreset" });
}

TEST_CASE ("A folder read from the disk before a preset in it was renamed doesn't bring back its old name once the index has the new")
{
    // Another preset of the user's, which the index has, changed since by another program: a read of its folder reads its header.
    PresetScreen screen;
    auto& library = screen.library;
    const auto other = screen.own.getChildFile ("Synth/Other.phazitepreset");
    writeDevicePreset (other, "phaziteSynth", "Synth", true);
    screen.refresh();
    screen.makeBrowser();
    auto& browser = *screen.browser;
    screen.click ("Instruments");
    screen.clickChevron ("Synth");
    const auto shows = [&screen] (const juce::String& name)
    {
        for (const auto& row : screen.rows())
            if (row.upToFirstOccurrenceOf (",", false, false) == name)
                return true;

        return false;
    };

    REQUIRE (phazite::test::dispatchMessagesUntil ([&library] { return ! library.isReadingFolders(); }));
    REQUIRE (shows ("Other"));
    REQUIRE (other.appendText ("\n"));

    // The synth's row looked at again, as when Phazite comes to the front: its folder read from the disk, held at that header,
    // the folder's files read already.
    // Shared with the hook, which a listing thread may still be in, or have taken a copy of, once the test has ended.
    struct Hold
    {
        std::atomic<bool> holding { false }, letGo { false };
    };

    const auto hold = std::make_shared<Hold>();
    library.setBeforeHeader (
        [hold, path = other.getFullPathName()] (const juce::File& file)
        {
            if (file.getFullPathName() != path)
                return;

            hold->holding = true;
            const auto start = juce::Time::getMillisecondCounterHiRes();

            while (! hold->letGo.load() && juce::Time::getMillisecondCounterHiRes() - start < phazite::test::hangTimeout)
                juce::Thread::sleep (1);
        });
    const juce::ScopeGuard noLongerHeld { [&library, hold]
                                          {
                                              hold->letGo = true;
                                              library.setBeforeHeader (nullptr);
                                          } };
    REQUIRE (browser.lookAgainAtOpenFolders (true) > 0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([hold] { return hold->holding.load(); }));

    // Renamed meanwhile: the index has the new name, and the synth's row shows it, listed anew from the index.
    const auto mine = library.findItem (screen.own.getChildFile ("Synth/My Synth.phazitepreset").getFullPathName());
    REQUIRE (mine.has_value());
    REQUIRE (phazite::test::runMenuItem (browser.getItemMenu (*mine, false), { "Rename..." }));
    auto* field = browser.getNameField();
    REQUIRE (field != nullptr);
    field->selectAll();
    field->insertTextAtCaret ("Lead Synth");
    phazite::test::dispatchPendingMessages();
    screen.window->pressKey (returnKey);
    const auto renamed = screen.own.getChildFile ("Synth/Lead Synth.phazitepreset");
    const auto relisted = phazite::test::dispatchMessagesUntil (
        [&]
        {
            const auto index = library.getWholeIndex();
            return ! index->find (mine->file.getFullPathName()).has_value() && index->find (renamed.getFullPathName()).has_value()
                   && ! library.isIndexing() && shows ("Lead Synth") && ! shows ("My Synth");
        });
    REQUIRE_MESSAGE (relisted, screen.describe (renamed.getParentDirectory()));

    // The read let go: what it read before the rename isn't shown over what the index has since.
    hold->letGo = true;
    const auto settled =
        phazite::test::dispatchMessagesUntil ([&library] { return ! library.isReadingFolders() && ! library.isIndexing(); });
    REQUIRE_MESSAGE (settled, screen.describe (renamed.getParentDirectory()));
    phazite::test::dispatchPendingMessages();
    INFO (screen.describe (renamed.getParentDirectory()));
    CHECK (shows ("Lead Synth"));
    CHECK_FALSE (shows ("My Synth"));
    CHECK (shows ("Other"));
}

TEST_CASE ("A device's row left open while it has no presets forgets the folders that were open within it")
{
    // Bass opened within the synth's row; the browser goes, keeping what is open.
    PresetScreen screen;
    screen.makeBrowser();
    screen.click ("Instruments");
    screen.clickChevron ("Synth");
    screen.click ("Bass");
    REQUIRE (screen.rows().contains ("Acid Bass"));
    screen.goBrowser();

    // The synth's presets gone meanwhile: its row, open still, holds nothing; the browser goes again.
    const auto moveAll = [&screen] (const juce::String& from, const juce::String& to)
    {
        for (const auto& folder : { screen.factory, screen.own })
            REQUIRE (folder.getChildFile (from).moveFileTo (folder.getChildFile (to)));

        screen.refresh();
    };

    moveAll ("Synth", "Away");
    screen.makeBrowser();
    CHECK_FALSE (screen.rows().contains ("Bass"));
    screen.goBrowser();

    // Back: the synth's row open, Bass closed in it.
    moveAll ("Away", "Synth");
    screen.makeBrowser();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen]
                                                   { return ! screen.library.isReadingFolders() && screen.rows().contains ("Bass"); }));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.rows().contains ("Acid Bass"));
}

TEST_CASE (
    "A device's row whose folder of the user's doesn't answer shows Phazite's presets once it is late, and nothing comes once it has gone")
{
    PresetScreen screen;
    screen.library.setListsFromIndex (false); // every folder read from the disk
    phazite::test::HeldClock clock;
    phazite::test::HeldReads held (screen.library, { screen.own.getChildFile ("Synth") });

    {
        screen.makeBrowser();
        screen.click ("Instruments");
        screen.clickChevron ("Synth");
        REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.countHolding() == 1; }));
        CHECK (screen.rows().contains ("Reading this folder..."));

        // A few seconds on: Phazite's, which came, and a line that says the drive isn't answering, under them.
        clock.advance (4000.0);
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&screen] { return screen.rows().contains ("Bass") && screen.rows().contains ("This drive isn't answering..."); }));
        const auto rows = screen.rows();
        CHECK (rows.indexOf ("This drive isn't answering...") > rows.indexOf ("Bass"));
        CHECK_FALSE (rows.contains ("My Synth, Synth"));

        // Closed, opened again (its read joined), and the whole browser gone, before the read is let go.
        screen.clickChevron ("Synth");
        CHECK_FALSE (screen.rows().contains ("Bass"));
        screen.clickChevron ("Synth");
        screen.goBrowser();
    }

    // A listing of the model's, given what came once it was late, then gone before the read is let go: nothing more comes.
    const phazite::BrowserModel model { screen.library, screen.soundPack };
    auto told = 0;
    auto listing = model.open (phazite::PresetShelf::ofDevice ("Synth", "Synth"), [&told] (const phazite::BrowserContents&) { ++told; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&told] { return told > 0; }));
    CHECK (listing->isPartial());
    listing = nullptr;
    const auto toldBefore = told;

    held.letGo();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.library.isReadingFolders(); }));
    phazite::test::dispatchPendingMessages();
    CHECK (told == toldBefore);
    screen.library.setListsFromIndex (true);
}

TEST_CASE (
    "Other Presets shows the user's presets of no device, a save there is shown, and a plug-in scanned takes its folder, with no restart")
{
    PresetScreen screen;
    writeDevicePreset (screen.own.getChildFile ("Plug-ins/Faraway Echo/Wide.phazitepreset"), "plugin", "Faraway Echo", false);
    screen.refresh();
    screen.makeBrowser();

    // After Track Presets, with the plug-in's folder.
    auto rows = screen.rows();
    REQUIRE (rows.contains ("Other Presets"));
    CHECK (rows.indexOf ("Other Presets") == rows.indexOf ("Track Presets") + 1);

    // A preset saved at the top of the user's presets (Save Preset's dialog lets one go anywhere): shown there, selected.
    const auto loose = screen.own.getChildFile ("Loose.phazitepreset");
    writeDevicePreset (loose, "phaziteEq", "EQ", false);
    screen.browser->presetSaved (loose);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen, &loose] { return screen.browser->getSelectedItem().has_value() && screen.browser->getSelectedItem()->file == loose; }));
    CHECK (screen.rows().contains ("Faraway Echo"));
    screen.click ("Effects");

    // The plug-in scanned (the app tells the library as the scan's list changes): its row under Effects holds its folder's
    // presets, and its folder leaves Other Presets, which keeps the loose one.
    {
        const ScannedPlugin echo ("Faraway Echo");
        screen.library.noteDevicesChanged();
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&screen]
            {
                auto* row = screen.findRow ("Faraway Echo");
                return row != nullptr && row->mightContainSubItems() && row->getParentItem() != nullptr
                       && row->getParentItem()->getUniqueName().contains (":Effects:");
            }));
        phazite::test::dispatchPendingMessages(); // Other Presets listed again
        rows = screen.rows();
        CHECK (rows.contains ("Other Presets"));
        CHECK (rows.contains ("Loose, EQ"));
        CHECK (countOf (rows, "Faraway Echo") == 1); // the device's row alone, not its folder's too
    }

    // Without the loose one and the plug-in gone again, Other Presets holds the folder alone; with the plug-in, nothing.
    REQUIRE (loose.deleteFile());
    screen.refresh();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.rows().contains ("Other Presets"));
    const ScannedPlugin echo ("Faraway Echo");
    screen.library.noteDevicesChanged();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.rows().contains ("Other Presets"); }));
}

TEST_CASE ("A plug-in named as one of Phazite's devices saves its presets apart, among the plug-ins': its menu lists them, and "
           "Phazite's device's menu and Swap list its own alone (known bug 209)")
{
    // Phazite's reverb, and a plug-in called Reverb (not installed here: it plays nothing, but is saved as it is), on a track.
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto reverb = song.addEffect (song.firstTrack, "phaziteReverb");
    juce::PluginDescription description;
    description.name = "Reverb";
    description.pluginFormatName = "VST3";
    description.manufacturerName = "Elsewhere";
    description.fileOrIdentifier = "C:/Plug-ins/Reverb.vst3";
    const auto plugin = phazite::test::addPluginDevice (s, song.firstTrack, description);
    REQUIRE (plugin.isValid());

    // Each saved where its Save Preset... saves it: the plug-in's among the plug-ins'.
    phazite::test::TemporaryFolder temp;
    const auto own = temp.folder.getChildFile ("Presets");
    const auto save = [&song, &own] (phazite::DeviceID device, const juce::String& name)
    {
        const auto file =
            own.getChildFile (phazite::getPresetFolderName (song.context, device)).getChildFile (name + phazite::presetExtension);
        REQUIRE (file.getParentDirectory().createDirectory());
        REQUIRE (phazite::saveDevicePreset (song.context, device, file));
        return file;
    };

    CHECK (save (plugin, "Big Hall") == own.getChildFile ("Plug-ins/Reverb/Big Hall.phazitepreset"));
    CHECK (save (reverb, "Room") == own.getChildFile ("Reverb/Room.phazitepreset"));

    phazite::SoundPack soundPack { temp.folder.getChildFile ("Packs") }; // not installed
    phazite::Settings settings;
    phazite::Library library { phazite::test::getEngineContext(), settings, {}, own, temp.folder.getChildFile ("Factory") };
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    // Each one's presets menu (a device's Presets button), its own alone.
    const auto menuOf = [&library, &song] (phazite::DeviceID device)
    {
        juce::StringArray items;
        const auto menu = phazite::ui::makeDevicePresetMenu (library, phazite::getPresetFolderName (song.context, device), "Reverb",
                                                             [] (const juce::File&) {});

        for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
            if (! item.getItem().isSectionHeader)
                items.add (item.getItem().text);

        return items;
    };

    CHECK (menuOf (reverb) == juce::StringArray { "Room" });
    CHECK (menuOf (plugin) == juce::StringArray { "Big Hall" });

    // Phazite's reverb's Swap: its own preset alone.
    const auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    phazite::ui::Browser browser { library, *previewer, soundPack, settings, song.context };
    phazite::test::TestWindow window { browser, 320, 700 };
    phazite::test::dispatchPendingMessages();
    browser.startSwap (reverb);
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isSwapping());
    CHECK (getRows (browser) == juce::StringArray { "Room, Reverb" });
    window.pressKey (escapeKey);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (browser.isSwapping());
}

TEST_CASE ("Instruments and Effects end with a row that opens Get More Plug-ins, at a click and at Enter")
{
    BrowserScreen screen;
    auto asked = 0;
    screen.browser.onGetMorePlugins = [&asked] { ++asked; };

    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Instruments").getCentre());
    phazite::test::dispatchPendingMessages(); // the tree shows the rows of a place it opens
    const auto rows = screen.getRows();
    const auto at = rows.indexOf ("Get More Plug-ins and Sound Packs...");
    REQUIRE (at > rows.indexOf ("Instruments"));
    CHECK (at == rows.indexOf ("Effects") - 1); // the last of Instruments' rows

    mouse.click (screen.getRow ("Get More Plug-ins and Sound Packs...").getCentre());
    CHECK (asked == 1);
    screen.window.pressKey (returnKey);
    CHECK (asked == 2);

    // Effects end with one too; Sounds, open at first, have none.
    mouse.click (screen.getRow ("Effects").getCentre());
    phazite::test::dispatchPendingMessages();
    const auto all = screen.getRows();
    CHECK (all.indexOf ("Get More Plug-ins and Sound Packs...", false, all.indexOf ("Effects")) == all.indexOf ("Track Presets") - 1);
    CHECK (all.indexOf ("Get More Plug-ins and Sound Packs...") > all.indexOf ("Instruments"));
}

TEST_CASE ("Sounds, and each sound pack's folder there, end with a row that opens Get More Sound Packs, at a click and at Enter; a "
           "pack's folder lists its programs alone")
{
    BrowserScreen screen;
    auto asked = 0;
    screen.browser.onGetMoreSoundPacks = [&asked] { ++asked; };

    // A pack installed beside Phazite Sounds, as the library is told of one the catalogue added.
    const phazite::SoundPack strings (screen.temp.folder, phazite::test::StandInPackRelease().release);
    const auto pack = strings.getFolder();
    phazite::test::writeStandInPack (pack);
    phazite::test::markInstalled (pack, "Stand-In Strings", 1, { "Bowed.sfz", "Plucked.sfz" }, { "Samples" });
    screen.library.setPacks ({ pack });
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.library.isIndexing(); }));
    screen.browser.packChanged (strings);
    phazite::test::dispatchPendingMessages();

    // Sounds, open at first: Phazite Sounds' folders, the pack's, then the row.
    const auto rows = screen.getRows();
    const auto at = rows.indexOf ("Get More Sound Packs...");
    INFO (rows.joinIntoString (" | "));
    REQUIRE (at > rows.indexOf ("Stand-In Strings"));
    CHECK (rows.indexOf ("Stand-In Strings") > rows.indexOf ("Loops"));
    CHECK (at == rows.indexOf ("Instruments") - 1); // the last of Sounds' rows

    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Get More Sound Packs...").getCentre());
    CHECK (asked == 1);
    screen.window.pressKey (returnKey);
    CHECK (asked == 2);

    // The pack's folder: its programs, never its recordings or what isn't a sound; then the row.
    mouse.click (screen.getRow ("Stand-In Strings").getCentre());
    phazite::test::dispatchPendingMessages();
    const auto inPack = screen.getRows();
    INFO (inPack.joinIntoString (" | "));
    const auto folder = inPack.indexOf ("Stand-In Strings");
    CHECK (inPack[folder + 1] == "Extras"); // a folder of the pack's that isn't an instrument's, listed
    const auto bowed = folder + 2;
    CHECK (inPack[bowed].startsWith ("Bowed"));
    CHECK (inPack[bowed + 1].startsWith ("Plucked"));
    CHECK (inPack[bowed + 2] == "Get More Sound Packs...");
    CHECK_FALSE (inPack.contains ("Samples"));
    CHECK_FALSE (inPack.contains ("C3"));

    for (const auto& row : inPack)
        CHECK_FALSE (row.startsWith ("Map"));

    // Its SFZ that no list names stays a file in its folder, which loads as any SFZ file does (neither among Instruments nor
    // found by search: CataloguePackTests.cpp).
    // (Read from the disk: the index, which search and Instruments read, never holds it.)
    mouse.click (screen.getRow ("Extras").getCentre());
    juce::StringArray inExtras;
    INFO (inExtras.joinIntoString (" | "));
    CHECK (phazite::test::dispatchMessagesUntil (
        [&]
        {
            inExtras = screen.getRows();
            return inExtras[inExtras.indexOf ("Extras") + 1].startsWith ("Map");
        }));

    // Phazite Sounds' own folders have none.
    mouse.click (screen.getRow ("Drums").getCentre());
    phazite::test::dispatchPendingMessages();
    const auto drums = screen.getRows();
    CHECK (drums[drums.indexOf ("Drums") + 1] != "Get More Sound Packs...");
    CHECK (drums[drums.indexOf ("Drums") + 1].startsWith ("Kick"));
}

TEST_CASE ("A folder in the packs' folder that Phazite's record says is a pack is one to the library, though the packs it is told "
           "of don't name it: its instruments' recordings are never walked, listed or found")
{
    phazite::test::TemporaryFolder temp;
    const auto packsFolder = temp.folder.getChildFile ("Packs");
    const auto sounds = phazite::test::writePack (packsFolder.getChildFile ("Phazite Sounds"), "Phazite Sounds", 1, true);
    const auto listed = packsFolder.getChildFile ("Listed Strings");
    phazite::test::writeStandInPack (listed);
    phazite::test::markInstalled (listed, "Listed Strings", 1, { "Bowed.sfz", "Plucked.sfz" }, { "Samples" });

    // Installed by another list (an earlier build's catalogue): the library isn't told of it.
    const auto unlisted = packsFolder.getChildFile ("Stand-In Strings");
    phazite::test::writeStandInPack (unlisted);
    phazite::test::markInstalled (unlisted, "Stand-In Strings", 1, { "Bowed.sfz", "Plucked.sfz" }, { "Samples" });

    // A user's folder that holds the packs' folder, as one added to the browser reaches them.
    std::mutex guard;
    juce::Array<juce::File> walked;
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, sounds, {}, {}, {},
                              [&] (const juce::File& folder)
                              {
                                  const std::scoped_lock lock (guard);
                                  walked.add (folder);
                              },
                              { listed });
    library.addUserFolder (temp.folder);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    {
        const std::scoped_lock lock (guard);
        CHECK (walked.contains (unlisted));
        CHECK_FALSE (walked.contains (unlisted.getChildFile ("Samples")));
    }

    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.file.getRelativePathFrom (packsFolder).replaceCharacter ('\\', '/'));

    INFO (found.joinIntoString (" | "));
    CHECK (found.contains ("Stand-In Strings/Bowed.sfz"));
    CHECK_FALSE (found.contains ("Stand-In Strings/Samples/C3.wav"));
    CHECK_FALSE (found.contains ("Stand-In Strings/Extras/Map.sfz"));
    CHECK_FALSE (found.contains ("Listed Strings/Samples/C3.wav"));

    // Its folder's listing, as the browser shows it: no folder of its recordings.
    for (const auto& item : library.listFolder (unlisted))
        CHECK_FALSE (item.file.getFileName() == juce::String ("Samples"));
}

TEST_CASE ("Instruments without plug-ins say where the scan is, by the scan command's own name, in one whole sentence")
{
    BrowserScreen screen;
    // As the window registers it, with its own name.
    screen.registry.add (
        { .id = "options.scanPlugins", .name = phazite::text::app::commands::options::scanPlugins::name, .perform = [] {} });

    phazite::test::Mouse mouse (screen.browser.getTree());
    mouse.click (screen.getRow ("Instruments").getCentre());
    phazite::test::dispatchPendingMessages(); // the tree shows the rows of a place it opens
    CHECK (screen.getRows().contains (
        "Your plug-ins show here once Scan for Plug-ins, in the gear's menu at the bottom left, has found them"));
}
