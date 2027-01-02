// SPDX-License-Identifier: AGPL-3.0-or-later
// A preset whose sampler plays an instrument from a sound pack this computer hasn't (the Grand Piano, which needs Phazite
// Grand Piano), picked each way a preset is picked: the window offers the pack rather than putting it (ui/input/PresetPick.h),
// and puts it where it was asked once the pack is in, as one undo step; nothing where that has gone, or once another project
// opened. The card that offers it in the window, downloading from a stand-in for the web (ui/shell/PackCard.h); the
// browser's mark and hover help on such a preset; the pack's folder under Sounds once installed, its instrument in it and
// its recordings never listed or found; the Project view's offer for a project's missing instrument; and a project's
// samplers reading the pack's instruments once it is in (player/devices/InstrumentLoads.h: reloadPackInstruments()).
#include "AppScreen.h"
#include "EditorScreens.h"
#include "TestCataloguePacks.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPacks.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "player/devices/InstrumentLoads.h"
#include "player/engine/internal/Preview.h"
#include "services/BrowserModel.h"
#include "services/Library.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/chords/ChordModel.h"
#include "song/chords/Progressions.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/internal/DeviceHandle.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Mixer.h"
#include "song/presets/PresetModel.h"
#include "song/project/ProjectContents.h"
#include "song/project/internal/ProjectContext.h"
#include "ui/browser/Browser.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/MasterStrip.h"
#include "ui/playlist/Playlist.h"
#include "ui/project/ProjectView.h"
#include "ui/shell/Guide.h"
#include "ui/shell/PackCard.h"
#include "ui/theme/DesignTokens.h"

#include <atomic>
#include <cstdlib>
#include <functional>

namespace
{
using phazite::test::pianoInstrumentPath;
using phazite::test::pianoPackName;

// The Grand Piano preset as Phazite ships it, which names its instrument by the pack's form.
juce::File getGrandPianoPreset()
{
    return phazite::test::getFactoryPresetsFolder().getChildFile ("Sampler/Keys/Grand Piano.phazitepreset");
}

// The browser's row of a preset, as the library lists it.
phazite::LibraryItem makePresetItem (const juce::File& preset)
{
    phazite::LibraryItem item;
    item.kind = phazite::LibraryItem::Kind::preset;
    item.name = preset.getFileNameWithoutExtension();
    item.file = preset;
    item.preset = phazite::readPresetInfo (preset);
    return item;
}

// The window's offer of a pack, set for a test: what it was asked, and the call that puts what was picked once the pack is
// in. It offers the piano's pack alone, as the window offers the packs it knows.
struct OfferForTests
{
    OfferForTests()
    {
        phazite::ui::setPackOffer (
            [this] (const juce::String& pack, const juce::String& forName, std::function<void()> whenInstalled)
            {
                offers.add (pack + ": " + forName);

                if (pack != pianoPackName)
                    return false;

                installed = std::move (whenInstalled);
                return true;
            });
    }

    ~OfferForTests() { phazite::ui::setPackOffer ({}); }

    juce::StringArray offers;
    std::function<void()> installed;

    JUCE_DECLARE_NON_COPYABLE (OfferForTests)
};

// A packs' folder without the piano's pack, the model's for as long as this lives, where the pack is installed when a test
// says (as the download installs it).
struct Packs
{
    phazite::test::TemporaryFolder temp;
    const juce::File folder = temp.folder.getChildFile ("Packs");
    const phazite::test::PacksFolderForTests set { folder };

    void installPiano() const { phazite::test::writePianoPack (folder.getChildFile (pianoPackName)); }

    // Takes the piano's pack out again, once nothing reads its files: on Windows a file a thread still reads (a sampler's
    // instrument loading in the background) can't be deleted, and a pack left half deleted still counts as installed.
    void removePiano() const
    {
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return folder.getChildFile (pianoPackName).deleteRecursively(); }));
    }
};

// The instrument a track's sampler names, as the song keeps it; none for none.
juce::String getInstrumentPathOn (const phazite::Song& song, phazite::TrackID track)
{
    const auto instrument = phazite::getInstrument (song, track);
    return instrument.isValid() ? phazite::makeDeviceHandle (const_cast<phazite::Song&> (song), instrument).getInstrumentPath()
                                : juce::String();
}

// How many samplers of a song name the piano's instrument.
int countPianos (const phazite::ProjectContext& context)
{
    for (const auto& instrument : phazite::getProjectInstruments (context))
        if (instrument.path == pianoInstrumentPath)
            return instrument.uses;

    return 0;
}

// An AppScreen whose packs are Phazite Sounds and the piano's stand-ins, the piano's zip served by its stand-in for the web,
// with a project open and a track selected.
struct PianoScreen
{
    PianoScreen()
    {
        screen.packServer.answer (piano.served.zip, piano.zip);
        screen.session.openAtStartup();
        phazite::test::dispatchPendingMessages();
        REQUIRE (screen.registry.invoke ("track.add"));
        track = phazite::getTrackIDs (getSong()).back();
        screen.session.getContext().getSongSelection().selectOnly (track);
        phazite::test::dispatchPendingMessages();

        // The Grand Piano preset among the library's presets, as the browser's tree finds it by its name (the window's
        // library has no presets beside the test program).
        auto& library = screen.services.library;
        const auto preset = library.getPresetsFolder().getChildFile ("Sampler/Keys/Grand Piano.phazitepreset");
        REQUIRE (preset.getParentDirectory().createDirectory());
        REQUIRE (getGrandPianoPreset().copyFileTo (preset));
        library.refresh();
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    }

    phazite::Song& getSong() { return *phazite::findSong (screen.session.getContext()); }

    // A Sampler on the track, as the device list adds one.
    phazite::DeviceID addSampler()
    {
        for (const auto& type : phazite::getDeviceTypes (screen.session.getContext()))
            if (type.isBuiltIn && type.name == "Sampler")
                return phazite::addDeviceTo (getSong(), track, type, nullptr);

        return {};
    }
    phazite::SoundPack& getPianoPack() const { return *screen.services.soundPacks.find (pianoPackName); }

    phazite::ui::Browser& getBrowser()
    {
        const auto browsers = phazite::test::findAll<phazite::ui::Browser> (screen.shell);
        REQUIRE (browsers.size() == 1);
        return *browsers[0];
    }

    // The browser showing, searched for a row of that name, which it returns where the tree shows it: once the search's
    // results are in (a key pressed while they are still to come waits for them, and acts on them: Browser::queueKey()).
    juce::Rectangle<int> findBrowserRow (const juce::String& name)
    {
        auto& browser = getBrowser();

        if (! browser.isShowing())
            screen.showView<phazite::ui::Browser> ("view.browser");

        browser.getSearchField().setText (name, true);
        auto& tree = browser.getTree();
        juce::Rectangle<int> row;
        INFO (
            [&tree]
            {
                juce::StringArray rows;

                for (int i = 0; i < tree.getNumRowsInTree(); ++i)
                    rows.add (tree.getItemOnRow (i)->getAccessibilityName());

                return rows.joinIntoString (" | ").toStdString();
            }());
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&]
            {
                if (browser.isWaitingForRows())
                    return false;

                for (int i = 0; i < tree.getNumRowsInTree(); ++i)
                    if (auto* item = tree.getItemOnRow (i); item->getAccessibilityName().upToFirstOccurrenceOf (",", false, false) == name)
                    {
                        row = item->getItemPosition (true).withHeight (item->getItemHeight());
                        return true;
                    }

                return false;
            }));
        return row;
    }

    const phazite::test::PackRelease sounds;
    const phazite::test::PianoPackRelease piano;
    phazite::test::AppScreen screen { nullptr, std::nullopt, { sounds.release, piano.served } };
    phazite::TrackID track;
};
} // namespace

//==============================================================================
// The card itself, with the keys and the mouse, in the window.
TEST_CASE ("The pack's card opens from the browser's tree at Enter and at a double-click on the preset's row, and closes at Escape "
           "and at a press around it, putting nothing")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    const auto undoBefore = phazite::describeUndo (&piano.getSong());
    auto& tree = piano.getBrowser().getTree();
    phazite::test::Mouse mouse (tree);

    // Enter on the row: the card. Escape: it goes, nothing put.
    mouse.click (piano.findBrowserRow ("Grand Piano").getCentre());
    tree.grabKeyboardFocus();
    piano.screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&piano] { return piano.screen.shell.getPackCard() != nullptr; }));
    CHECK (piano.screen.shell.getModal()->hasKeyboardFocus (true)); // the keys in the card
    piano.screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    phazite::test::dispatchPendingMessages();
    CHECK (piano.screen.shell.getPackCard() == nullptr);

    // A double-click on the row: the card. A press on the dimmed window around it: it goes, nothing put.
    mouse.doubleClick (piano.findBrowserRow ("Grand Piano").getCentre().translated (-20, 0));
    phazite::test::dispatchPendingMessages();
    REQUIRE (piano.screen.shell.getPackCard() != nullptr);
    // (The backdrop covers the window, and goes with the press: the mouse is the window's.)
    auto& backdrop = piano.screen.shell.getModal()->getBackdrop();
    REQUIRE (backdrop.getBounds() == piano.screen.shell.getLocalBounds());
    REQUIRE_FALSE (piano.screen.shell.getModal()->getCardBounds().contains (4, 4));
    phazite::test::Mouse (piano.screen.shell).click ({ 4, 4 });
    phazite::test::dispatchPendingMessages();
    CHECK (piano.screen.shell.getPackCard() == nullptr);

    CHECK (countPianos (context) == 0);
    CHECK (phazite::describeUndo (&piano.getSong()) == undoBefore);
    CHECK_FALSE (piano.getPianoPack().isInstalled());
}

TEST_CASE ("The pack's card is as big as what it asks, without Maximize, and grows as Download shows its progress; the preset "
           "arrives once the pack is in")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& pack = piano.getPianoPack();
    piano.screen.packServer.holdHalfway (piano.piano.served.zip);
    REQUIRE (piano.getBrowser().place (makePresetItem (getGrandPianoPreset())));
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    auto& modal = *piano.screen.shell.getModal();

    // Its size: its content's, centred, far smaller than the settings' card; no Maximize, and a double-click on its header
    // changes nothing.
    const auto before = modal.getCardBounds();
    CHECK (before.getWidth() == phazite::ui::ModalTint::questionWidth + 2);
    CHECK (before.getHeight() < piano.screen.shell.getHeight() / 2);
    CHECK (std::abs (before.getCentreX() - piano.screen.shell.getWidth() / 2) <= 1);
    CHECK_FALSE (modal.getMaximizeButton().isVisible());
    phazite::test::Mouse (modal).doubleClick ({ modal.getWidth() / 2, 4 });
    CHECK_FALSE (modal.isMaximized());
    CHECK (modal.getCardBounds() == before);

    // Download, pressed with the mouse: its progress on the card, halfway as the server holds the rest, the card taller by it.
    auto& download = card->getRow().getMainButton();
    phazite::test::Mouse (download).click (download.getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return card->getRow().showsProgress() && pack.getProgress() >= 0.4; }));
    CHECK (card->getRow().getStatus().startsWith ("Downloading... "));
    CHECK (card->getRow().getStatus().contains ("% of "));
    CHECK (modal.getCardBounds().getHeight() > before.getHeight());
    CHECK (modal.getCardBounds().getWidth() == before.getWidth());
    CHECK (countPianos (context) == 0);

    // Let go: installed, the card gone, the preset put.
    piano.screen.packServer.letGo();
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&] { return piano.screen.shell.getPackCard() == nullptr && countPianos (context) == 1; }));
    CHECK (pack.isInstalled());
}

TEST_CASE ("Cancel on the pack's card, pressed with the mouse during the download, stops it and puts nothing, and its tooltip "
           "says what it does to a download started there and to one started elsewhere")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& pack = piano.getPianoPack();
    piano.screen.packServer.holdHalfway (piano.piano.served.zip);
    const auto item = makePresetItem (getGrandPianoPreset());
    REQUIRE (piano.getBrowser().place (item));
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    CHECK (card->getCancelButton().getTooltip() == juce::String ("Puts nothing, and stops the download or installation if it started it"));

    auto& download = card->getRow().getMainButton();
    phazite::test::Mouse (download).click (download.getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return card->getRow().showsProgress() && pack.getProgress() >= 0.4; }));
    auto& cancel = card->getCancelButton();
    phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return piano.screen.shell.getPackCard() == nullptr && pack.getState() != phazite::SoundPack::State::downloading; }));
    CHECK_FALSE (pack.isInstalled());
    CHECK (countPianos (context) == 0);

    // A download started elsewhere (the welcome window's) as the card opens: Cancel says it leaves it going, and does.
    pack.download();
    REQUIRE (pack.getState() == phazite::SoundPack::State::downloading);
    REQUIRE (piano.getBrowser().place (item));
    card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    CHECK (card->getCancelButton().getTooltip() == juce::String ("Puts nothing; the download or installation started elsewhere goes on"));
    auto& leave = card->getCancelButton();
    phazite::test::Mouse (leave).click (leave.getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (piano.screen.shell.getPackCard() == nullptr);
    CHECK (pack.getState() == phazite::SoundPack::State::downloading);
    piano.screen.packServer.letGo();
    REQUIRE (phazite::test::waitForSoundPack (pack));
    phazite::test::dispatchPendingMessages();
    CHECK (pack.isInstalled());
    CHECK (countPianos (context) == 0); // installed, but nothing was asked to wait for it
}

TEST_CASE ("Cancel on the pack's card, pressed with the mouse as the pack installs, stops the install it started, puts nothing and "
           "leaves nothing of it")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& pack = piano.getPianoPack();
    std::atomic<bool> unpacking { false };
    phazite::test::holdUnpacking (pack, unpacking);
    REQUIRE (piano.getBrowser().place (makePresetItem (getGrandPianoPreset())));
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);

    auto& download = card->getRow().getMainButton();
    phazite::test::Mouse (download).click (download.getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return unpacking.load(); }));
    REQUIRE (pack.getState() == phazite::SoundPack::State::installing);
    phazite::test::dispatchPendingMessages();
    CHECK (card->ownsWork());
    CHECK (card->getRow().showsProgress());

    auto& cancel = card->getCancelButton();
    phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
    CHECK (piano.screen.shell.getPackCard() == nullptr);
    REQUIRE (phazite::test::waitForSoundPack (pack));
    CHECK (pack.getState() == phazite::SoundPack::State::notInstalled);
    CHECK_FALSE (pack.isInstalled());
    CHECK_FALSE (pack.getFolder().exists());
    CHECK_FALSE (phazite::SoundPack::getWorkFolderOf (pack.getFolder().getParentDirectory()).exists());
    phazite::test::dispatchPendingMessages();
    CHECK (countPianos (context) == 0);
}

TEST_CASE ("Cancel pressed on the pack's card in the turn between the pack's arrival and the preset's put puts nothing")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    REQUIRE (piano.getBrowser().place (makePresetItem (getGrandPianoPreset())));
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    REQUIRE (card->onInstalled != nullptr);
    const auto undoBefore = phazite::describeUndo (&piano.getSong());

    // The pack in (as its download would leave it), the card told: its put waits for the next turn of the message loop. Cancel,
    // pressed before that turn, closes the card, and the put that comes finds it closed.
    phazite::test::writePianoPack (piano.getPianoPack().getFolder());
    card->onInstalled();
    auto& cancel = card->getCancelButton();
    phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
    CHECK (piano.screen.shell.getPackCard() == nullptr);
    phazite::test::dispatchPendingMessages();
    CHECK (countPianos (context) == 0);
    CHECK (phazite::describeUndo (&piano.getSong()) == undoBefore);
}

TEST_CASE ("Presets asked for while the card for their pack shows join it: one card, and once the pack is in each is put where it "
           "was asked, in the order asked, each its own undo step")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& song = piano.getSong();
    const auto item = makePresetItem (getGrandPianoPreset());

    // Three tracks, the preset asked for on each in turn, as three files dropped from Explorer at once would ask.
    std::vector<phazite::TrackID> tracks { piano.track };

    for (int i = 0; i < 2; ++i)
    {
        REQUIRE (piano.screen.registry.invoke ("track.add"));
        tracks.push_back (phazite::getTrackIDs (song).back());
    }

    phazite::ui::PackCard* first = nullptr;

    for (const auto track : tracks)
    {
        context.getSongSelection().selectOnly (track);
        phazite::test::dispatchPendingMessages();
        REQUIRE (piano.getBrowser().place (item));
        REQUIRE (piano.screen.shell.getPackCard() != nullptr);

        if (first == nullptr)
            first = piano.screen.shell.getPackCard();

        CHECK (piano.screen.shell.getPackCard() == first); // the same card throughout
    }

    CHECK (countPianos (context) == 0);
    first->getRow().getMainButton().triggerClick();
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&] { return piano.screen.shell.getPackCard() == nullptr && countPianos (context) == 3; }));

    for (const auto track : tracks)
        CHECK (getInstrumentPathOn (song, track) == pianoInstrumentPath);

    // Each its own step, the last asked the last put: Undo takes the third track's first, then the second's.
    phazite::undo (song);
    CHECK (getInstrumentPathOn (song, tracks[2]).isEmpty());
    CHECK (getInstrumentPathOn (song, tracks[1]) == pianoInstrumentPath);
    phazite::undo (song);
    CHECK (getInstrumentPathOn (song, tracks[1]).isEmpty());
    CHECK (getInstrumentPathOn (song, tracks[0]) == pianoInstrumentPath);
    phazite::undo (song);
    CHECK (countPianos (context) == 0);
}

TEST_CASE ("A preset asked for once its pack is in, before the presets asked for earlier are put, is put after them")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& song = piano.getSong();
    const auto first = piano.track;
    REQUIRE (piano.screen.registry.invoke ("track.add"));
    const auto second = phazite::getTrackIDs (song).back();
    const auto preset = getGrandPianoPreset();

    REQUIRE (phazite::ui::placePreset (context, preset, first) == phazite::ui::PresetPick::offered);
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);

    // The pack in (as its download leaves it), the card told: the first preset's put waits for the next turn. The preset asked
    // for in that turn, whose instrument is there now, waits behind it.
    phazite::test::writePianoPack (piano.getPianoPack().getFolder());
    card->onInstalled();
    CHECK (phazite::ui::placePreset (context, preset, second) == phazite::ui::PresetPick::offered);
    CHECK (countPianos (context) == 0);

    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countPianos (context) == 2; }));
    CHECK (piano.screen.shell.getPackCard() == nullptr);

    // In the order asked: Undo takes the second's first.
    phazite::undo (song);
    CHECK (getInstrumentPathOn (song, second).isEmpty());
    CHECK (getInstrumentPathOn (song, first) == pianoInstrumentPath);

    // None waits now: the preset is put at once.
    CHECK (phazite::ui::placePreset (context, preset, second) == phazite::ui::PresetPick::put);
    CHECK (countPianos (context) == 2);
}

TEST_CASE ("Another pack's preset asked for while a pack's card shows waits in a line of its own: its card shows once the first's "
           "presets are put, or the first is cancelled, and nothing asked for is dropped")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    const auto preset = getGrandPianoPreset();
    const juce::String other = "Ganjo"; // one of the catalogue's packs, which no test installs
    REQUIRE (piano.screen.services.soundPacks.find (other) != nullptr);
    auto othersPut = 0;
    const auto askOther = [&] { return phazite::ui::offerPack (context, other, "Banjo", [&othersPut] { ++othersPut; }); };
    const auto getShownPack = [&piano]
    {
        auto* card = piano.screen.shell.getPackCard();
        return card != nullptr ? card->getPack().getRelease().name : juce::String();
    };

    SUBCASE ("the first pack installed")
    {
        REQUIRE (phazite::ui::placePreset (context, preset, piano.track) == phazite::ui::PresetPick::offered);
        REQUIRE (getShownPack() == pianoPackName);
        CHECK (askOther()); // waits behind the piano's card
        CHECK (askOther());
        CHECK (getShownPack() == pianoPackName);

        phazite::test::writePianoPack (piano.getPianoPack().getFolder());
        piano.screen.shell.getPackCard()->onInstalled();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countPianos (context) == 1; }));
        CHECK (getShownPack() == other); // the next line's card, nothing of it put yet
        CHECK (othersPut == 0);

        piano.screen.shell.getPackCard()->onInstalled();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return othersPut == 2; }));
        CHECK (piano.screen.shell.getPackCard() == nullptr);
        CHECK (countPianos (context) == 1);
    }

    SUBCASE ("the first pack's card cancelled")
    {
        REQUIRE (phazite::ui::placePreset (context, preset, piano.track) == phazite::ui::PresetPick::offered);
        CHECK (askOther());
        auto& cancel = piano.screen.shell.getPackCard()->getCancelButton();
        phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
        CHECK (getShownPack() == other);

        piano.screen.shell.getPackCard()->onInstalled();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return othersPut == 1; }));
        CHECK (countPianos (context) == 0);
        CHECK (piano.screen.shell.getPackCard() == nullptr);
    }
}

TEST_CASE (
    "Another card shown over the pack's card (Get More Plug-ins and Sound Packs) drops nothing: the pack's card shows again once it closes, "
    "the download it started goes on meanwhile, and the presets asked for are put once, in the order asked")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& song = piano.getSong();
    auto& shell = piano.screen.shell;
    auto& pack = piano.getPianoPack();
    const auto first = piano.track;
    REQUIRE (piano.screen.registry.invoke ("track.add"));
    const auto second = phazite::getTrackIDs (song).back();
    const auto preset = getGrandPianoPreset();
    piano.screen.packServer.holdHalfway (piano.piano.served.zip);

    REQUIRE (phazite::ui::placePreset (context, preset, first) == phazite::ui::PresetPick::offered);
    REQUIRE (phazite::ui::placePreset (context, preset, second) == phazite::ui::PresetPick::offered);
    auto* card = shell.getPackCard();
    REQUIRE (card != nullptr);
    auto& download = card->getRow().getMainButton();
    phazite::test::Mouse (download).click (download.getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return pack.getProgress() >= 0.4; }));

    // Another card over it: the pack's card goes, the download goes on. (The settings, by their key, in MainWindowTests.cpp.)
    const auto showOtherCard = [&]
    {
        REQUIRE (piano.screen.registry.invoke ("browser.getMore"));
        phazite::test::dispatchPendingMessages();
        REQUIRE (shell.getModal() != nullptr);
        CHECK (shell.getPackCard() == nullptr);
        CHECK (pack.getState() == phazite::SoundPack::State::downloading);
    };

    // Once each, in the order asked: Undo takes the second's first.
    const auto checkPutInOrder = [&]
    {
        CHECK (getInstrumentPathOn (song, first) == pianoInstrumentPath);
        CHECK (getInstrumentPathOn (song, second) == pianoInstrumentPath);
        phazite::undo (song);
        CHECK (getInstrumentPathOn (song, second).isEmpty());
        CHECK (getInstrumentPathOn (song, first) == pianoInstrumentPath);
    };

    // Closed with its Close button, as the user closes it.
    const auto closeOtherCard = [&]
    {
        auto& close = shell.getModal()->getCloseButton();
        phazite::test::Mouse (close).click (close.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
    };

    SUBCASE ("the other card closed while it downloads, then the download let go")
    {
        showOtherCard();
        closeOtherCard();
        card = shell.getPackCard();
        REQUIRE (card != nullptr); // again, the download still its own
        CHECK (card->getCancelButton().getTooltip()
               == juce::String ("Puts nothing, and stops the download or installation if it started it"));
        CHECK (pack.getState() == phazite::SoundPack::State::downloading);
        CHECK (countPianos (context) == 0);

        piano.screen.packServer.letGo();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return shell.getPackCard() == nullptr && countPianos (context) == 2; }));
        checkPutInOrder();
    }

    SUBCASE ("the download let go while the other card shows, then that card closed")
    {
        showOtherCard();
        piano.screen.packServer.letGo();
        REQUIRE (phazite::test::waitForSoundPack (pack));
        phazite::test::dispatchPendingMessages();
        CHECK (pack.isInstalled());
        CHECK (countPianos (context) == 0); // they wait for the other card to close
        closeOtherCard();
        CHECK (shell.getPackCard() == nullptr);
        CHECK (countPianos (context) == 2);
        checkPutInOrder();
    }

    SUBCASE ("the card's download stopped while the other card shows and another started there: the card shown again leaves it")
    {
        showOtherCard();
        pack.cancel(); // as the page's row's Cancel, then its Install, do
        REQUIRE (phazite::test::waitForSoundPack (pack));
        pack.download();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return pack.getProgress() >= 0.4; }));
        closeOtherCard();
        card = shell.getPackCard();
        REQUIRE (card != nullptr);
        CHECK_FALSE (card->ownsWork());
        CHECK (card->getCancelButton().getTooltip()
               == juce::String ("Puts nothing; the download or installation started elsewhere goes on"));

        auto& cancel = card->getCancelButton();
        phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
        CHECK (shell.getPackCard() == nullptr);
        CHECK (pack.getState() == phazite::SoundPack::State::downloading); // the page's download goes on

        piano.screen.packServer.letGo();
        REQUIRE (phazite::test::waitForSoundPack (pack));
        phazite::test::dispatchPendingMessages();
        CHECK (pack.isInstalled());
        CHECK (countPianos (context) == 0); // Cancel dropped what waited for it
    }

    SUBCASE ("Cancel on the card shown again")
    {
        showOtherCard();
        closeOtherCard();
        card = shell.getPackCard();
        REQUIRE (card != nullptr);
        auto& cancel = card->getCancelButton();
        phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&] { return shell.getPackCard() == nullptr && pack.getState() != phazite::SoundPack::State::downloading; }));
        CHECK_FALSE (pack.isInstalled());
        phazite::test::dispatchPendingMessages();
        CHECK (countPianos (context) == 0);
    }
}

TEST_CASE ("Swap kept with Enter and a device's Presets menu, each through the window's card: the preset goes into the device once "
           "the pack is downloaded")
{
    PianoScreen piano;
    auto& song = piano.getSong();
    const auto sampler = piano.addSampler();
    REQUIRE (sampler.isValid());
    phazite::test::dispatchPendingMessages();
    auto& browser = piano.getBrowser();
    const auto instrumentOf = [&] { return phazite::makeDeviceHandle (song, sampler).getInstrumentPath(); };

    // Swap: Enter on the preset's row offers the pack; Download, and it is tried and kept, the swap over.
    browser.startSwap (sampler);
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isSwapping());
    phazite::test::Mouse mouse (browser.getTree());
    mouse.click (piano.findBrowserRow ("Grand Piano").getCentre());
    REQUIRE (browser.isSwapping());
    browser.getTree().grabKeyboardFocus();
    piano.screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&piano] { return piano.screen.shell.getPackCard() != nullptr; }));
    auto* card = piano.screen.shell.getPackCard();
    CHECK (instrumentOf().isEmpty());
    card->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return piano.screen.shell.getPackCard() == nullptr && instrumentOf() == pianoInstrumentPath; }));
    CHECK_FALSE (browser.isSwapping());

    // The Presets menu, with the pack gone again (once its instrument is read whole, so that no load finds it going): the
    // card, then the preset loaded into the device.
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            return phazite::getInstrumentInfo (phazite::makeDeviceHandle (song, sampler)).state == phazite::InstrumentInfo::State::loaded;
        }));
    piano.getPianoPack().getFolder().deleteRecursively();
    {
        const phazite::UndoStep step (song, "Clear");
        phazite::setDeviceSound (song, sampler, phazite::schema::samplerInstrument, {});
    }
    REQUIRE (phazite::test::runMenuItem (browser.getDevicePresetMenu (sampler, "Sampler"), { "Keys", "Grand Piano" }));
    card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    card->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return piano.screen.shell.getPackCard() == nullptr && instrumentOf() == pianoInstrumentPath; }));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            return phazite::getInstrumentInfo (phazite::makeDeviceHandle (song, sampler)).state == phazite::InstrumentInfo::State::loaded;
        }));
}

//==============================================================================
TEST_CASE ("A preset whose pack isn't installed, dropped on the playlist, a track's strip or the master's, offers its pack, and "
           "goes where it was dropped once the pack is in, as one undo step")
{
    const Packs packs;
    phazite::test::PlaylistScreen screen;
    OfferForTests offer;
    auto& song = screen.getSong();
    phazite::test::UndoCheck undo (song);
    const auto preset = getGrandPianoPreset();
    REQUIRE (phazite::findPackMissingFor (preset) == pianoPackName);
    const auto item = makePresetItem (preset);
    juce::DragAndDropTarget& target = screen.playlist;
    const auto over = [&screen] (const juce::var& description, juce::Point<int> inLanes)
    {
        return juce::DragAndDropTarget::SourceDetails (description, &screen.playlist,
                                                       screen.playlist.getLocalPoint (screen.lanes, inLanes));
    };

    // Each drop offers the pack, for the preset by its name, and changes nothing yet; then the pack goes in, and the preset
    // goes where it was dropped, as one step.
    const auto dropThenInstall = [&] (const juce::String& where, const std::function<void()>& drop)
    {
        INFO (where);
        offer.offers.clear();
        offer.installed = nullptr;
        const auto pianosBefore = countPianos (screen.context);
        undo.check (where + ", offered", drop);
        CHECK (offer.offers == juce::StringArray { pianoPackName + ": Grand Piano" });
        REQUIRE (offer.installed != nullptr);
        CHECK (countPianos (screen.context) == pianosBefore);

        packs.installPiano();
        undo.check (where + ", put once the pack is in", [&] { offer.installed(); });
        CHECK (countPianos (screen.context) == pianosBefore + 1);
        packs.removePiano(); // for the next way
    };

    // On a track of the playlist.
    dropThenInstall ("on a track", [&] { target.itemDropped (over (phazite::ui::toDragDescription (item), screen.at (2.0, 0))); });
    CHECK (getInstrumentPathOn (song, screen.tracks[0]) == pianoInstrumentPath);

    // From Explorer onto a track.
    juce::FileDragAndDropTarget& files = screen.playlist;
    const auto fromExplorer = screen.playlist.getLocalPoint (screen.lanes, screen.at (2.0, 1));
    files.filesDropped ({ preset.getFullPathName() }, fromExplorer.x, fromExplorer.y);
    CHECK (getInstrumentPathOn (song, screen.tracks[1]).isEmpty());
    CHECK (offer.offers.size() == 2);
    packs.installPiano();
    offer.installed();
    CHECK (getInstrumentPathOn (song, screen.tracks[1]) == pianoInstrumentPath);
    packs.removePiano();

    // On a track's strip in the mixer.
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, screen.context, screen.tracks[2] };
    dropThenInstall ("on a track's strip",
                     [&]
                     {
                         juce::DragAndDropTarget& onStrip = strip;
                         onStrip.itemDropped ({ phazite::ui::toDragDescription (item), &strip, { 10, 10 } });
                     });
    CHECK (getInstrumentPathOn (song, screen.tracks[2]) == pianoInstrumentPath);

    // On the master's: a new track, as an instrument dropped there makes.
    phazite::ui::MasterStrip master { commands, screen.context };
    const auto tracksBefore = phazite::getTrackIDs (song).size();
    dropThenInstall ("on the master's strip",
                     [&]
                     {
                         juce::DragAndDropTarget& onMaster = master;
                         onMaster.itemDropped ({ phazite::ui::toDragDescription (item), &master, { 10, 10 } });
                     });
    const auto tracks = phazite::getTrackIDs (song);
    REQUIRE (tracks.size() == tracksBefore + 1);
    CHECK (getInstrumentPathOn (song, tracks.back()) == pianoInstrumentPath);

    undo.walkBackAndForth();
}

TEST_CASE ("A preset offered its pack puts nothing once the pack is in where it was to go has gone, or another project opened")
{
    const Packs packs;
    OfferForTests offer;
    phazite::test::TestSong song;
    const auto preset = getGrandPianoPreset();
    const auto second = phazite::addTrackAtEnd (*phazite::findSong (song.context), false, nullptr);

    // Its track deleted meanwhile: nothing, and no step.
    REQUIRE (phazite::ui::placePreset (song.context, preset, second) == phazite::ui::PresetPick::offered);
    REQUIRE (offer.installed != nullptr);
    {
        auto& s = *phazite::findSong (song.context);
        const phazite::UndoStep step (s, "Delete Track");
        phazite::deleteTracks (s, { second }, nullptr);
    }

    const auto stepsBefore = phazite::describeUndo (phazite::findSong (song.context));
    packs.installPiano();
    offer.installed();
    CHECK (phazite::describeUndo (phazite::findSong (song.context)) == stepsBefore);
    CHECK (countPianos (song.context) == 0);

    // Another project opened meanwhile (the same file opened again is another project): nothing goes into it.
    packs.removePiano();
    offer.installed = nullptr;
    REQUIRE (phazite::ui::placePreset (song.context, preset, song.firstTrack) == phazite::ui::PresetPick::offered);
    REQUIRE (offer.installed != nullptr);
    song.reopen();
    packs.installPiano();
    offer.installed();
    CHECK (countPianos (song.context) == 0);
    CHECK (getInstrumentPathOn (*phazite::findSong (song.context), song.firstTrack).isEmpty());
}

TEST_CASE ("A preset whose pack is missing goes in as it is where no offer is set, or the offer doesn't know its pack")
{
    const Packs packs;
    phazite::test::TestSong song;
    const auto preset = getGrandPianoPreset();

    // No offer (no window): put at once, its instrument missing, which its load says.
    REQUIRE (phazite::ui::placePreset (song.context, preset, song.firstTrack) == phazite::ui::PresetPick::put);
    CHECK (getInstrumentPathOn (*phazite::findSong (song.context), song.firstTrack) == pianoInstrumentPath);
    CHECK_FALSE (phazite::ui::needsPackOffer (preset));

    // An offer that knows only another pack: put at once too.
    phazite::ui::setPackOffer ([] (const juce::String&, const juce::String&, std::function<void()>) { return false; });
    const auto second = phazite::addTrackAtEnd (*phazite::findSong (song.context), false, nullptr);
    CHECK (phazite::ui::needsPackOffer (preset));
    REQUIRE (phazite::ui::placePreset (song.context, preset, second) == phazite::ui::PresetPick::put);
    CHECK (getInstrumentPathOn (*phazite::findSong (song.context), second) == pianoInstrumentPath);
    phazite::ui::setPackOffer ({});

    // A preset of no pack is never offered one.
    OfferForTests offer;
    const auto own = phazite::test::getFactoryPresetsFolder().getChildFile ("Sampler/Default/Sampler.phazitepreset");

    if (own.existsAsFile())
    {
        CHECK_FALSE (phazite::ui::needsPackOffer (own));
        CHECK (phazite::ui::placePreset (song.context, own, song.firstTrack) == phazite::ui::PresetPick::put);
        CHECK (offer.offers.isEmpty());
    }
}

TEST_CASE ("Swap and a device's Presets menu offer a preset's missing pack: Swap doesn't try it as it moves over it, and keeps it "
           "once the pack is in")
{
    const Packs packs;
    OfferForTests offer;
    phazite::test::TestSong song;
    const auto sampler = song.setInstrument (song.firstTrack, "phaziteSampler");
    REQUIRE (sampler.isValid());

    // The browser over a factory folder that holds the Grand Piano preset.
    phazite::test::TemporaryFolder temp;
    const auto factory = temp.folder.getChildFile ("Factory");
    const auto preset = factory.getChildFile ("Sampler/Keys/Grand Piano.phazitepreset");
    REQUIRE (preset.getParentDirectory().createDirectory());
    REQUIRE (getGrandPianoPreset().copyFileTo (preset));
    phazite::SoundPack sounds { temp.folder.getChildFile ("Sounds' Packs") }; // not installed
    phazite::Settings settings;
    phazite::Library library { phazite::test::getEngineContext(), settings, {}, temp.folder.getChildFile ("Presets"), factory };
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    const auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    phazite::ui::Browser browser { library, *previewer, sounds, settings, song.context };
    phazite::test::TestWindow window { browser, 320, 700 };
    phazite::test::dispatchPendingMessages();
    const auto item = makePresetItem (preset);

    // Swap: moving over it tries nothing; Enter offers the pack, the swap open meanwhile.
    browser.startSwap (sampler);
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isSwapping());
    browser.preview (item);
    REQUIRE (browser.getSwap() != nullptr);
    CHECK (browser.getSwap()->getTried() == juce::File());
    CHECK (browser.place (item));
    CHECK (offer.offers == juce::StringArray { pianoPackName + ": Grand Piano" });
    CHECK (browser.isSwapping());
    CHECK (phazite::makeDeviceHandle (*phazite::findSong (song.context), sampler).getInstrumentPath().isEmpty());

    // Once the pack is in: tried and kept, as one step, the swap over.
    packs.installPiano();
    phazite::test::UndoCheck undo (song.context);
    undo.check ("kept once the pack is in", [&] { offer.installed(); });
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (browser.isSwapping());
    CHECK (phazite::makeDeviceHandle (*phazite::findSong (song.context), sampler).getInstrumentPath() == pianoInstrumentPath);

    // The swap ended (Esc) before the pack is in: nothing is tried.
    packs.removePiano();
    {
        const phazite::UndoStep step (*phazite::findSong (song.context), "Clear");
        phazite::setDeviceSound (*phazite::findSong (song.context), sampler, phazite::schema::samplerInstrument, {});
    }
    browser.startSwap (sampler);
    phazite::test::dispatchPendingMessages();
    offer.installed = nullptr;
    CHECK (browser.place (item));
    REQUIRE (offer.installed != nullptr);
    window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (browser.isSwapping());
    packs.installPiano();
    offer.installed();
    CHECK (phazite::makeDeviceHandle (*phazite::findSong (song.context), sampler).getInstrumentPath().isEmpty());

    // The device's Presets menu: offered, then loaded into the device once the pack is in.
    packs.removePiano();
    offer.offers.clear();
    offer.installed = nullptr;
    REQUIRE (phazite::test::runMenuItem (browser.getDevicePresetMenu (sampler, "Sampler"), { "Keys", "Grand Piano" }));
    CHECK (offer.offers == juce::StringArray { pianoPackName + ": Grand Piano" });
    REQUIRE (offer.installed != nullptr);
    packs.installPiano();
    offer.installed();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::makeDeviceHandle (*phazite::findSong (song.context), sampler).getInstrumentPath() == pianoInstrumentPath; }));
}

TEST_CASE ("Swap doesn't try a preset whose pack is in while presets asked for before still wait for it, and keeps it after them")
{
    PianoScreen piano;
    auto& context = piano.screen.session.getContext();
    auto& song = piano.getSong();
    const auto sampler = piano.addSampler();
    REQUIRE (sampler.isValid());
    REQUIRE (piano.screen.registry.invoke ("track.add"));
    const auto other = phazite::getTrackIDs (song).back();
    phazite::test::dispatchPendingMessages();
    const auto preset = getGrandPianoPreset();
    const auto instrumentOf = [&] { return phazite::makeDeviceHandle (song, sampler).getInstrumentPath(); };

    // A preset asked for on the other track: its card. The pack in (as its download leaves it), the card not told yet.
    REQUIRE (phazite::ui::placePreset (context, preset, other) == phazite::ui::PresetPick::offered);
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    phazite::test::writePianoPack (piano.getPianoPack().getFolder());

    // Swap moves over the preset: it tries nothing, as the preset would wait behind the one asked for; Enter joins the line.
    auto& browser = piano.getBrowser();
    browser.startSwap (sampler);
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isSwapping());
    const auto item = makePresetItem (preset);
    browser.preview (item);
    REQUIRE (browser.getSwap() != nullptr);
    CHECK (browser.getSwap()->getTried() == juce::File());
    CHECK (instrumentOf().isEmpty());
    CHECK (browser.place (item));
    CHECK (browser.isSwapping());
    CHECK (instrumentOf().isEmpty());

    // The card told: the one asked for first is put first, then the swap's, kept.
    card->onInstalled();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return instrumentOf() == pianoInstrumentPath && getInstrumentPathOn (song, other) == pianoInstrumentPath; }));
    CHECK (piano.screen.shell.getPackCard() == nullptr);
    CHECK_FALSE (browser.isSwapping());
    phazite::undo (song);
    CHECK (instrumentOf().isEmpty());
    CHECK (getInstrumentPathOn (song, other) == pianoInstrumentPath);
}

//==============================================================================
TEST_CASE ("The window's card offers a preset's pack as it is picked in the browser: Download puts it on the selected track once "
           "the pack is in, and Cancel stops its download and puts nothing")
{
    PianoScreen piano;
    auto& browser = piano.getBrowser();
    const auto item = makePresetItem (getGrandPianoPreset());
    auto& context = piano.screen.session.getContext();
    auto& pack = piano.getPianoPack();
    REQUIRE_FALSE (pack.isInstalled());

    // The browser marks it, its hover help with the pack's size.
    CHECK (browser.findMissingPack (item) == &pack);

    // Cancel: the card goes, its download stopped, nothing put.
    piano.screen.packServer.hold (piano.piano.served.zip);
    REQUIRE (browser.place (item));
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    CHECK (card->getMessage()
           == "Grand Piano needs the Phazite Grand Piano pack (" + juce::File::descriptionOfSizeInBytes (piano.piano.release.size) + ").");
    card->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&pack] { return pack.getState() == phazite::SoundPack::State::downloading; }));
    card->getCancelButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return piano.screen.shell.getPackCard() == nullptr && pack.getState() != phazite::SoundPack::State::downloading; }));
    CHECK_FALSE (pack.isInstalled());
    CHECK (countPianos (context) == 0);

    // Download: installed from its release, the card goes and the preset goes on the selected track, as one step.
    piano.screen.packServer.forget (piano.piano.served.zip); // held no more
    piano.screen.packServer.answer (piano.piano.served.zip, piano.piano.zip);
    REQUIRE (browser.place (item));
    card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    phazite::test::UndoCheck undo (context);
    undo.check ("the preset put once its pack is downloaded",
                [&]
                {
                    card->getRow().getMainButton().triggerClick();
                    REQUIRE (phazite::test::dispatchMessagesUntil (
                        [&] { return piano.screen.shell.getPackCard() == nullptr && countPianos (context) == 1; }));
                });
    CHECK (pack.isInstalled());
    CHECK (getInstrumentPathOn (piano.getSong(), piano.track) == pianoInstrumentPath);
    CHECK (phazite::describeUndo (&piano.getSong()).contains ("Grand Piano"));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            return phazite::getInstrumentInfo (
                       phazite::makeDeviceHandle (piano.getSong(), phazite::getInstrument (piano.getSong(), piano.track)))
                       .state
                   == phazite::InstrumentInfo::State::loaded;
        }));

    // Installed: no mark, and picked again it goes in at once.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return browser.findMissingPack (item) == nullptr; }));
    REQUIRE (browser.place (item));
    CHECK (piano.screen.shell.getPackCard() == nullptr);
}

TEST_CASE ("A project whose sampler names a missing pack's instrument plays it once the pack is in, and its row in the Project "
           "view offers the pack")
{
    juce::StringArray told; // what the window says, as an alert
    PianoScreen piano;
    piano.screen.session.onError = [&told] (const juce::String& title, const juce::String& message) { told.add (title + ": " + message); };
    auto& song = piano.getSong();
    const auto sampler = piano.addSampler();
    REQUIRE (sampler.isValid());
    {
        const phazite::UndoStep step (song, "Name the Piano");
        phazite::setDeviceSound (song, sampler, phazite::schema::samplerInstrument, pianoInstrumentPath);
    }

    const auto handle = phazite::makeDeviceHandle (song, sampler);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::getInstrumentInfo (handle).state == phazite::InstrumentInfo::State::failed; }));
    CHECK (phazite::getInstrumentInfo (handle).problem == phazite::sfz::Problem::fileMissing);

    // Said once: the pack, and where the window offers it.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&told] { return ! told.isEmpty(); }));
    CHECK (told.size() == 1);
    CHECK (told[0].contains ("needs the Phazite Grand Piano pack"));
    CHECK (told[0].contains ("Project view"));

    // Its row: missing, its action a download, which offers the pack.
    REQUIRE (piano.screen.registry.invoke ("view.project"));
    phazite::test::dispatchPendingMessages();
    auto& view = *phazite::test::findAll<phazite::ui::ProjectView> (piano.screen.shell).getFirst();
    REQUIRE (view.isShowing());
    view.refreshNow();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            view.refreshNow();
            return view.getNumAudioFiles() == 1 && view.describeAudioFile (0).contains ("missing");
        }));
    // Its hover help names the file and the pack as a user reads them, never the saved name; its action is the download.
    const auto tip = view.getAudioList().getListBoxModel()->getTooltipForRow (0);
    CHECK (tip.contains ("the Phazite Grand Piano pack isn't installed here"));
    CHECK (tip.startsWith ("Grand Piano.sfz: missing"));
    CHECK_FALSE (tip.contains ("pack:"));
    CHECK (view.offersPack (0));

    auto located = 0;
    view.chooseReplacement = [&located] (const phazite::ProjectAudioFile&, std::function<void (const juce::File&)>) { ++located; };
    view.getAudioList().getListBoxModel()->returnKeyPressed (0); // as a double-click does
    CHECK (located == 0);                                        // not Locate...
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    CHECK (card->getMessage().startsWith ("Grand Piano needs the Phazite Grand Piano pack"));

    // Downloaded: its sampler reads it, and the row is found.
    card->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::getInstrumentInfo (handle).state == phazite::InstrumentInfo::State::loaded; }));
    CHECK (piano.screen.shell.getPackCard() == nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            view.refreshNow();
            return view.getNumAudioFiles() == 1 && ! view.describeAudioFile (0).contains ("missing");
        }));
    CHECK (told.size() == 1); // said once

    // The pack installed but the instrument's file gone from it: Locate..., not a download the window wouldn't offer.
    REQUIRE (piano.getPianoPack().getFolder().getChildFile ("Grand Piano.sfz").deleteFile());
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            view.refreshNow();
            return view.getNumAudioFiles() == 1 && view.describeAudioFile (0).contains ("missing");
        }));
    CHECK_FALSE (view.offersPack (0));
    CHECK_FALSE (view.getAudioList().getListBoxModel()->getTooltipForRow (0).contains ("isn't installed"));
    view.getAudioList().getListBoxModel()->returnKeyPressed (0);
    CHECK (located == 1);
    CHECK (piano.screen.shell.getPackCard() == nullptr);
}

TEST_CASE ("A project whose sampler names a program of a catalogue's pack not installed offers that pack in the Project view, and "
           "plays it once it is in")
{
    const phazite::test::StandInPackRelease strings;
    phazite::Catalogue catalogue;
    catalogue.entries.push_back (strings.served);
    phazite::test::AppScreen screen { nullptr, catalogue };
    screen.packServer.answer (strings.servedRelease.zip, strings.zip);
    juce::StringArray told;
    screen.session.onError = [&told] (const juce::String& title, const juce::String& message) { told.add (title + ": " + message); };
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("track.add"));
    auto& song = *phazite::findSong (screen.session.getContext());
    const auto track = phazite::getTrackIDs (song).back();
    phazite::DeviceID sampler;

    for (const auto& type : phazite::getDeviceTypes (screen.session.getContext()))
        if (type.isBuiltIn && type.name == "Sampler")
            sampler = phazite::addDeviceTo (song, track, type, nullptr);

    REQUIRE (sampler.isValid());
    const juce::String program = "pack:" + phazite::test::standInPackName + "/Bowed.sfz";
    {
        const phazite::UndoStep step (song, "Name the Strings");
        phazite::setDeviceSound (song, sampler, phazite::schema::samplerInstrument, program);
    }

    const auto handle = phazite::makeDeviceHandle (song, sampler);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::getInstrumentInfo (handle).state == phazite::InstrumentInfo::State::failed; }));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&told] { return ! told.isEmpty(); }));
    CHECK (told[0].contains ("needs the Stand-In Strings pack"));

    REQUIRE (screen.registry.invoke ("view.project"));
    phazite::test::dispatchPendingMessages();
    auto& view = *phazite::test::findAll<phazite::ui::ProjectView> (screen.shell).getFirst();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            view.refreshNow();
            return view.getNumAudioFiles() == 1 && view.describeAudioFile (0).contains ("missing");
        }));
    CHECK (view.offersPack (0));
    CHECK (view.getAudioList().getListBoxModel()->getTooltipForRow (0).contains ("the Stand-In Strings pack isn't installed here"));

    view.getAudioList().getListBoxModel()->returnKeyPressed (0);
    auto* card = screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    CHECK (&card->getPack() == screen.services.soundPacks.find (phazite::test::standInPackName));

    card->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::getInstrumentInfo (handle).state == phazite::InstrumentInfo::State::loaded; }));
    CHECK (screen.shell.getPackCard() == nullptr);
    CHECK (screen.services.soundPacks.find (phazite::test::standInPackName)->isInstalled());
    CHECK (told.size() == 1);
}

TEST_CASE ("A pack once installed lists as a folder under Sounds, with its instrument, whose recordings the library never lists or "
           "finds")
{
    phazite::test::TemporaryFolder temp;
    const auto packsFolder = temp.folder.getChildFile ("Packs");
    const phazite::test::PacksFolderForTests set (packsFolder);
    const phazite::test::PackRelease soundsRelease;
    const phazite::test::PianoPackRelease pianoRelease;
    phazite::test::PackServer server;
    server.answer (soundsRelease.release.zip, soundsRelease.zip);
    server.answer (pianoRelease.release.zip, pianoRelease.zip);
    phazite::SoundPacks packs (packsFolder, { soundsRelease.release, pianoRelease.release }, server.getOpener());
    auto& sounds = packs.getPhaziteSounds();
    auto& piano = *packs.find (pianoPackName);
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, sounds.getFolder(), {}, {}, {}, nullptr,
                              packs.getOtherFolders());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    const phazite::BrowserModel model { library, sounds };
    const auto soundsPlace = [&model]
    {
        for (const auto& place : model.getPlaces())
            if (place.kind == phazite::BrowserPlace::Kind::sounds)
                return place;

        FAIL ("no Sounds");
        return phazite::BrowserPlace();
    };
    const auto names = [] (const std::vector<phazite::LibraryItem>& items)
    {
        juce::StringArray listed;

        for (const auto& item : items)
            listed.add (item.name);

        return listed;
    };

    // Neither installed: Sounds offers Phazite Sounds alone, and nothing at the top names a pack.
    auto contents = model.getContents (soundsPlace(), {});
    CHECK (contents.offersSoundPack);
    CHECK (contents.items.empty());

    for (const auto& place : model.getPlaces())
        CHECK_FALSE (place.name.contains ("Piano"));

    // The piano's installed: its folder under Sounds, though Phazite Sounds aren't.
    piano.download();
    REQUIRE (phazite::test::waitForSoundPack (piano));
    REQUIRE (piano.isInstalled());
    library.refresh();
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    contents = model.getContents (soundsPlace(), {});
    CHECK (contents.offersSoundPack);
    REQUIRE (names (contents.items) == juce::StringArray { pianoPackName });
    CHECK (contents.items[0].kind == phazite::LibraryItem::Kind::folder);

    // In it, its instrument, and not the folder of its recordings.
    const auto inPack = library.listFolder (contents.items[0].file);
    CHECK (names (inPack).contains ("Grand Piano"));
    CHECK_FALSE (names (inPack).contains ("Samples"));

    // Under Instruments, its instrument; search finds it, and none of its recordings.
    for (const auto& place : model.getPlaces())
        if (place.kind == phazite::BrowserPlace::Kind::instruments)
            CHECK (names (model.getContents (place, {}).items).contains ("Grand Piano"));

    CHECK (names (library.search ("Grand Piano")).contains ("Grand Piano"));
    CHECK (library.search ("C4").empty());
    CHECK (library.search ("Samples").empty());

    // With Phazite Sounds installed too: its folders, then the piano's.
    sounds.download();
    REQUIRE (phazite::test::waitForSoundPack (sounds));
    REQUIRE (sounds.isInstalled());
    library.refresh();
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    model.soundPackChanged(); // as the browser tells it
    contents = model.getContents (soundsPlace(), {});
    CHECK_FALSE (contents.offersSoundPack);
    REQUIRE_FALSE (contents.items.empty());
    CHECK (contents.items.back().name == pianoPackName);
}

TEST_CASE ("A preset offered its pack is noted as used (Recent, the guide's first sound) only once it is put, and not when the "
           "offer is cancelled")
{
    PianoScreen piano;
    auto& browser = piano.getBrowser();
    const auto item = makePresetItem (getGrandPianoPreset());
    auto& library = piano.screen.services.library;
    auto& guide = piano.screen.shell.getGuide();
    const auto inRecent = [&library]
    {
        for (const auto& recent : library.getRecent())
            if (recent.name == "Grand Piano")
                return true;

        return false;
    };

    // Offered, then cancelled: not used.
    REQUIRE (browser.place (item));
    REQUIRE (piano.screen.shell.getPackCard() != nullptr);
    CHECK_FALSE (inRecent());
    CHECK_FALSE (guide.isDone (phazite::ui::Guide::Step::addSound));
    piano.screen.shell.getPackCard()->getCancelButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&piano] { return piano.screen.shell.getPackCard() == nullptr; }));
    CHECK_FALSE (inRecent());
    CHECK_FALSE (guide.isDone (phazite::ui::Guide::Step::addSound));

    // Offered, then downloaded: used once it is put.
    REQUIRE (browser.place (item));
    auto* card = piano.screen.shell.getPackCard();
    REQUIRE (card != nullptr);
    CHECK_FALSE (inRecent());
    card->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return piano.screen.shell.getPackCard() == nullptr && countPianos (piano.screen.session.getContext()) == 1; }));
    REQUIRE (phazite::test::dispatchMessagesUntil (inRecent));
    CHECK (guide.isDone (phazite::ui::Guide::Step::addSound));
}

TEST_CASE ("A preset from the browser dropped where its pack is missing isn't marked placed as it is dropped, and is noted as "
           "used once the pack is in and it is put")
{
    PianoScreen piano;
    auto& library = piano.screen.services.library;
    const auto item = makePresetItem (getGrandPianoPreset());
    const auto description = phazite::ui::toDragDescription (item);
    auto& playlist = *phazite::test::findAll<phazite::ui::Playlist> (piano.screen.shell).getFirst();
    juce::DragAndDropTarget& target = playlist;
    target.itemDropped ({ description, &playlist, { 200, 40 } });
    REQUIRE (piano.screen.shell.getPackCard() != nullptr);
    CHECK_FALSE (phazite::ui::wasPlaced (description));

    piano.screen.shell.getPackCard()->getRow().getMainButton().triggerClick();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countPianos (piano.screen.session.getContext()) == 1; }));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&library]
        {
            for (const auto& recent : library.getRecent())
                if (recent.name == "Grand Piano")
                    return true;

            return false;
        }));
}

TEST_CASE ("A pack's instrument's recordings are never listed or found, whichever of the library's folders reaches them: a "
           "user's folder that holds the packs' folder too")
{
    // Documents added as a library folder, with Phazite's packs inside it: the walk reaches the pack through the user's
    // folder, which is no pack's, and the pack's own root inside it is walked as part of it. The library knows a pack by its
    // folder's path among the packs it is given (as the app gives it every pack but Phazite Sounds), never by a file it
    // looks for in each folder it walks: a folder it isn't told of is listed as any other.
    phazite::test::TemporaryFolder temp;
    const auto documents = temp.folder.getChildFile ("Documents");
    const auto packsFolder = documents.getChildFile ("Phazite/Packs");
    const auto pack = phazite::test::writePianoPack (packsFolder.getChildFile (pianoPackName));
    const phazite::test::PacksFolderForTests set (packsFolder);
    phazite::test::writeSound (documents.getChildFile ("Loops/Loop.wav"), 0.2); // a sound of the user's, found

    for (const auto packTold : { true, false })
    {
        CAPTURE (packTold);
        phazite::Settings settings;
        phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, {}, nullptr,
                                  packTold ? juce::Array<juce::File> { pack } : juce::Array<juce::File>());
        library.addUserFolder (documents);
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

        CHECK_FALSE (library.search ("Loop").empty());
        CHECK_FALSE (library.search ("Grand Piano").empty());
        CHECK (library.search ("C4").empty() == packTold);
        CHECK (library.search ("Samples").empty() == packTold);

        juce::StringArray inPack;

        for (const auto& item : library.listFolder (pack))
            inPack.add (item.name);

        CHECK (inPack.contains ("Grand Piano"));
        CHECK (inPack.contains ("Samples") != packTold);
    }
}

TEST_CASE ("A pack updated, or installed again after its folder went, makes the open project's samplers that name its programs read "
           "them again, and a file of it that plays stops")
{
    const phazite::test::StandInPackRelease strings;
    phazite::test::AppScreen screen;
    juce::StringArray told; // what the window says, as an alert
    screen.session.onError = [&told] (const juce::String& title, const juce::String& message) { told.add (title + ": " + message); };
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();

    // An older version is installed, whose program plays one recording on every key.
    const auto folder = screen.temp.folder.getChildFile ("Packs").getChildFile (phazite::test::standInPackName);
    phazite::test::writeStandInPack (folder);
    REQUIRE (folder.getChildFile ("Plucked.sfz").copyFileTo (folder.getChildFile ("Bowed.sfz")));
    phazite::test::markInstalled (folder, phazite::test::standInPackName, 0, { "Bowed.sfz", "Plucked.sfz" }, { "Samples" });
    auto& pack = screen.services.soundPacks.add (strings.release);
    REQUIRE (pack.hasUpdate());

    REQUIRE (screen.registry.invoke ("track.add"));
    auto& song = *phazite::findSong (screen.session.getContext());
    const auto track = phazite::getTrackIDs (song).back();
    phazite::DeviceID sampler;

    for (const auto& type : phazite::getDeviceTypes (screen.session.getContext()))
        if (type.isBuiltIn && type.name == "Sampler")
            sampler = phazite::addDeviceTo (song, track, type, nullptr);

    REQUIRE (sampler.isValid());
    {
        const phazite::UndoStep step (song, "Name the Strings");
        phazite::setDeviceSound (song, sampler, phazite::schema::samplerInstrument,
                                 "pack:" + phazite::test::standInPackName + "/Bowed.sfz");
    }

    const auto handle = phazite::makeDeviceHandle (song, sampler);
    const auto playsRegions = [&handle] (size_t regions)
    {
        const auto info = phazite::getInstrumentInfo (handle);
        return info.state == phazite::InstrumentInfo::State::loaded && info.regions.size() == regions;
    };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return playsRegions (1); }));

    // Updated between two messages, so that the window hears of the whole of it at once, while a MIDI file in its folder
    // plays, which isn't kept open.
    auto& previewer = *screen.services.previewer;
    const auto chords = folder.getChildFile ("Chords.mid");
    REQUIRE (phazite::writeProgressionPreview (screen.session.getContext(), phazite::getBuiltInProgressions().front(), {}, chords));
    REQUIRE (previewer.play (chords, screen.session.getContext()));
    pack.download();
    REQUIRE (phazite::test::waitForSoundPackSilently (pack));
    INFO ("the pack says: " << pack.getError());
    REQUIRE (pack.getState() == phazite::SoundPack::State::installed);
    REQUIRE_FALSE (pack.hasUpdate());
    REQUIRE (previewer.isPlaying());
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return playsRegions (2); }));
    CHECK_FALSE (previewer.isPlaying());
    CHECK (told.isEmpty());

    // Its folder deleted by hand, so that a project opened then misses it, and the same version downloaded again.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&folder] { return folder.deleteRecursively(); }));
    CHECK (phazite::reloadPackInstruments (screen.session.getContext(), phazite::test::standInPackName) == 1);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return phazite::getInstrumentInfo (handle).state == phazite::InstrumentInfo::State::failed; }));
    pack.download();
    REQUIRE (phazite::test::waitForSoundPack (pack));
    REQUIRE (pack.getState() == phazite::SoundPack::State::installed);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return playsRegions (2); }));
}

TEST_CASE ("A pack just installed makes the open project's samplers that name its instruments read them, once for each instrument")
{
    const Packs packs;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto first = song.setInstrument (song.firstTrack, "phaziteSampler");
    const auto secondTrack = phazite::addTrackAtEnd (s, false, nullptr);
    const auto second = song.setInstrument (secondTrack, "phaziteSampler");
    {
        const phazite::UndoStep step (s, "Name the Piano");
        phazite::setDeviceSound (s, first, phazite::schema::samplerInstrument, pianoInstrumentPath);
        phazite::setDeviceSound (s, second, phazite::schema::samplerInstrument, pianoInstrumentPath);
    }

    const auto info = [&s] (phazite::DeviceID id) { return phazite::getInstrumentInfo (phazite::makeDeviceHandle (s, id)); };
    // Each sampler's read ends on its own: wait for both, not the first alone (once on CI's linux-clang, 2026-12-09, the second
    // was still reading).
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            return info (first).state == phazite::InstrumentInfo::State::failed
                   && info (second).state == phazite::InstrumentInfo::State::failed;
        }));
    CHECK (info (first).problem == phazite::sfz::Problem::fileMissing);
    CHECK (info (second).problem == phazite::sfz::Problem::fileMissing);

    // Another pack, or none: nothing read.
    const auto version = phazite::getInstrumentLoadsVersion();
    CHECK (phazite::reloadPackInstruments (song.context, "Another Pack") == 0);
    CHECK (phazite::reloadPackInstruments (song.context, {}) == 0);
    CHECK (phazite::getInstrumentLoadsVersion() == version);

    // The piano's: both read it, no step made.
    packs.installPiano();
    const auto undoBefore = phazite::describeUndo (&s);
    CHECK (phazite::reloadPackInstruments (song.context, pianoPackName) == 2);
    CHECK (phazite::describeUndo (&s) == undoBefore);
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            return info (first).state == phazite::InstrumentInfo::State::loaded
                   && info (second).state == phazite::InstrumentInfo::State::loaded;
        }));
}
