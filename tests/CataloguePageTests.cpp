// SPDX-License-Identifier: AGPL-3.0-or-later
// Get More Plug-ins (ui/browser/CataloguePage.h) in the whole window (AppScreen.h): opened by its command in the window's
// card, the catalogue by category, filtered; an install from a test zip and its removal; a download that fails, said in its
// row; the page used by the keys alone; and the page in the smallest window. Nothing here reaches the internet: the shipped
// catalogue's entries are only listed, never installed.
#include "AppScreen.h"
#include "CatalogueTestHelpers.h"
#include "TestCataloguePacks.h"
#include "player/devices/InstrumentLoads.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/internal/Schema.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/internal/DeviceHandle.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Mixer.h"
#include "song/project/ProjectContents.h"
#include "song/project/internal/ProjectContext.h"
#include "ui/browser/Browser.h"
#include "ui/browser/CataloguePage.h"
#include "ui/theme/ButtonRole.h"

#include <atomic>
#include <cmath>
#include <functional>
#include <typeinfo>

#include <PhaziteText/app.h>

using phazite::test::AppScreen;
using phazite::ui::CataloguePage;

namespace
{
CataloguePage& openPage (AppScreen& screen)
{
    REQUIRE (screen.registry.invoke ("browser.getMore"));
    phazite::test::dispatchPendingMessages();
    auto* card = screen.shell.getModal();
    REQUIRE (card != nullptr);
    CHECK (card->getCardTitle() == "Get More Plug-ins and Sound Packs");
    auto* page = dynamic_cast<CataloguePage*> (&card->getContent());
    REQUIRE (page != nullptr);
    return *page;
}

// Waits until the library has looked through what changed (a pack installed: the shell has the browser's library look again
// a message after the pack says it is installed).
void waitForLibrary (AppScreen& screen)
{
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.services.library.isIndexing(); }));
}

// Waits for a pack's row to offer Install again after its Remove was clicked. Something may still read a pack just installed
// (the browser lists its folder on a thread of its own, a virus scanner reads new files): Remove then says that the pack is in
// use and changes nothing, and the row's Remove is clicked again, as a user would.
void waitForRemoved (juce::Button& button, phazite::SoundPack& pack)
{
    INFO ("the pack says: " << pack.getError());
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&button, &pack]
        {
            if (button.getButtonText() == "Install")
                return true;

            if (pack.getState() == phazite::SoundPack::State::failed && button.getButtonText() == "Remove")
                phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());

            return false;
        }));
}

bool waitForInstalls (const AppScreen& screen)
{
    return phazite::test::dispatchMessagesUntil (
        [&screen] { return screen.services.pluginInstalls.getWork() == phazite::PluginInstalls::Work::none; });
}

// A catalogue of the test release, one whose download isn't there, and links enough that the list scrolls.
struct TestCatalogue
{
    phazite::test::TemporaryFolder temp;
    const juce::File zip = phazite::test::writeZip (temp.folder.getChildFile ("Release.zip"), phazite::test::makeReleaseItems());

    phazite::Catalogue make() const
    {
        phazite::Catalogue catalogue;
        catalogue.entries.push_back (phazite::test::makeEntry ("test-plugin", { phazite::test::makeArchive (zip) }));

        auto missing = phazite::test::makeArchive (zip);
        missing.url = juce::URL (temp.folder.getChildFile ("Missing.zip"));
        catalogue.entries.push_back (phazite::test::makeEntry ("missing-plugin", { missing }));
        catalogue.entries.back().name = "Missing Plugin";

        for (int i = 0; i < 12; ++i)
        {
            auto link = phazite::test::makeEntry ("link-" + juce::String (i), {});
            link.kind = phazite::CatalogueEntry::Kind::link;
            link.name = "Link " + juce::String (i);
            catalogue.entries.push_back (link);
        }

        return catalogue;
    }
};
} // namespace

TEST_CASE ("Get More Plug-ins and Sound Packs opens by its command in the window's card, lists the catalogue by category, then "
           "the sound packs, and filters it")
{
    AppScreen screen;
    auto& page = openPage (screen);

    const auto& entries = screen.services.pluginInstalls.getCatalogue().entries;
    REQUIRE (entries.size() >= 53);
    CHECK (page.getShownIds().size() == (int) entries.size() + 2); // and the two packs Phazite pins itself
    CHECK (page.showsSourcesSentence());
    CHECK (page.getFilter().hasKeyboardFocus (false)); // the keys in the filter, as the card opens

    // Instruments first, then effects, then tools.
    const auto shown = page.getShownIds();
    CHECK (shown.indexOf ("dexed") < shown.indexOf ("dragonfly-reverb"));
    CHECK (shown.indexOf ("dragonfly-reverb") < shown.indexOf ("neuralnote"));

    // The sound packs last: those of sounds and loops, then those of instruments, Phazite's own first.
    CHECK (shown.indexOf ("neuralnote") < shown.indexOf ("phazite-sounds"));
    CHECK (shown.indexOf ("phazite-sounds") < shown.indexOf ("phazite-cinematic"));
    CHECK (shown.indexOf ("phazite-trap") < shown.indexOf ("phazite-grand-piano"));
    CHECK (shown.indexOf ("phazite-grand-piano") < shown.indexOf ("phazite-basses"));
    CHECK (shown.indexOf ("phazite-guitars") < shown.indexOf ("upright-piano-kw"));

    REQUIRE (page.findButton ("dexed") != nullptr);
    CHECK (page.findButton ("dexed")->getButtonText() == "Install");
    CHECK (page.findButton ("sfizz")->getButtonText() == "Open Its Page");

    // Typed: the editor tells of its text a message later, as JUCE's TextEditor does.
    const auto type = [&page] (const juce::String& text)
    {
        page.getFilter().setText (text, true);
        phazite::test::dispatchPendingMessages();
    };

    type ("reverb");
    CHECK (page.getShownIds().contains ("dragonfly-reverb"));
    CHECK (page.getShownIds().contains ("cloudreverb"));
    CHECK_FALSE (page.getShownIds().contains ("dexed"));

    type ("tiagolr gate"); // each word, in the maker or the name
    CHECK (page.getShownIds() == juce::StringArray ("gate12"));

    type ("nothing like this");
    CHECK (page.getShownIds().isEmpty());

    type ("karoryfer bass");                                                            // a pack's maker and what it is
    CHECK (page.getShownIds() == juce::StringArray { "growlybass", "string-cyborgs" }); // not D. Smolken's double bass

    // A style of music, by a name of it that isn't its pack's.
    for (const auto& [style, pack] :
         { std::pair ("ukg", "phazite-house"), std::pair ("g-house", "phazite-house"), std::pair ("jungle", "phazite-dnb"),
           std::pair ("synthwave", "phazite-retrowave"), std::pair ("psytrance", "phazite-trance"), std::pair ("drill", "phazite-trap"),
           std::pair ("neo-soul", "phazite-rnb"), std::pair ("grime", "phazite-dubstep"), std::pair ("amapiano", "phazite-latin-and-afro"),
           std::pair ("metal reggae", "phazite-live-band") })
    {
        CAPTURE (style);
        type (style);
        CHECK (page.getShownIds() == juce::StringArray (pack));
    }

    type ({});
    CHECK (page.getShownIds().size() == (int) entries.size() + 2);
}

TEST_CASE ("Get More Plug-ins installs a plug-in and removes it again, and says in its row why a download failed")
{
    TestCatalogue catalogue;
    AppScreen screen (nullptr, catalogue.make());
    auto& page = openPage (screen);
    auto* install = page.findButton ("test-plugin");
    REQUIRE (install != nullptr);
    CHECK (install->getButtonText() == "Install");
    CHECK (page.showsSourcesSentence());

    install->triggerClick();
    phazite::test::dispatchPendingMessages();
    REQUIRE (waitForInstalls (screen));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.services.pluginInstalls.findInstalled ("test-plugin").has_value());
    CHECK (install->getButtonText() == "Remove");
    CHECK_FALSE (page.showsSourcesSentence()); // said until the first install

    install->triggerClick();
    phazite::test::dispatchPendingMessages();
    REQUIRE (waitForInstalls (screen));
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.services.pluginInstalls.findInstalled ("test-plugin").has_value());
    CHECK (install->getButtonText() == "Install");

    auto* failing = page.findButton ("missing-plugin");
    REQUIRE (failing != nullptr);
    failing->triggerClick();
    phazite::test::dispatchPendingMessages();
    REQUIRE (waitForInstalls (screen));
    phazite::test::dispatchPendingMessages();
    CHECK (page.getErrorShown ("missing-plugin").startsWith ("There is no "));
    CHECK (page.getErrorShown ("test-plugin").isEmpty());
    CHECK (failing->getButtonText() == "Install"); // to try again
}

TEST_CASE ("Get More Plug-ins is used by the keys alone: Tab to a row's button scrolls it into sight, and Return presses it")
{
    TestCatalogue catalogue;
    AppScreen screen (nullptr, catalogue.make());
    screen.window.setSize (800, 500); // the smallest the main window gets
    auto& page = openPage (screen);
    REQUIRE (page.getFilter().hasKeyboardFocus (false));

    // Tab from the filter: the buttons that choose what shows, then the first row's button.
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    phazite::test::dispatchPendingMessages();
    CHECK (page.getShowButton (CataloguePage::Show::all)->hasKeyboardFocus (false));

    for (int tabs = 0; tabs < 5; ++tabs)
    {
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
        phazite::test::dispatchPendingMessages();
    }

    auto* install = page.findButton ("test-plugin");
    REQUIRE (install != nullptr);
    const auto* taken = juce::Component::getCurrentlyFocusedComponent();
    CHECK_MESSAGE (install->hasKeyboardFocus (false),
                   (taken == nullptr ? juce::String ("nothing focused")
                                     : juce::String (typeid (*taken).name()) + " " + taken->getTitle() + " at "
                                           + page.getLocalArea (taken, taken->getLocalBounds()).toString()));

    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    REQUIRE (waitForInstalls (screen));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.services.pluginInstalls.findInstalled ("test-plugin").has_value());

    // On down the list, each button that takes the keys in sight.
    auto& view = page.getListView();
    auto scrolled = false;

    for (int tabs = 0; tabs < 40 && ! page.findButton ("link-11")->hasKeyboardFocus (false); ++tabs)
    {
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
        phazite::test::dispatchPendingMessages();

        if (auto* focused = juce::Component::getCurrentlyFocusedComponent(); focused != nullptr && view.isParentOf (focused))
        {
            const auto inView = view.getViewedComponent()->getLocalArea (focused, focused->getLocalBounds());
            CHECK (view.getViewArea().contains (inView));
        }

        scrolled = scrolled || view.getViewPositionY() > 0;
    }

    CHECK (page.findButton ("link-11")->hasKeyboardFocus (false));
    CHECK (scrolled);

    // Escape in the filter takes away what was typed, and the card stays.
    page.getFilter().grabKeyboardFocus();
    page.getFilter().setText ("link", true);
    phazite::test::dispatchPendingMessages();
    CHECK (page.getShownIds().size() == 12);
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    phazite::test::dispatchPendingMessages();
    CHECK (page.getFilter().isEmpty());
    CHECK (page.getShownIds().size() == 16); // with the two packs Phazite pins itself
    CHECK (screen.shell.getModal() != nullptr);
}

TEST_CASE ("Get More Plug-ins fits the smallest window: the filter, the rows and their buttons inside the card, apart")
{
    AppScreen screen;
    screen.window.setSize (800, 500);
    auto& page = openPage (screen);
    REQUIRE (page.getWidth() > 0);
    REQUIRE (page.getHeight() > 0);
    CHECK (page.getLocalBounds().contains (page.getFilter().getBounds()));
    CHECK (page.getLocalBounds().contains (page.getListView().getBounds()));
    CHECK (page.getListView().getHeight() >= 3 * phazite::ui::controlHeight);

    for (const auto show : { CataloguePage::Show::all, CataloguePage::Show::instruments, CataloguePage::Show::effects,
                             CataloguePage::Show::tools, CataloguePage::Show::soundPacks })
    {
        CHECK (page.getLocalBounds().contains (page.getShowButton (show)->getBounds()));
        CHECK (phazite::ui::getButtonRole (*page.getShowButton (show)) == phazite::ui::ButtonRole::tab); // drawn as page tabs
    }

    for (const auto& id : page.getShownIds())
    {
        CAPTURE (id);
        auto* button = page.findButton (id);
        REQUIRE (button != nullptr);
        auto* row = button->getParentComponent();
        CHECK (row->getLocalBounds().contains (button->getBounds()));
        CHECK (button->getWidth() > 0);
        CHECK (row->getWidth() <= page.getListView().getMaximumVisibleWidth());
        phazite::test::checkChildrenApart (*row);
    }
}

TEST_CASE ("A row says what to know of its plug-in or of its sound pack, whole")
{
    AppScreen screen;
    auto& page = openPage (screen);

    for (const juce::String id : { "js80p", "emilyguitar" })
    {
        CAPTURE (id);
        const auto* entry = screen.services.pluginInstalls.getCatalogue().find (id);
        REQUIRE (entry != nullptr);
        REQUIRE (entry->note.isNotEmpty());
        auto* button = page.findButton (id);
        REQUIRE (button != nullptr);
        auto* row = button->getParentComponent();
        const juce::Label* note = nullptr;

        for (const auto* label : phazite::test::findAll<juce::Label> (*row))
            if (label->getText() == entry->note)
                note = label;

        REQUIRE (note != nullptr);
        CHECK (note->isVisible());
        CHECK (row->getLocalBounds().contains (note->getBounds()));

        // As tall as the lines it takes at its width.
        const auto lines = juce::GlyphArrangement::getStringWidth (note->getFont(), entry->note) / (float) note->getWidth();
        CHECK ((float) note->getHeight() >= std::ceil (lines) * note->getFont().getHeight());
    }
}

TEST_CASE ("The browser's row for the catalogue opens Get More Plug-ins in the window")
{
    // Its row, at a click or Enter, calls onGetMorePlugins (BrowserTests.cpp); the window's browser runs the command with it.
    AppScreen screen;
    auto* browser = phazite::test::findAll<phazite::ui::Browser> (screen.shell).getFirst();
    REQUIRE (browser != nullptr);
    REQUIRE (browser->onGetMorePlugins != nullptr);
    browser->onGetMorePlugins();
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.shell.getModal() != nullptr);
    CHECK (dynamic_cast<CataloguePage*> (&screen.shell.getModal()->getContent()) != nullptr);
}

TEST_CASE ("Get More Plug-ins and Sound Packs shows one part of its list at a time, by the buttons over it, with the mouse and the "
           "keys; the sound packs in two lists, Phazite's own first in each")
{
    AppScreen screen;
    auto& page = openPage (screen);
    const auto& entries = screen.services.pluginInstalls.getCatalogue().entries;
    CHECK (page.getShown() == CataloguePage::Show::all);
    CHECK (page.getShowButton (CataloguePage::Show::all)->getToggleState());

    const auto click = [] (juce::Button& button)
    {
        phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
    };

    // The headings in sight, from the top.
    const auto getHeadings = [&page]
    {
        juce::StringArray shown;

        for (const auto* label : phazite::test::findAll<juce::Label> (*page.getListView().getViewedComponent()))
            if (label->isVisible() && label->getParentComponent() == page.getListView().getViewedComponent())
                shown.add (label->getText());

        return shown;
    };

    CHECK (getHeadings()
           == juce::StringArray { "Instruments", "Effects", "Tools", "Sound Packs: Sounds and Loops", "Sound Packs: Instruments" });

    // The sound packs: those of sounds and loops, then those of instruments, each list led by the pack Phazite pins itself,
    // then the catalogue's in its order; one button down at a time.
    click (*page.getShowButton (CataloguePage::Show::soundPacks));
    CHECK (page.getShown() == CataloguePage::Show::soundPacks);
    CHECK (page.getShowButton (CataloguePage::Show::soundPacks)->getToggleState());
    CHECK_FALSE (page.getShowButton (CataloguePage::Show::all)->getToggleState());
    juce::StringArray packs { "phazite-sounds" }, packsOfInstruments { "phazite-grand-piano" };

    for (const auto& entry : entries)
        if (entry.kind == phazite::CatalogueEntry::Kind::sounds)
            (entry.archives.front().programs.isEmpty() ? packs : packsOfInstruments).add (entry.id);

    CHECK (packs.size() == 15);
    CHECK (packsOfInstruments.size() == 11);
    packs.addArray (packsOfInstruments);
    CHECK (page.getShownIds() == packs);
    CHECK (getHeadings() == juce::StringArray { "Sound Packs: Sounds and Loops", "Sound Packs: Instruments" });

    // The filter within them: a heading goes with the last of its rows.
    page.getFilter().setText ("piano", true);
    phazite::test::dispatchPendingMessages();
    CHECK (page.getShownIds()
           == juce::StringArray { "phazite-house", "phazite-latin-and-afro", "phazite-rnb", "phazite-grand-piano", "upright-piano-kw" });
    CHECK (getHeadings().size() == 2);
    page.getFilter().setText ("upright", true);
    phazite::test::dispatchPendingMessages();
    CHECK (page.getShownIds() == juce::StringArray { "phazite-basses", "upright-piano-kw" });
    CHECK (getHeadings() == juce::StringArray { "Sound Packs: Instruments" });
    page.getFilter().setText ({}, true);
    phazite::test::dispatchPendingMessages();

    // Effects alone, with the mouse: no instrument, tool or pack.
    click (*page.getShowButton (CataloguePage::Show::effects));
    const auto effects = page.getShownIds();
    CHECK (effects.contains ("dragonfly-reverb"));
    CHECK_FALSE (effects.contains ("dexed"));
    CHECK_FALSE (effects.contains ("neuralnote"));
    CHECK_FALSE (effects.contains ("phazite-sounds"));

    // Instruments, by the keys: Return on its button.
    auto& instruments = *page.getShowButton (CataloguePage::Show::instruments);
    instruments.grabKeyboardFocus();
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (page.getShown() == CataloguePage::Show::instruments);
    CHECK (page.getShownIds().contains ("dexed"));
    CHECK_FALSE (page.getShownIds().contains ("dragonfly-reverb"));
    CHECK_FALSE (page.getShownIds().contains ("upright-piano-kw")); // a pack is no plug-in, though it holds an instrument

    click (*page.getShowButton (CataloguePage::Show::all));
    CHECK (page.getShownIds().size() == (int) entries.size() + 2);
}

TEST_CASE ("A sound pack's row installs it, shows its download's share with Cancel, offers an update and removes it; a failed "
           "install says why, with Open Its Page and Install from a File...")
{
    const phazite::test::StandInPackRelease source;
    phazite::Catalogue catalogue;
    catalogue.entries.push_back (source.served);
    AppScreen screen (nullptr, catalogue);
    auto* pack = screen.services.soundPacks.find (phazite::test::standInPackName);
    REQUIRE (pack != nullptr);
    const auto& address = source.servedRelease.zip;
    const auto id = phazite::test::standInPackId;

    auto& page = openPage (screen);
    page.setShown (CataloguePage::Show::soundPacks);
    CHECK (page.getShownIds() == juce::StringArray { "phazite-sounds", "phazite-grand-piano", id });
    auto* button = page.findButton (id);
    REQUIRE (button != nullptr);
    CHECK (button->getButtonText() == "Install");
    CHECK_FALSE (page.findFileButton (id)->isVisible());

    // Its download held halfway: Cancel, with the share downloaded.
    screen.packServer.answer (address, source.zip);
    screen.packServer.holdHalfway (address);
    phazite::test::Mouse (*button).click (button->getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return button->getButtonText().startsWith ("Cancel ("); }));
    CHECK (button->getButtonText().endsWith ("%)"));
    screen.packServer.letGo();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return button->getButtonText() == "Remove"; }));
    CHECK (pack->isInstalled());
    CHECK (pack->getFolder().getChildFile ("Bowed.sfz").existsAsFile());

    // Removed: Install again. The library looks through the pack just installed first.
    waitForLibrary (screen);
    phazite::test::Mouse (*button).click (button->getLocalBounds().getCentre());
    waitForRemoved (*button, *pack);
    CHECK_FALSE (pack->getFolder().exists());

    // A download that fails says why, with the maker's page and the way to install a zip downloaded elsewhere.
    screen.packServer.forget (address);
    phazite::test::Mouse (*button).click (button->getLocalBounds().getCentre());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return page.getErrorShown (id).isNotEmpty(); }));
    CHECK (button->getButtonText() == "Install");
    CHECK (page.findFileButton (id)->isVisible());
    auto pagesShown = 0;

    for (auto* each : phazite::test::findAll<juce::TextButton> (page))
        pagesShown += each->getTitle() == "Open Its Page" && each->isVisible() ? 1 : 0;

    CHECK (pagesShown == 1); // the failed row's alone
    CHECK (page.getErrorShown ("phazite-sounds").isEmpty());

    // The file chosen (as Install from a File... gives it) installs: the row says so, its error gone.
    pack->installFromFile (source.zip);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return button->getButtonText() == "Remove"; }));
    CHECK (page.getErrorShown (id).isEmpty());
    CHECK_FALSE (page.findFileButton (id)->isVisible());

    // Installed of another zip than the catalogue pins: Update.
    phazite::test::markInstalled (pack->getFolder(), phazite::test::standInPackName);
    screen.shell.closeModal();
    screen.shell.showCatalogue (CataloguePage::Show::soundPacks); // the page again, which reads the record afresh
    REQUIRE (screen.shell.getModal() != nullptr);
    auto* again = dynamic_cast<CataloguePage*> (&screen.shell.getModal()->getContent());
    REQUIRE (again != nullptr);
    CHECK (again->findButton (id)->getButtonText() == "Update");
}

TEST_CASE ("A sound pack's row offers Cancel while the pack installs, which stops it and leaves nothing of it")
{
    const phazite::test::StandInPackRelease source;
    phazite::Catalogue catalogue;
    catalogue.entries.push_back (source.served);
    AppScreen screen (nullptr, catalogue);
    auto* pack = screen.services.soundPacks.find (phazite::test::standInPackName);
    REQUIRE (pack != nullptr);
    const auto id = phazite::test::standInPackId;
    screen.packServer.answer (source.servedRelease.zip, source.zip);
    std::atomic<bool> unpacking { false };
    phazite::test::holdUnpacking (*pack, unpacking);

    auto& page = openPage (screen);
    page.setShown (CataloguePage::Show::soundPacks);
    auto* button = page.findButton (id);
    REQUIRE (button != nullptr);
    phazite::test::Mouse (*button).click (button->getLocalBounds().getCentre());
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&] { return unpacking.load() && button->getButtonText() == "Cancel (Installing...)"; }));
    CHECK (pack->getState() == phazite::SoundPack::State::installing);
    CHECK (button->isEnabled());
    CHECK (button->getTooltip().isNotEmpty());

    phazite::test::Mouse (*button).click (button->getLocalBounds().getCentre());
    REQUIRE (phazite::test::waitForSoundPack (*pack));
    CHECK (pack->getState() == phazite::SoundPack::State::notInstalled);
    CHECK_FALSE (pack->getFolder().exists());
    CHECK_FALSE (phazite::SoundPack::getWorkFolderOf (pack->getFolder().getParentDirectory()).exists());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return button->getButtonText() == "Install"; }));
    CHECK (page.getErrorShown (id).isEmpty());
}

TEST_CASE ("A sound pack the open project plays isn't removed: its row says so and nothing changes; once that project is closed, "
           "or where the project open doesn't play it, Remove sends it to the recycle bin")
{
    const phazite::test::StandInPackRelease source;
    phazite::Catalogue catalogue;
    catalogue.entries.push_back (source.served);
    AppScreen screen (nullptr, catalogue);
    auto* pack = screen.services.soundPacks.find (phazite::test::standInPackName);
    REQUIRE (pack != nullptr);
    const auto id = phazite::test::standInPackId;
    pack->installFromFile (source.zip);
    REQUIRE (phazite::test::waitForSoundPack (*pack));
    REQUIRE (pack->isInstalled());

    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("track.add"));
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto track = phazite::getTrackIDs (song).back();

    const auto clickRemove = [&screen, &id]
    {
        auto& page = openPage (screen);
        page.setShown (CataloguePage::Show::soundPacks);
        auto* button = page.findButton (id);
        REQUIRE (button != nullptr);
        REQUIRE (button->getButtonText() == "Remove");
        waitForLibrary (screen);
        phazite::test::Mouse (*button).click (button->getLocalBounds().getCentre());
        return button;
    };

    SUBCASE ("played by the open project, its recordings wholly in memory; then the project closed")
    {
        // A sampler that plays one of its programs, read whole: no file of the pack is open.
        phazite::DeviceID sampler;

        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.isBuiltIn && type.name == "Sampler")
                sampler = phazite::addDeviceTo (song, track, type, nullptr);

        REQUIRE (sampler.isValid());
        {
            const phazite::UndoStep step (song, "Instrument");
            phazite::setDeviceSound (song, sampler, phazite::schema::samplerInstrument,
                                     "pack:" + phazite::test::standInPackName + "/Bowed.sfz");
        }
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&]
            {
                return phazite::getInstrumentInfo (phazite::makeDeviceHandle (song, sampler)).state
                       == phazite::InstrumentInfo::State::loaded;
            }));
        CHECK (phazite::usesPack (context, phazite::test::standInPackName));
        CHECK (phazite::usesPack (context, phazite::test::standInPackName.toUpperCase())); // in any case

        auto* button = clickRemove();
        auto& page = *dynamic_cast<CataloguePage*> (&screen.shell.getModal()->getContent());
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return page.getErrorShown (id).isNotEmpty(); }));
        CHECK (page.getErrorShown (id)
               == "Phazite didn't remove Stand-In Strings: the open project plays it. Close the project, or take the pack's "
                  "instruments out of it, and try again.");
        CHECK (button->getButtonText() == "Remove");
        CHECK_FALSE (page.findFileButton (id)->isVisible()); // nothing failed to install
        CHECK (pack->isInstalled());
        CHECK (pack->getFolder().getChildFile ("Bowed.sfz").existsAsFile());
        CHECK (phazite::getInstrumentInfo (phazite::makeDeviceHandle (song, sampler)).state == phazite::InstrumentInfo::State::loaded);

        // The project closed (its changes left): Remove goes.
        screen.shell.closeModal();
        screen.session.askToSave =
            [] (const juce::File&, const juce::String&, std::function<void (phazite::ProjectSession::UnsavedChanges)> answer)
        { answer (phazite::ProjectSession::UnsavedChanges::discard); };
        auto closed = false;
        screen.session.closeThen ([&closed] (bool wasClosed) { closed = wasClosed; });
        REQUIRE (phazite::test::dispatchMessagesUntil ([&closed] { return closed; }));
        auto finished = false;
        screen.session.closeAndFinishThen ([&finished] { finished = true; }); // as Phazite closes it, the window staying
        REQUIRE (phazite::test::dispatchMessagesUntil ([&finished] { return finished; }));
        REQUIRE_FALSE (context.hasProject());
        CHECK_FALSE (phazite::usesPack (context, phazite::test::standInPackName));
    }

    SUBCASE ("a project open that doesn't play it")
    {
        CHECK_FALSE (phazite::usesPack (context, phazite::test::standInPackName));
    }

    auto* button = clickRemove();
    waitForRemoved (*button, *pack);
    CHECK_FALSE (pack->isInstalled());
    CHECK_FALSE (pack->getFolder().exists());
}

TEST_CASE ("The browser's rows for more sound packs open the page with its sound packs shown")
{
    // Its row, under Sounds and in each pack's folder there, at a click or Enter, calls onGetMoreSoundPacks (BrowserTests.cpp).
    AppScreen screen;
    auto* browser = phazite::test::findAll<phazite::ui::Browser> (screen.shell).getFirst();
    REQUIRE (browser != nullptr);
    REQUIRE (browser->onGetMoreSoundPacks != nullptr);
    browser->onGetMoreSoundPacks();
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.shell.getModal() != nullptr);
    auto* page = dynamic_cast<CataloguePage*> (&screen.shell.getModal()->getContent());
    REQUIRE (page != nullptr);
    CHECK (page->getShown() == CataloguePage::Show::soundPacks);
    CHECK (page->getShownIds()[0] == "phazite-sounds");
    CHECK_FALSE (page->getShownIds().contains ("dexed"));

    // The command opens it with everything shown.
    REQUIRE (screen.registry.invoke ("browser.getMore"));
    phazite::test::dispatchPendingMessages();
    auto* all = dynamic_cast<CataloguePage*> (&screen.shell.getModal()->getContent());
    REQUIRE (all != nullptr);
    CHECK (all->getShown() == CataloguePage::Show::all);
}

TEST_CASE ("Get More Plug-ins' foot says where the plug-ins and the packs go, naming the scan by its command's own name")
{
    AppScreen screen;
    // As the window registers it, with its own name.
    screen.registry.add (
        { .id = "options.scanPlugins", .name = phazite::text::app::commands::options::scanPlugins::name, .perform = [] {} });
    auto& page = openPage (screen);
    REQUIRE (screen.services.pluginInstalls.getCatalogue().leftOut == 0);
    CHECK (page.getFooterText()
           == "Installed in " + screen.services.pluginInstalls.getFolder().getFullPathName()
                  + ", which Scan for Plug-ins always looks in. Sound packs are installed in "
                  + screen.services.soundPacks.getFolder().getFullPathName() + ", and each shows under Sounds in the browser.");
}
