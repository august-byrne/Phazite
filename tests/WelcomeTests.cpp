// SPDX-License-Identifier: AGPL-3.0-or-later
// The welcome window, which Phazite opens the first time it starts (docs/design.md, section 13): the keymap of the app
// the user comes from, the audio output with a test sound, and Phazite Sounds.
#include "ButtonIntentWalk.h"
#include "TestCataloguePacks.h"
#include "TestPacks.h"
#include "UiTestHelpers.h"
#include "services/CatalogueInstalls.h"
#include "song/commands/CommandRegistry.h"
#include "ui/input/CommandUI.h"
#include "ui/shell/Welcome.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>

#include <PhaziteText/app.h>

namespace
{
// A welcome window, as the main window makes it, that remembers the keymaps it chose.
struct Welcome
{
    explicit Welcome (const phazite::SoundPack::Release& release, const juce::String& keymapName = "Phazite",
                      std::vector<phazite::SoundPack::Release> others = {})
        : soundPacks (packs.folder, withFirst (release, std::move (others))),
          soundPack (soundPacks.getPhaziteSounds()),
          panel (
              soundPacks, deviceManager, keymapName, [this] (const juce::String& name) { chosenKeymaps.add (name); },
              [this] (const juce::String& commandID) { commandsRun.add (commandID); },
              [] (const juce::String& commandID) { return commandID; }, [this] { return bluetooth; })
    {
    }

    bool bluetooth = false; // what the output is, as the panel asks

    phazite::test::TemporaryFolder packs;
    phazite::SoundPacks soundPacks;
    phazite::SoundPack& soundPack;          // the first, Phazite Sounds' stand-in
    juce::AudioDeviceManager deviceManager; // never opened
    juce::StringArray chosenKeymaps, commandsRun;
    phazite::ui::WelcomePanel panel;
    phazite::test::TestWindow window { panel, 600, 588 };

    void click (juce::Component& c) { phazite::test::Mouse (c).click (c.getLocalBounds().getCentre()); }

    static std::vector<phazite::SoundPack::Release> withFirst (const phazite::SoundPack::Release& first,
                                                               std::vector<phazite::SoundPack::Release> others)
    {
        others.insert (others.begin(), first);
        return others;
    }
};
} // namespace

TEST_CASE ("The welcome window asks which app the user comes from, and uses that app's keys")
{
    phazite::test::PackRelease source;
    Welcome w (source.release);
    phazite::test::checkButtonIntents (w.panel, "the welcome window");
    auto& page = w.panel.getComingFromPage();
    CHECK (w.panel.getPage() == phazite::ui::WelcomePanel::comingFrom);
    CHECK (page.isVisible());
    CHECK (page.getChosen() == -1); // Phazite's keys are in use, which two choices give
    CHECK_FALSE (w.panel.getBackButton().isVisible());
    CHECK (w.panel.getCloseButton().getButtonText() == juce::String ("Not Now"));
    phazite::test::checkChildrenApart (page);
    phazite::test::checkChildrenApart (w.panel);

    w.click (page.getChoice (0));
    CHECK (page.getChosen() == 0);
    CHECK (w.chosenKeymaps.joinIntoString (", ") == "FL Studio");

    w.click (page.getChoice (1));
    CHECK (page.getChosen() == 1);
    CHECK (w.chosenKeymaps.joinIntoString (", ") == "FL Studio, Ableton Live");

    w.click (page.getChoice (2));
    CHECK (page.getChosen() == 2);
    CHECK (w.chosenKeymaps.joinIntoString (", ") == "FL Studio, Ableton Live, Phazite");

    // FL Studio's keymap, or Live's, shows as chosen when the window opens again.
    phazite::test::PackRelease again;
    Welcome flStudio (again.release, "FL Studio");
    CHECK (flStudio.panel.getComingFromPage().getChosen() == 0);

    phazite::test::PackRelease third;
    Welcome live (third.release, "Ableton Live");
    CHECK (live.panel.getComingFromPage().getChosen() == 1);
}

TEST_CASE ("The welcome window's apps are a list of which one is chosen: round marks, the chosen one's with a dot in the accent")
{
    phazite::ui::LookAndFeel lookAndFeel; // Phazite's look, which draws a radio group's marks
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    phazite::test::PackRelease source;
    Welcome w (source.release, "FL Studio");
    auto& page = w.panel.getComingFromPage();
    REQUIRE (page.getChosen() == 0);

    for (int index = 0; index < 2; ++index)
    {
        CAPTURE (index);
        auto& choice = page.getChoice (index);
        const auto p = phazite::ui::getPalette (choice);
        juce::Image image (juce::Image::ARGB, choice.getWidth(), choice.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            g.fillAll (p.surface);
            choice.paintEntireComponent (g, false);
        }

        // Its mark at its left, as the look draws a tick box (LookAndFeel::drawToggleButton()).
        const auto size = std::min (phazite::ui::ButtonTint::tickBoxSize, (float) choice.getHeight() - 2.0f);
        const auto box = juce::Rectangle<float> (size, size).withCentre ({ size / 2.0f + 1.0f, (float) choice.getHeight() / 2.0f });
        const auto centre = box.getCentre().toInt();
        const auto isAccent = [&p] (juce::Colour pixel)
        {
            return std::abs (pixel.getRed() - p.accent.getRed()) <= 2 && std::abs (pixel.getGreen() - p.accent.getGreen()) <= 2
                   && std::abs (pixel.getBlue() - p.accent.getBlue()) <= 2;
        };

        CHECK (isAccent (image.getPixelAt (centre.x, centre.y)) == (index == 0));   // the dot
        CHECK (image.getPixelAt ((int) box.getX(), (int) box.getY()) == p.surface); // round: nothing in its corner
        CHECK (image.getPixelAt (centre.x, (int) box.getY()) != p.surface);         // its ring
    }
}

TEST_CASE ("The welcome window goes page by page, and its sound page plays a test sound through the chosen output")
{
    phazite::test::PackRelease source;
    Welcome w (source.release);
    CHECK (w.panel.getSoundPage().getDeviceChooser() == nullptr); // not until it shows: it scans the devices

    w.click (w.panel.getNextButton());
    CHECK (w.panel.getPage() == phazite::ui::WelcomePanel::sound);
    CHECK (w.panel.getSoundPage().isVisible());
    CHECK_FALSE (w.panel.getComingFromPage().isVisible());
    CHECK (w.panel.getSoundPage().getDeviceChooser() != nullptr);
    CHECK (w.panel.getBackButton().isVisible());
    CHECK (w.panel.getSoundPage().getTestButton().isVisible());
    phazite::test::checkChildrenApart (w.panel.getSoundPage());
    w.click (w.panel.getSoundPage().getTestButton()); // no device is open here: nothing to hear, and nothing breaks

    w.click (w.panel.getNextButton());
    CHECK (w.panel.getPage() == phazite::ui::WelcomePanel::sounds);
    CHECK (w.panel.getSoundPackPage().isVisible());
    CHECK (w.panel.getCloseButton().getButtonText() == juce::String ("Not Now"));
    phazite::test::checkChildrenApart (w.panel);

    // The last page, where to start: nothing more to set up.
    w.click (w.panel.getNextButton());
    CHECK (w.panel.getPage() == phazite::ui::WelcomePanel::start);
    CHECK (w.panel.getStartPage().isVisible());
    CHECK_FALSE (w.panel.getNextButton().isVisible());
    CHECK (w.panel.getCloseButton().getButtonText() == juce::String ("Done"));
    phazite::test::checkChildrenApart (w.panel.getStartPage());
    phazite::test::checkChildrenApart (w.panel);

    w.click (w.panel.getBackButton());
    w.click (w.panel.getBackButton());
    CHECK (w.panel.getPage() == phazite::ui::WelcomePanel::sound);

    bool closed = false;
    w.panel.onClose = [&closed] { closed = true; };
    w.click (w.panel.getCloseButton());
    CHECK (closed);
}

TEST_CASE ("The welcome window offers Phazite Sounds, shows the download, and then says where they went")
{
    phazite::test::PackRelease source;
    Welcome w (source.release);
    w.panel.showPage (phazite::ui::WelcomePanel::sounds);
    bool closed = false;
    w.panel.onClose = [&closed] { closed = true; };

    auto& soundPack = w.soundPack;
    auto& page = w.panel.getSoundPackPage();
    auto& mainButton = page.getMainButton();
    auto& closeButton = w.panel.getCloseButton();
    CHECK (closeButton.getButtonText() == juce::String ("Not Now"));
    phazite::test::checkChildrenApart (page);

    // Download where Phazite can; elsewhere, the page that downloads them in a browser, then the file.
    if (w.soundPack.canDownload())
    {
        CHECK (page.getStatus().endsWith (w.packs.folder.getFullPathName() + ".")); // where they will go
        CHECK (mainButton.getButtonText().startsWith ("Download ("));
        w.click (mainButton);
    }
    else
    {
        CHECK (mainButton.getButtonText() == juce::String ("Open the Download Page"));
        soundPack.installFromFile (source.zip);
    }

    REQUIRE (phazite::test::waitForSoundPack (soundPack));
    // The pack's change message: its thread posts it after it sets the state, so it may not be queued yet.
    CHECK (phazite::test::dispatchMessagesUntil ([&page] { return page.getStatus().startsWith ("Installed in "); }));
    CHECK (soundPack.isInstalled());
    CHECK (page.getStatus().startsWith ("Installed in " + soundPack.getFolder().getFullPathName()));
    CHECK_FALSE (mainButton.isVisible());
    CHECK (page.getShowButton().isVisible());
    CHECK (closeButton.getButtonText() == juce::String ("Done"));
    phazite::test::checkChildrenApart (page);

    w.click (closeButton);
    CHECK (closed);
}

TEST_CASE ("The welcome window says why a download failed, and offers it again")
{
    phazite::test::PackRelease source;
    auto release = source.release;
    release.sha256 = juce::String::repeatedString ("0", 64);
    Welcome w (release);
    w.panel.showPage (phazite::ui::WelcomePanel::sounds);

    auto& page = w.panel.getSoundPackPage();
    w.soundPack.download();
    REQUIRE (phazite::test::waitForSoundPack (w.soundPack));
    CHECK (phazite::test::dispatchMessagesUntil (
        [&page, &w] { return w.soundPack.getError().isNotEmpty() && page.getStatus() == "Couldn't download: " + w.soundPack.getError(); }));

    CHECK (page.getStatus() == "Couldn't download: " + w.soundPack.getError());
    CHECK (page.getRow (0).getFileButton().isVisible()); // install it from a zip downloaded in a browser
    CHECK (page.getRow (0).getPageButton().isVisible() == w.soundPack.canDownload());
    CHECK (page.getMainButton().getButtonText() == juce::String (w.soundPack.canDownload() ? "Try Again" : "Open the Download Page"));
    CHECK (w.panel.getCloseButton().getButtonText() == juce::String ("Not Now"));
}

TEST_CASE ("The welcome window lists every pack, each with its own download, and one installed leaves the other as it was")
{
    phazite::test::PackRelease source;
    phazite::test::PianoPackRelease piano;
    Welcome w (source.release, "Phazite", { piano.release });
    w.panel.showPage (phazite::ui::WelcomePanel::sounds);
    auto& page = w.panel.getSoundPackPage();
    REQUIRE (page.getNumRows() == 2);
    auto& sounds = page.getRow (0);
    auto& grand = page.getRow (1);
    CHECK (&grand.getPack() == w.soundPacks.find (phazite::test::pianoPackName));
    CHECK (grand.getAbout() == piano.release.about);
    phazite::test::checkChildrenApart (page);

    // Neither is downloaded until asked: each row has its own button.
    CHECK (sounds.getMainButton().isVisible());
    CHECK (grand.getMainButton().isVisible());
    CHECK (grand.getFileButton().isVisible());
    CHECK_FALSE (grand.getShowButton().isVisible());

    grand.installFromFile (piano.zip);
    REQUIRE (phazite::test::waitForSoundPack (grand.getPack()));
    CHECK (phazite::test::dispatchMessagesUntil ([&grand] { return grand.getStatus().startsWith ("Installed in "); }));
    CHECK (grand.getPack().isInstalled());
    CHECK (grand.getShowButton().isVisible());
    CHECK_FALSE (grand.getFileButton().isVisible());
    CHECK (w.soundPacks.getFolder().getChildFile (phazite::test::pianoPackName + "/Grand Piano.sfz").existsAsFile());

    // Phazite Sounds as they were: not installed, still offered.
    CHECK_FALSE (w.soundPack.isInstalled());
    CHECK (w.soundPack.getState() == phazite::SoundPack::State::notInstalled);
    CHECK (sounds.getMainButton().isVisible());
    CHECK (w.panel.getCloseButton().getButtonText() == juce::String ("Not Now"));
    phazite::test::checkChildrenApart (page);
}

TEST_CASE ("The welcome window lists Phazite's own packs alone, and More sound packs... under them asks for the catalogue's")
{
    phazite::test::PackRelease source;
    phazite::test::PianoPackRelease piano;
    const phazite::test::StandInPackRelease other;
    Welcome w (source.release, "Phazite", { piano.release, other.release });
    REQUIRE (w.soundPacks.size() == 3);
    w.panel.showPage (phazite::ui::WelcomePanel::sounds);
    auto& page = w.panel.getSoundPackPage();
    CHECK (page.getNumRows() == 2); // not the catalogue's
    auto asked = 0;
    page.onMoreSoundPacks = [&asked] { ++asked; };

    auto& more = page.getMoreButton();
    CHECK (more.isShowing());
    CHECK (more.getButtonText() == "More sound packs...");
    CHECK (page.getLocalBounds().contains (more.getBounds()));
    CHECK (more.getY() >= page.getRow (1).getBottom());
    phazite::test::checkChildrenApart (page);
    w.click (more);
    CHECK (asked == 1);
}

TEST_CASE ("The welcome window's piano row shows its own download's progress while it downloads, and why it failed after, with "
           "Try Again; Phazite Sounds' row stays as it was")
{
    phazite::test::PackRelease source;
    phazite::test::PianoPackRelease piano;
    phazite::test::PackServer server;
    server.answer (piano.served.zip, piano.zip);
    server.holdHalfway (piano.served.zip);
    phazite::test::TemporaryFolder packs;
    phazite::SoundPacks soundPacks (packs.folder, { source.release, piano.served }, server.getOpener());
    juce::AudioDeviceManager deviceManager; // never opened
    phazite::ui::WelcomePanel panel (
        soundPacks, deviceManager, "Phazite", [] (const juce::String&) {}, [] (const juce::String&) {},
        [] (const juce::String& id) { return id; }, [] { return false; });
    phazite::test::TestWindow window { panel, 600, 588 };
    panel.showPage (phazite::ui::WelcomePanel::sounds);
    auto& page = panel.getSoundPackPage();
    REQUIRE (page.getNumRows() == 2);
    auto& sounds = page.getRow (0);
    auto& grand = page.getRow (1);
    auto& pack = grand.getPack();

    REQUIRE (pack.canDownload()); // through its stand-in for the web, wherever the tests run

    // Downloading: its row shows how far, with its own Cancel; Phazite Sounds' row offers its download as before.
    phazite::test::Mouse (grand.getMainButton()).click (grand.getMainButton().getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return grand.showsProgress() && pack.getProgress() >= 0.4; }));
    CHECK (grand.getStatus().startsWith ("Downloading... "));
    CHECK (grand.getMainButton().getButtonText() == juce::String ("Cancel"));
    CHECK (grand.getMainButton().getTooltip() == juce::String ("Stops the download"));
    CHECK_FALSE (grand.getFileButton().isVisible());
    CHECK_FALSE (sounds.showsProgress());
    CHECK (sounds.getMainButton().getButtonText().startsWith ("Download ("));
    phazite::test::checkChildrenApart (grand);
    phazite::test::checkChildrenApart (page);

    // Cancelled, then the server knows it no more: the next download fails, and the row says why, with Try Again, the
    // release's page and Install from a File...
    phazite::test::Mouse (grand.getMainButton()).click (grand.getMainButton().getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return pack.getState() != phazite::SoundPack::State::downloading; }));
    CHECK (pack.getState() == phazite::SoundPack::State::notInstalled);
    server.forget (piano.served.zip);
    phazite::test::Mouse (grand.getMainButton()).click (grand.getMainButton().getLocalBounds().getCentre());
    REQUIRE (phazite::test::waitForSoundPack (pack));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return grand.getStatus().startsWith ("Couldn't download: "); }));
    CHECK (pack.getState() == phazite::SoundPack::State::failed);
    CHECK (grand.getStatus().contains ("404"));
    CHECK_FALSE (grand.showsProgress());
    CHECK (grand.getMainButton().getButtonText() == juce::String ("Try Again"));
    CHECK (grand.getMainButton().getTooltip().isNotEmpty());
    CHECK (grand.getPageButton().isVisible());
    CHECK (grand.getFileButton().isVisible());
    CHECK (sounds.getMainButton().getButtonText().startsWith ("Download ("));
    CHECK (sounds.getPack().getState() == phazite::SoundPack::State::notInstalled);
    phazite::test::checkChildrenApart (grand);
    phazite::test::checkChildrenApart (page);
}

TEST_CASE ("The welcome window's sound page warns while the output is Bluetooth")
{
    phazite::test::PackRelease source;
    Welcome w (source.release);
    w.click (w.panel.getNextButton());
    CHECK_FALSE (w.panel.getSoundPage().warnsOfBluetooth());

    // The output changes to Bluetooth headphones: the device manager says so.
    w.bluetooth = true;
    w.deviceManager.sendSynchronousChangeMessage();
    CHECK (w.panel.getSoundPage().warnsOfBluetooth());
    phazite::test::checkChildrenApart (w.panel.getSoundPage());

    w.bluetooth = false;
    w.deviceManager.sendSynchronousChangeMessage();
    CHECK_FALSE (w.panel.getSoundPage().warnsOfBluetooth());
}

TEST_CASE ("The welcome window's last page opens an example song or starts a lesson, and then closes")
{
    phazite::test::PackRelease source;
    Welcome w (source.release);
    w.panel.showPage (phazite::ui::WelcomePanel::start);
    bool closed = false;
    w.panel.onClose = [&closed] { closed = true; };

    // Every example song and every lesson is there.
    auto& page = w.panel.getStartPage();

    for (const auto* name : { "Exodus", "Lo-fi Beat", "House Groove", "Make a Beat", "Write Chords" })
    {
        CAPTURE (name);
        CHECK (page.findChoice (name) != nullptr);
    }

    // A choice runs its command once the window has gone.
    auto* house = page.findChoice ("House Groove");
    REQUIRE (house != nullptr);
    w.click (*house);
    CHECK (closed);
    phazite::test::dispatchPendingMessages();
    CHECK (w.commandsRun.joinIntoString (", ") == "help.example.houseGroove");
}

TEST_CASE ("Where Phazite can't use the web, a pack's row given a stand-in for it offers its download, and one without its page")
{
    const phazite::test::WithoutWeb withoutWeb;
    phazite::test::PianoPackRelease piano;
    phazite::test::PackServer server;
    server.answer (piano.served.zip, piano.zip);
    phazite::test::TemporaryFolder packs, elsewhere;
    phazite::SoundPack withStandIn (packs.folder, piano.served, server.getOpener());
    phazite::SoundPack without (elsewhere.folder, piano.served);
    phazite::ui::PackRow row (withStandIn), plain (without);
    phazite::test::TestWindow window { row, 600, 200 }, other { plain, 600, 200 };

    CHECK (row.getMainButton().getButtonText().startsWith ("Download ("));
    CHECK (plain.getMainButton().getButtonText() == juce::String ("Open the Download Page"));
    CHECK (plain.getStatus().startsWith ("Phazite needs libcurl to download it, and this computer doesn't have it."));

    // One without, where an older version is installed: its row says which.
    phazite::test::TemporaryFolder older;
    phazite::test::writePack (older.folder.getChildFile ("Phazite Sounds"), "Phazite Sounds", 1, true);
    const phazite::test::PackRelease sounds;
    auto next = sounds.release;
    next.version = "2";
    next.zip = juce::URL ("https://example.com/Phazite-Sounds-2.zip");
    phazite::SoundPack behind (older.folder, next);
    phazite::ui::PackRow behindRow (behind);
    REQUIRE (behind.hasUpdate());
    CHECK (behindRow.getMainButton().getButtonText() == juce::String ("Open the Download Page"));
    CHECK (behindRow.getStatus()
           == juce::String ("Version 1 is installed. Phazite can't download version 2 without libcurl. Download Phazite-Sounds-2.zip "
                            "from its page in a browser, then install it from the file."));

    phazite::test::Mouse (row.getMainButton()).click (row.getMainButton().getLocalBounds().getCentre());
    REQUIRE (phazite::test::waitForSoundPack (withStandIn));
    CHECK (withStandIn.getState() == phazite::SoundPack::State::installed);
    CHECK (phazite::test::dispatchMessagesUntil ([&row] { return row.getStatus().startsWith ("Installed in "); }));
}

TEST_CASE ("A pack's row offers Update where another version is installed: one that fails says why and leaves that version, and one "
           "that goes through puts the new one in its place")
{
    // Version 1, with a sound that version 2 hasn't.
    phazite::test::PackRelease source;
    phazite::test::TemporaryFolder packs;
    const auto folder = phazite::test::writePack (packs.folder.getChildFile ("Phazite Sounds"), "Phazite Sounds", 1, true);
    const auto old = folder.getChildFile ("Drums/Old Kick.wav");
    phazite::test::writeSound (old, 0.3);

    auto release = source.release;
    release.version = "2";
    release.zip = juce::URL ("https://example.com/Phazite-Sounds-2.zip");
    phazite::test::PackServer server; // which answers 404 at first
    phazite::SoundPack pack (packs.folder, release, server.getOpener(), phazite::PluginInstalls::deleteInstead);
    phazite::ui::PackRow row (pack);
    phazite::test::TestWindow window { row, 600, 200 };
    auto& button = row.getMainButton();

    CHECK (row.getStatus() == "Version 1 is installed in " + folder.getFullPathName() + ".");
    CHECK (button.getButtonText().startsWith ("Update ("));
    CHECK (button.getTooltip() == juce::String ("Installs version 2 in place of version 1"));
    CHECK (row.getFileButton().isVisible());
    CHECK_FALSE (row.getShowButton().isVisible());
    phazite::test::checkChildrenApart (row);

    phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
    REQUIRE (phazite::test::waitForSoundPack (pack));
    CHECK (phazite::test::dispatchMessagesUntil ([&button] { return button.getButtonText() == "Try Again"; }));
    CHECK (pack.getState() == phazite::SoundPack::State::failed);
    CHECK (row.getStatus() == pack.getError());
    CHECK (row.getStatus().startsWith ("example.com answered 404"));
    CHECK (row.getPageButton().isVisible());
    CHECK (old.existsAsFile());
    CHECK (pack.hasUpdate());
    phazite::test::checkChildrenApart (row);

    server.answer (release.zip, source.zip);
    phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
    REQUIRE (phazite::test::waitForSoundPack (pack));
    CHECK (phazite::test::dispatchMessagesUntil ([&row] { return row.getStatus().startsWith ("Installed in "); }));
    CHECK_FALSE (button.isVisible());
    CHECK (row.getShowButton().isVisible());
    CHECK_FALSE (pack.hasUpdate());
    CHECK (pack.getInstalled().value_or (phazite::SoundPack::Record()).version == juce::String ("2"));
    CHECK_FALSE (old.exists());
}

TEST_CASE ("The welcome window's piano row offers Cancel while the pack installs too, which stops it and leaves nothing of it")
{
    phazite::test::PackRelease source;
    phazite::test::PianoPackRelease piano;
    phazite::test::PackServer server;
    server.answer (piano.served.zip, piano.zip);
    phazite::test::TemporaryFolder packs;
    phazite::SoundPacks soundPacks (packs.folder, { source.release, piano.served }, server.getOpener());
    juce::AudioDeviceManager deviceManager; // never opened
    phazite::ui::WelcomePanel panel (
        soundPacks, deviceManager, "Phazite", [] (const juce::String&) {}, [] (const juce::String&) {},
        [] (const juce::String& id) { return id; }, [] { return false; });
    phazite::test::TestWindow window { panel, 600, 588 };
    panel.showPage (phazite::ui::WelcomePanel::sounds);
    auto& grand = panel.getSoundPackPage().getRow (1);
    auto& pack = grand.getPack();
    std::atomic<bool> unpacking { false };
    phazite::test::holdUnpacking (pack, unpacking);

    // Held as it unpacks: Cancel, which says what it does.
    auto& button = grand.getMainButton();
    phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
    // The row follows the pack a message later than the pack's own thread reaches the unpacking, and its button says
    // Cancel while it downloads too: the wait is for the tooltip of the installing.
    const juce::String stopsInstalling ("Stops the installation, and leaves nothing of it behind");
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return unpacking.load() && button.getButtonText() == juce::String ("Cancel") && button.getTooltip() == stopsInstalling; }));
    CHECK (pack.getState() == phazite::SoundPack::State::installing);
    CHECK (button.isVisible());
    CHECK (grand.showsProgress());

    phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
    REQUIRE (phazite::test::waitForSoundPack (pack));
    CHECK (pack.getState() == phazite::SoundPack::State::notInstalled);
    CHECK (pack.getError().isEmpty());
    CHECK_FALSE (pack.getFolder().exists());
    CHECK_FALSE (phazite::SoundPack::getWorkFolderOf (packs.folder).exists());
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return button.getButtonText().startsWith ("Download ("); }));
}

TEST_CASE ("The welcome window says where it is in the menus by its command's own name; without a name, it names no place")
{
    phazite::test::PackRelease source;
    phazite::test::TemporaryFolder packs;
    phazite::SoundPacks soundPacks (packs.folder, { source.release });
    juce::AudioDeviceManager deviceManager; // never opened

    // As the window registers it, with its own name, and names it through the registry.
    phazite::CommandRegistry registry;
    registry.add ({ .id = "help.welcome", .name = phazite::text::app::commands::help::welcome::name, .perform = [] {} });
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::WelcomePanel named (
        soundPacks, deviceManager, "Phazite", [] (const juce::String&) {}, [] (const juce::String&) {},
        [&commands] (const juce::String& id) { return phazite::ui::getCommandName (commands, id); });
    CHECK (named.getIntroText()
           == "A few things to set up, all of them optional, and where to start. Help > Welcome brings this window back.");

    // No way to name it: the sentence without a place, whole.
    phazite::ui::WelcomePanel unnamed (
        soundPacks, deviceManager, "Phazite", [] (const juce::String&) {}, [] (const juce::String&) {}, nullptr);
    CHECK (unnamed.getIntroText() == "A few things to set up, all of them optional, and where to start.");
}
