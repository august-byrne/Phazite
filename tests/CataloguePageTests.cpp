// SPDX-License-Identifier: AGPL-3.0-or-later
// Get More Plug-ins (ui/browser/CataloguePage.h) in the whole window (AppScreen.h): opened by its command in the window's
// card, the catalogue by category, filtered; an install from a test zip and its removal; a download that fails, said in its
// row; the page used by the keys alone; and the page in the smallest window. Nothing here reaches the internet: the shipped
// catalogue's entries are only listed, never installed.
#include "AppScreen.h"
#include "CatalogueTestHelpers.h"
#include "ui/browser/Browser.h"
#include "ui/browser/CataloguePage.h"

#include <typeinfo>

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
    CHECK (card->getCardTitle() == "Get More Plug-ins");
    auto* page = dynamic_cast<CataloguePage*> (&card->getContent());
    REQUIRE (page != nullptr);
    return *page;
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

TEST_CASE ("Get More Plug-ins opens by its command in the window's card, lists the catalogue by category, and filters it")
{
    AppScreen screen;
    auto& page = openPage (screen);

    const auto& entries = screen.services.pluginInstalls.getCatalogue().entries;
    REQUIRE (entries.size() >= 29);
    CHECK (page.getShownIds().size() == (int) entries.size());
    CHECK (page.showsSourcesSentence());
    CHECK (page.getFilter().hasKeyboardFocus (false)); // the keys in the filter, as the card opens

    // Instruments first, then effects, then tools.
    const auto shown = page.getShownIds();
    CHECK (shown.indexOf ("dexed") < shown.indexOf ("dragonfly-reverb"));
    CHECK (shown.indexOf ("dragonfly-reverb") < shown.indexOf ("neuralnote"));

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

    type ({});
    CHECK (page.getShownIds().size() == (int) entries.size());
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

    // Tab from the filter: the first row's button.
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    phazite::test::dispatchPendingMessages();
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
    CHECK (page.getShownIds().size() == 14);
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
