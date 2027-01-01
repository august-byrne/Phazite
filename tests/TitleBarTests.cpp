// SPDX-License-Identifier: AGPL-3.0-or-later
// The bar along the top of the window (src/ui/shell/TitleBar.h), in the window's content as the app builds it: Undo and
// Redo, the command search, the panels' switches, the menus folding in a narrow window, the project's name, and what the
// window's frame does where (the window itself, with its frame, is the app's: app/MainWindow.h).
#include "AppScreen.h"
#include "GoldenFiles.h"
#include "model/arrangement/PlaylistModel.h"
#include "ui/shell/TitleBar.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/WindowButton.h"

#include <iterator>
#include <vector>

namespace
{
using Screen = phazite::test::AppScreen;
using Kind = juce::Component::WindowControlKind;

// Menus as the main window's are named, each empty.
struct Menus : public juce::MenuBarModel
{
    juce::StringArray getMenuBarNames() override { return { "File", "Edit", "Add", "View", "Options", "Help" }; }
    juce::PopupMenu getMenuForIndex (int, const juce::String&) override { return {}; }
    void menuItemSelected (int, int) override {}
};

// The window's buttons, counting what they are asked to do.
struct WindowActions
{
    int minimised = 0, toggled = 0, closed = 0;
    bool maximised = false;

    phazite::ui::TitleBar::WindowActions get()
    {
        return { .minimise = [this] { ++minimised; },
                 .toggleMaximised = [this] { ++toggled; },
                 .close = [this] { ++closed; },
                 .isMaximised = [this] { return maximised; } };
    }
};

juce::Component* findButton (juce::Component& bar, const juce::String& title)
{
    for (auto* button : phazite::test::findAll<juce::Button> (bar))
        if (button->getTitle() == title && button->isVisible())
            return button;

    return nullptr;
}
} // namespace

TEST_CASE ("The title bar's Undo and Redo name the step they take, and the search opens from the middle")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();
    auto& bar = screen.shell.getTitleBar();
    auto* undo = dynamic_cast<juce::Button*> (findButton (bar, "Undo"));
    auto* redo = dynamic_cast<juce::Button*> (findButton (bar, "Redo"));
    REQUIRE (undo != nullptr);
    REQUIRE (redo != nullptr);
    phazite::test::runTimersUntil ([undo] { return ! undo->isEnabled(); });
    CHECK_FALSE (undo->isEnabled());
    CHECK_FALSE (redo->isEnabled());

    // A track added: Undo names it, and takes it away; then Redo can.
    const auto tracks = phazite::getAllPlaylistTracks (screen.session.getContext()).size();
    REQUIRE (screen.registry.invoke ("track.add"));
    phazite::test::runTimersUntil ([undo] { return undo->isEnabled(); });
    CHECK (undo->getTooltip().startsWith ("Undo Add Track"));
    phazite::test::Mouse mouse (*undo);
    mouse.click (undo->getLocalBounds().getCentre());
    CHECK (phazite::getAllPlaylistTracks (screen.session.getContext()).size() == tracks);
    phazite::test::runTimersUntil ([redo] { return redo->isEnabled(); });
    CHECK (redo->isEnabled());

    // The search in the middle of the bar, with Undo and Redo just left of it.
    auto& search = bar.getSearchBox();
    CHECK (std::abs (search.getBounds().getCentreX() - bar.getWidth() / 2) <= 1);
    CHECK (redo->getRight() < search.getX());
    CHECK (undo->getRight() < redo->getX());
    CHECK (search.getTitle() == juce::String ("Search commands"));
}

TEST_CASE ("The title bar's switches show which panels show, and show or hide them")
{
    Screen screen;
    auto& bar = screen.shell.getTitleBar();
    auto* leftSwitch = dynamic_cast<juce::Button*> (findButton (bar, "Left panel"));
    REQUIRE (leftSwitch != nullptr);
    CHECK (leftSwitch->getToggleState());

    phazite::test::Mouse mouse (*leftSwitch);
    mouse.click (leftSwitch->getLocalBounds().getCentre());
    CHECK_FALSE (screen.shell.getPanelLayout().isShown (phazite::ui::Panel::left));
    CHECK_FALSE (leftSwitch->getToggleState());
    mouse.pause();
    mouse.click (leftSwitch->getLocalBounds().getCentre());
    CHECK (screen.shell.getPanel (phazite::ui::Panel::left).isShowing());
    CHECK (leftSwitch->getToggleState());

    // A maximized panel leaves the others' switches unlit: they are out of sight.
    REQUIRE (screen.registry.invoke ("view.maximizeSong"));
    CHECK_FALSE (leftSwitch->getToggleState());
}

TEST_CASE ("The title bar's menus fold into one button in a narrow window, and it says where the window is dragged")
{
    Menus menus; // before the window, which shows them, so that they outlive it
    WindowActions actions;
    phazite::ui::LookAndFeel lookAndFeel; // the app's, which sizes the menus
    Screen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    auto& bar = screen.shell.getTitleBar();
    bar.setMenus (&menus);
    bar.setWindowActions (actions.get());
    bar.setProjectName ("My Song", true);
    CHECK (bar.getProjectName() == juce::String::fromUTF8 ("My Song \xe2\x80\xa2"));

    auto* menuBar = phazite::test::findAll<juce::MenuBarComponent> (bar).getFirst();
    REQUIRE (menuBar != nullptr);
    CHECK (menuBar->isVisible());
    CHECK (findButton (bar, "Menus") == nullptr);
    phazite::test::checkChildrenApart (bar);

    // The search stays in the middle of the window, narrower beside the menus and the name.
    CHECK (std::abs (bar.getSearchBox().getBounds().getCentreX() - bar.getWidth() / 2) <= 1);
    CHECK (bar.getSearchBox().getWidth() >= phazite::ui::Shell::searchMinimumWidth);

    // The window's buttons and the bar's own controls, and between them, the window's caption.
    auto* close = findButton (bar, "Close");
    auto* maximise = findButton (bar, "Maximize");
    auto* minimise = findButton (bar, "Minimize");
    REQUIRE (close != nullptr);
    REQUIRE (maximise != nullptr);
    REQUIRE (minimise != nullptr);
    CHECK (close->getRight() == bar.getWidth());
    CHECK (bar.getControlAt (close->getBounds().getCentre()) == Kind::close);
    CHECK (bar.getControlAt (maximise->getBounds().getCentre()) == Kind::maximise);
    CHECK (bar.getControlAt (minimise->getBounds().getCentre()) == Kind::minimise);
    CHECK (bar.getControlAt (bar.getSearchBox().getBounds().getCentre()) == Kind::client);
    CHECK (bar.getControlAt (menuBar->getBounds().getCentre()) == Kind::client);
    CHECK (bar.getControlAt ({ (menuBar->getRight() + findButton (bar, "Undo")->getX()) / 2, bar.getHeight() / 2 }) == Kind::caption);

    // Screen readers press the window's buttons as buttons.
    dynamic_cast<juce::Button*> (close)->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (actions.closed == 1);

    // At the window's least width the menus fold into one button, and nothing overlaps.
    screen.window.setSize (800, 600);
    CHECK_FALSE (menuBar->isVisible());
    CHECK (findButton (bar, "Menus") != nullptr);
    phazite::test::checkChildrenApart (bar);

    // Without them (in full screen, and where the system's title bar is above it), the bar has none; back while another window is in
    // front, they are as faint as the rest of the bar, and work.
    bar.setWindowActions (std::nullopt);
    CHECK (findButton (bar, "Close") == nullptr);
    bar.setWindowActive (false);
    bar.setWindowActions (actions.get());

    for (const auto* title : { "Close", "Maximize", "Minimize" })
    {
        const auto* button = dynamic_cast<phazite::ui::WindowButton*> (findButton (bar, title));
        REQUIRE (button != nullptr);
        CHECK (button->isDimmed());
        CHECK (button->isEnabled());
    }

    bar.setWindowActive (true);
    CHECK_FALSE (dynamic_cast<phazite::ui::WindowButton*> (findButton (bar, "Close"))->isDimmed());
    bar.setWindowActions (std::nullopt);
    bar.setMenus (nullptr);
    screen.window.setLookAndFeel (nullptr);
}

TEST_CASE ("Phazite's logo is at the title bar's left end, as VS Code's, drags the window, and goes while the window fills the screen")
{
    Menus menus;                          // before the window, which shows them, so that they outlive it
    phazite::ui::LookAndFeel lookAndFeel; // the app's, which sizes the menus
    Screen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    auto& bar = screen.shell.getTitleBar();
    bar.setMenus (&menus);
    auto* menuBar = phazite::test::findAll<juce::MenuBarComponent> (bar).getFirst();
    REQUIRE (menuBar != nullptr);

    // In a slot as wide as the bar is tall at its left end, the menus right after it; it drags the window.
    REQUIRE (bar.isLogoShown());
    const auto slot = bar.getLogoArea();
    CHECK (slot == juce::Rectangle<int> (0, 0, phazite::ui::Shell::logoSlotWidth, bar.getHeight()));
    CHECK (menuBar->getX() == slot.getRight());
    CHECK (bar.getControlAt (slot.getCentre()) == Kind::caption);
    phazite::test::checkChildrenApart (bar);

    // Drawn in its own colours in the middle of the slot, whatever the theme: a frame of blue faces, and a smaller cube in it,
    // its top blue.
    const auto drawn = bar.createComponentSnapshot (slot);
    const auto cubeTop = drawn.getPixelAt (slot.getCentreX(), slot.getCentreY() - 4);
    CHECK (cubeTop.getBlue() > cubeTop.getRed() + 60);
    const auto face = drawn.getPixelAt (slot.getCentreX() - phazite::ui::Shell::logoSize / 2 + 3, slot.getCentreY());
    CHECK (face.getBlue() > face.getRed() + 100); // the frame's left face, in blue
    CHECK (drawn.getPixelAt (2, 2) == phazite::ui::getPalette (bar).surface);

    // While the window fills the screen it goes, as VS Code's does, and the menus move to the bar's edge.
    bar.setLogoShown (false);
    CHECK_FALSE (bar.isLogoShown());
    CHECK (bar.getLogoArea().isEmpty());
    CHECK (menuBar->getX() == phazite::ui::Space::xs);
    bar.setLogoShown (true);
    CHECK (menuBar->getX() == slot.getRight());

    bar.setMenus (nullptr);
    screen.window.setLookAndFeel (nullptr);
}

TEST_CASE ("The panels keep out of the band along a restored window's sides, and the bars reach them")
{
    using phazite::ui::Panel;
    Screen screen;
    auto& shell = screen.shell;
    const auto inset = phazite::ui::Shell::edgeInset;

    shell.setEdgeInset (inset); // as the main window sets it with Phazite's title bar, while it isn't maximized
    CHECK (shell.getPanel (Panel::left).getX() == inset + phazite::ui::Shell::activityBarWidth); // beside the activity bar
    CHECK (shell.getPanel (Panel::inspector).getRight() == shell.getWidth() - inset);
    CHECK (shell.getTitleBar().getWidth() == shell.getWidth());
    CHECK (shell.getStatusBar().getWidth() == shell.getWidth());

    // Maximized: the cards' gap from the window's sides, as VS Code's Modern UI keeps.
    shell.setEdgeInset (0);
    CHECK (shell.getPanel (Panel::left).getX() == phazite::ui::Shell::cardGap + phazite::ui::Shell::activityBarWidth);
    CHECK (shell.getPanel (Panel::inspector).getRight() == shell.getWidth() - phazite::ui::Shell::cardGap);
}

TEST_CASE ("The title bar's panel switches show a wash under the pointer and the keyboard's focus in every look, their state in "
           "their picture alone")
{
    // A quiet key of the title bar (ui/theme/Materials.h), as the Layout button beside them: they drew their own wash and no
    // focus outline, though Tab reaches them.
    Screen screen;
    auto& bar = screen.shell.getTitleBar();
    auto* leftSwitch = dynamic_cast<juce::Button*> (findButton (bar, "Left panel"));
    REQUIRE (leftSwitch != nullptr);
    CHECK (leftSwitch->getWantsKeyboardFocus());

    const auto differs = [] (const juce::Image& a, const juce::Image& b)
    {
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    return true;

        return false;
    };

    constexpr phazite::ui::ThemeName themes[] { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::porcelainDark,
                                                phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark };
    std::vector<juce::Image> rests;

    const auto paint = [leftSwitch] (phazite::ui::ThemeName theme)
    {
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        leftSwitch->setLookAndFeel (&lookAndFeel);
        auto image = leftSwitch->createComponentSnapshot (leftSwitch->getLocalBounds());
        leftSwitch->setLookAndFeel (nullptr);
        return image;
    };

    for (const auto theme : themes)
    {
        CAPTURE (static_cast<int> (theme));
        rests.push_back (paint (theme));
        leftSwitch->setState (juce::Button::buttonOver);
        CHECK (differs (rests.back(), paint (theme)));
        leftSwitch->setState (juce::Button::buttonNormal);
    }

    phazite::ui::setShownFocused (*leftSwitch);

    for (size_t i = 0; i < std::size (themes); ++i)
    {
        CAPTURE (static_cast<int> (themes[i]));
        CHECK (differs (rests[i], paint (themes[i])));
    }
}
