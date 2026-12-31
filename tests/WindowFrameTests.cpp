// SPDX-License-Identifier: AGPL-3.0-or-later
// The windows beside the main one (src/ui/components/WindowFrame.h) as ui::LookAndFeel draws them: the main window's title bar with its
// colour, its logo and its buttons, what each point of their frame does, and the boxes that ask or tell something. The windows are on
// the desktop through peers with no window behind them (createHeadlessPeer()), so that they are the same on every machine; what a
// window manager does with one is in tests/LinuxWindowTests.cpp.
#include "ButtonIntentWalk.h"
#include "HelperWindows.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "ui/components/WindowFrame.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/WindowButton.h"

#include <utility>

namespace
{
using phazite::ui::Shell::edgeInset;
using phazite::ui::Shell::resizeBand;
using phazite::ui::Shell::titleBarHeight;
using phazite::ui::Shell::windowButtonWidth;
using Kind = juce::Component::WindowControlKind;

// Phazite's look as the app sets it, for every window made while it lives, with the title bars Phazite draws where it can (not on
// macOS, whose windows keep the system's: the tests of a drawn one have nothing to look at there).
struct Look
{
    Look()
    {
        lookAndFeel.setTitleBarsDrawn (true);
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    }

    ~Look() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

    bool drawsNoTitleBars() const
    {
        if (lookAndFeel.drawsTitleBars())
            return false;

        MESSAGE ("Not run: windows have the system's title bar here.");
        return true;
    }

    phazite::ui::LookAndFeel lookAndFeel;
};

// A window beside the main one, as Phazite makes a device's or a panel's.
class PopOut final : public phazite::ui::FramedWindow<juce::DocumentWindow>
{
public:
    explicit PopOut (int buttons, bool canBeResized = false)
        : FramedWindow ("Reverb - Drums", juce::Colours::red, buttons, false)
    {
        setResizable (canBeResized, false);
        shown.setSize (400, 200);
        setContentNonOwned (&shown, true);
        addToDesktop();
        setVisible (true);
    }

    ~PopOut() override { clearContentComponent(); }

    // The title bar as it shows, painted by JUCE's own renderer, the same on every system.
    juce::Image paintTitleBar()
    {
        return createComponentSnapshot (getLocalBounds().withHeight (phazite::ui::Shell::titleBarHeight), true, 1.0f,
                                        juce::SoftwareImageType());
    }

    Kind at (int x, int y) const { return findControlAtPoint (juce::Point<int> (x, y).toFloat()); }

    juce::Component shown;

private:
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions& options) override
    {
        return phazite::test::createHeadlessPeer (*this, options);
    }
};

// The colour of the main window's title bar in a component's theme, as TitleBar::paint() fills it: one colour in every look.
juce::Colour getBarColour (const juce::Component& c)
{
    juce::Image pixel (juce::Image::RGB, 1, 1, true, juce::SoftwareImageType());
    juce::Graphics g (pixel);
    const auto& palette = phazite::ui::getPalette (c);
    phazite::ui::drawPlate (g, phazite::ui::getLook (c), palette,
                            { .kind = phazite::ui::PlateKind::frame, .area = { 1.0f, 1.0f }, .fill = palette.surface });
    return pixel.getPixelAt (0, 0);
}

// How many pixels of a part of a picture aren't the colour behind them.
int countInk (const juce::Image& image, juce::Rectangle<int> area, juce::Colour behind)
{
    auto ink = 0;

    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            ink += image.getPixelAt (x, y).withAlpha (1.0f) != behind.withAlpha (1.0f) ? 1 : 0;

    return ink;
}

// Whether a part of a picture holds Phazite's logo, which is blue in every theme.
bool holdsLogo (const juce::Image& image, juce::Rectangle<int> area)
{
    auto blue = 0;

    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            if (const auto pixel = image.getPixelAt (x, y); pixel.getBlue() > pixel.getRed() + 40)
                ++blue;

    return blue > 40;
}
} // namespace

TEST_CASE ("A window beside the main one has its title bar in every theme: its colour, Phazite's logo, the window's name and its buttons")
{
    Look look;

    if (look.drawsNoTitleBars())
        return;

    PopOut window (juce::DocumentWindow::allButtons, true);
    REQUIRE_FALSE (window.isUsingNativeTitleBar());
    phazite::test::checkButtonIntents (window, "A window's title bar");

    for (const auto theme : phazite::ui::everyTheme)
    {
        CAPTURE ((int) theme);
        look.lookAndFeel.setTheme (theme);
        window.sendLookAndFeelChange(); // as ui::refreshTheme() tells every window
        const auto bar = window.paintTitleBar();
        const auto behind = getBarColour (window);

        // Phazite's logo at its left end, then the window's name, then nothing up to the buttons.
        const juce::Rectangle<int> logo (0, 0, phazite::ui::Shell::logoSlotWidth, titleBarHeight);
        CHECK (holdsLogo (bar, logo));
        const auto name = juce::Rectangle<int> (logo.getRight(), 0, 110, titleBarHeight);
        CHECK (countInk (bar, name.withTrimmedTop (resizeBand), behind) > 100);
        const auto* minimise = window.getMinimiseButton();
        REQUIRE (minimise != nullptr);
        const auto free = juce::Rectangle<int> (name.getRight(), 1, minimise->getX() - name.getRight(), titleBarHeight - 1);
        REQUIRE (free.getWidth() > 50);
        CHECK (countInk (bar, free, behind) == 0);

        // The main window's own buttons, to the window's right edge, each with its glyph in its middle.
        auto right = window.getWidth();

        for (auto* button : { window.getCloseButton(), window.getMaximiseButton(), window.getMinimiseButton() })
        {
            REQUIRE (dynamic_cast<phazite::ui::WindowButton*> (button) != nullptr);
            CHECK (button->getBounds() == juce::Rectangle<int> (right - windowButtonWidth, 0, windowButtonWidth, titleBarHeight));
            CHECK (countInk (bar, button->getBounds().withSizeKeepingCentre (12, 12), behind) > 4);
            right -= windowButtonWidth;
        }
    }
}

TEST_CASE ("What a window beside the main one shows has its own size, inside the frame")
{
    Look look;

    if (look.drawsNoTitleBars())
        return;

    for (const auto resizable : { false, true })
    {
        CAPTURE (resizable);
        PopOut window (juce::DocumentWindow::closeButton, resizable);
        const auto frame = window.getContentComponentBorder();
        CHECK (frame.getTop() == titleBarHeight);
        CHECK (window.shown.getBounds() == juce::Rectangle<int> (frame.getLeft(), titleBarHeight, 400, 200));
        CHECK (window.getWidth() == 400 + frame.getLeftAndRight());
        CHECK (window.getHeight() == 200 + frame.getTopAndBottom());

        // Beside the band that resizes the window, which a scroll bar or a plug-in's editor would take the mouse from.
        if (resizable)
            CHECK (frame.getLeft() == edgeInset);

        // Placed, and limited, by what it shows.
        window.setContentBounds ({ 100, 100, 300, 150 });
        CHECK (window.shown.getScreenBounds() == juce::Rectangle<int> (100, 100, 300, 150));
        window.setContentLimits (250, 120, 500, 400);
        window.setBoundsConstrained ({ 0, 0, 10, 10 });
        CHECK (window.shown.getWidth() == 250);
        CHECK (window.shown.getHeight() == 120);

        // Maximized, up to the screen's edges.
        window.setFullScreen (true);
        window.setBounds (0, 0, 800, 600);
        CHECK (window.shown.getBounds() == juce::Rectangle<int> (0, titleBarHeight, 800, 600 - titleBarHeight));
    }
}

TEST_CASE ("The title bar of a window beside the main one moves it, its edges resize it, and its buttons are the window's")
{
    Look look;

    if (look.drawsNoTitleBars())
        return;

    PopOut fixed (juce::DocumentWindow::closeButton);
    const auto width = fixed.getWidth(), height = fixed.getHeight(), middle = titleBarHeight / 2;

    // One that can't be resized: its title bar moves it, up to its very edges.
    for (const auto x : { 0, 10, width / 2, width - windowButtonWidth - 1 })
        CHECK (fixed.at (x, middle) == Kind::caption);

    CHECK (fixed.at (width / 2, 0) == Kind::caption);
    CHECK (fixed.at (width - 10, middle) == Kind::close);
    CHECK (fixed.at (width / 2, titleBarHeight) == Kind::client);
    CHECK (fixed.at (0, height - 1) == Kind::client);

    // One that can: a band along the top, and the title bar's sides. JUCE says what the sides below do.
    PopOut resizable (juce::DocumentWindow::allButtons, true);
    const auto right = resizable.getWidth() - 1;
    CHECK (resizable.at (0, 0) == Kind::sizeTopLeft);
    CHECK (resizable.at (right / 2, resizeBand - 1) == Kind::sizeTop);
    CHECK (resizable.at (right, 0) == Kind::sizeTopRight);
    CHECK (resizable.at (0, middle) == Kind::sizeLeft);
    CHECK (resizable.at (right, middle) == Kind::sizeRight);
    CHECK (resizable.at (right / 2, resizeBand) == Kind::caption);
    CHECK (resizable.at (right - 10, middle) == Kind::close);
    CHECK (resizable.at (right - windowButtonWidth - 10, middle) == Kind::maximise);
    CHECK (resizable.at (right - 2 * windowButtonWidth - 10, middle) == Kind::minimise);
    CHECK (resizable.at (right / 2, titleBarHeight) == Kind::client);

    // Maximized it has no edges, and its corner closes it.
    resizable.setFullScreen (true);
    resizable.setBounds (0, 0, 800, 600);
    CHECK (resizable.at (0, 0) == Kind::caption);
    CHECK (resizable.at (400, 0) == Kind::caption);
    CHECK (resizable.at (799, 0) == Kind::close);

    // With the system's title bar all of the window is what it shows.
    PopOut native (juce::DocumentWindow::closeButton);
    native.setUsingNativeTitleBar (true);
    CHECK (native.at (native.getWidth() / 2, 10) == Kind::client);
    CHECK (native.shown.getBounds() == native.getLocalBounds());
}

TEST_CASE ("What pops up over a window's title bar has the mouse there")
{
    // As the FM synth's algorithms, which can reach over the top of its window: a press on one there would only move the window.
    Look look;

    if (look.drawsNoTitleBars())
        return;

    PopOut window (juce::DocumentWindow::allButtons, true);
    juce::Component picker;
    picker.setBounds (50, 10, window.getWidth() - 60, 100);
    static_cast<juce::Component&> (window).addChildComponent (picker); // as a call-out box adds itself
    const auto middle = titleBarHeight / 2, close = window.getWidth() - 20;
    CHECK (window.at (100, middle) == Kind::caption); // not shown yet
    CHECK (window.at (close, middle) == Kind::close);

    picker.setVisible (true);
    CHECK (window.at (100, middle) == Kind::client);
    CHECK (window.at (close, middle) == Kind::client);
    CHECK (window.at (20, middle) == Kind::caption); // beside it
    CHECK (window.at (100, resizeBand + 1) == Kind::caption);

    picker.setInterceptsMouseClicks (false, false); // a hint, which lets the mouse through
    CHECK (window.at (100, middle) == Kind::caption);
}

TEST_CASE ("A window's buttons go faint while another window is in front, and still work")
{
    // JUCE greys them, so that a press on one only brought the window forward (JUCE workaround W107).
    Look look;

    if (look.drawsNoTitleBars())
        return;

    PopOut window (juce::DocumentWindow::allButtons, true);
    REQUIRE_FALSE (window.isActiveWindow()); // the tests' program isn't the one in front
    window.activeWindowStatusChanged();

    for (auto* button : { window.getCloseButton(), window.getMaximiseButton(), window.getMinimiseButton() })
    {
        CHECK (button->isEnabled());
        const auto* drawn = dynamic_cast<phazite::ui::WindowButton*> (button);
        REQUIRE (drawn != nullptr);
        CHECK (drawn->isDimmed());
    }
}

TEST_CASE ("Escape closes a dialog only where nothing in it took the key")
{
    // JUCE's Close button follows the key itself, whatever has the keyboard: a field that Escape leaves closed its dialog too, once
    // the title bar was Phazite's (JUCE workaround W107).
    Look look;

    if (look.drawsNoTitleBars())
        return;

    class HeadlessDialog final : public phazite::ui::Dialog
    {
    public:
        using Dialog::Dialog;

    private:
        juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions& options) override
        {
            return phazite::test::createHeadlessPeer (*this, options);
        }
    };

    auto* shown = new juce::Component();
    shown->setSize (300, 200);
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Export";
    options.content.setOwned (shown);
    options.escapeKeyTriggersCloseButton = true;
    options.resizable = false;
    const phazite::test::ScopedDisplay display; // JUCE centres a dialog on its display
    HeadlessDialog dialog (options);
    dialog.addToDesktop();
    dialog.setVisible (true);
    CHECK (shown->getWidth() == 300);
    CHECK (shown->getHeight() == 200);

    auto* close = dialog.getCloseButton();
    REQUIRE (close != nullptr);
    CHECK (dialog.getMinimiseButton() == nullptr);
    CHECK (dialog.getMaximiseButton() == nullptr);
    CHECK_FALSE (close->isRegisteredForShortcut (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (close->isRegisteredForShortcut (juce::KeyPress (juce::KeyPress::F4Key, juce::ModifierKeys::altModifier, 0)));

    // The key that nothing in the dialog took comes to the dialog.
    REQUIRE (dialog.getPeer() != nullptr);
    dialog.getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK_FALSE (dialog.isVisible());
}

TEST_CASE ("A dialog launched shows what it was given at its own size, holds up the other windows, and goes as it closes")
{
    if (phazite::test::isScreenMissing())
        return;

    Look look;
    auto* shown = new juce::Component();
    shown->setSize (300, 200);
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Export";
    options.content.setOwned (shown);
    options.resizable = false;
    const juce::Component::SafePointer<juce::DialogWindow> dialog (phazite::ui::launchDialog (options));
    REQUIRE (dialog != nullptr);
    CHECK (dialog->isUsingNativeTitleBar() == ! look.lookAndFeel.drawsTitleBars());
    CHECK (dialog->isOnDesktop());
    CHECK (dialog->isVisible());
    CHECK (dialog->isCurrentlyModal());
    CHECK (dialog->getContentComponent() == shown);
    CHECK (shown->getWidth() == 300);
    CHECK (shown->getHeight() == 200);

    dialog->closeButtonPressed();
    CHECK (phazite::test::dispatchMessagesUntil ([&dialog] { return dialog == nullptr; }));
}

TEST_CASE ("Phazite draws the title bars on Windows, never on macOS, and on Linux as it is told")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::Component component;
    CHECK_FALSE (phazite::ui::drawsTitleBars (component)); // JUCE's own look
    component.setLookAndFeel (&lookAndFeel);

    for (const auto told : { true, false })
    {
        lookAndFeel.setTitleBarsDrawn (told);
#if JUCE_WINDOWS
        const auto expected = true;
#elif JUCE_LINUX || JUCE_BSD
        const auto expected = told;
#else
        const auto expected = false;
#endif
        CHECK (lookAndFeel.drawsTitleBars() == expected);
        CHECK (phazite::ui::drawsTitleBars (component) == expected);
    }

    component.setLookAndFeel (nullptr);
}

TEST_CASE ("A table's column headings are in each theme's colours, the one it is sorted by with its arrow")
{
    // The plug-ins window's, JUCE's own list: light grey in every theme before.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::TableHeaderComponent header;
    header.setLookAndFeel (&lookAndFeel);
    header.addColumn ("Name", 1, 200);
    header.addColumn ("Format", 2, 100);
    header.setSize (300, 22);
    const juce::Rectangle<int> name (4, 0, 100, 21), arrow (180, 0, 19, 21);

    for (const auto theme : phazite::ui::everyTheme)
    {
        CAPTURE ((int) theme);
        lookAndFeel.setTheme (theme);
        const auto behind = lookAndFeel.getPalette().surfaceRaised;
        const auto paint = [&header]
        { return header.createComponentSnapshot (header.getLocalBounds(), true, 1.0f, juce::SoftwareImageType()); };

        header.setSortColumnId (2, true);
        const auto other = paint();
        CHECK (countInk (other, name, behind) > 30);
        CHECK (countInk (other, arrow, behind) == 0);
        CHECK (other.getPixelAt (120, 10) == behind);
        CHECK (countInk (other, { 0, 21, 300, 1 }, behind) == 300); // the line under them, and between them
        CHECK (countInk (other, { 199, 0, 1, 21 }, behind) == 21);

        // Up from the first to the last, and down the other way.
        header.setSortColumnId (1, true);
        const auto up = paint();
        header.setSortColumnId (1, false);
        const auto down = paint();
        CHECK (countInk (up, arrow, behind) > 10);
        CHECK (countInk (up, arrow.withTrimmedTop (11), behind) > countInk (up, arrow.withHeight (11), behind));
        CHECK (countInk (down, arrow.withTrimmedTop (11), behind) < countInk (down, arrow.withHeight (11), behind));
    }

    header.setLookAndFeel (nullptr);
}

TEST_CASE ("A box that asks or tells something has Phazite's icon beside its text, and an edge")
{
    if (phazite::test::isScreenMissing()) // JUCE puts the box on the desktop as it makes it
        return;

    Look look;
    const auto& palette = look.lookAndFeel.getPalette();
    using Type = juce::MessageBoxIconType;

    for (const auto& [type, colour] : { std::pair (Type::QuestionIcon, palette.focus), std::pair (Type::InfoIcon, palette.focus),
                                        std::pair (Type::WarningIcon, palette.warning), std::pair (Type::NoIcon, palette.surfaceRaised) })
    {
        CAPTURE ((int) type);
        const auto box = look.lookAndFeel.createAlertWindowForOptions (juce::MessageBoxOptions()
                                                                           .withIconType (type)
                                                                           .withTitle ("Save changes?")
                                                                           .withMessage ("Save the changes first?")
                                                                           .withButton ("Save", 1)
                                                                           .withButton ("Cancel", 0));
        const auto picture = box->createComponentSnapshot (box->getLocalBounds(), true, 1.0f, juce::SoftwareImageType());

        for (const auto corner : { picture.getBounds().getTopLeft(), picture.getBounds().getBottomRight().translated (-1, -1) })
            CHECK (picture.getPixelAt (corner.x, corner.y) == palette.border);

        CHECK (picture.getPixelAt (1, 1) == palette.surfaceRaised);

        // The icon's own colour in the column that JUCE leaves for it, none of JUCE's drawing, which reaches the box's corner.
        auto drawnIn = 0;
        const juce::Rectangle<int> column (2, 2, 78, 70);

        for (int y = column.getY(); y < column.getBottom(); ++y)
            for (int x = column.getX(); x < column.getRight(); ++x)
                drawnIn += picture.getPixelAt (x, y) == colour ? 1 : 0;

        CHECK (countInk (picture, column.withHeight (20), palette.surfaceRaised) == 0);

        if (type == Type::NoIcon)
            CHECK (countInk (picture, column, palette.surfaceRaised) == 0);
        else
            CHECK (drawnIn > 20);
    }
}
