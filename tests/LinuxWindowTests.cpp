// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite's windows ask of a Linux desktop's window manager (src/ui/components/LinuxWindow.h), on a real X server that has
// none, as the tests' virtual screen: a second connection to the server plays it. It says what it does, hears what the windows
// ask, and does it or not. On a desktop with a window manager of its own they aren't run, as they would take its place.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1 // JUCE's own window system, for the X functions it loads
#include <juce_gui_basics/juce_gui_basics.h>

// Macros of the X headers that would change the headers below.
#undef Always
#undef Bool
#undef False
#undef None
#undef Status
#undef Success
#undef True

#include "HelperWindows.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "ui/components/LinuxWindow.h"
#include "ui/components/WindowFrame.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if JUCE_LINUX || JUCE_BSD
namespace
{
using phazite::test::dispatchMessagesUntil;
using phazite::test::dispatchPendingMessages;
using phazite::ui::Shell::titleBarHeight;

// The X server's functions, which JUCE loads as its window system begins.
juce::X11Symbols& getX()
{
    juce::XWindowSystem::getInstance();
    return *juce::X11Symbols::getInstance();
}

// The window manager: what it says it does is what it is made with (an empty list: none runs, as nothing says so).
class WindowManager
{
public:
    struct Asked
    {
        std::string what;
        std::array<long, 5> details;
    };

    explicit WindowManager (std::vector<const char*> does)
        : x (getX()),
          display (x.xOpenDisplay (nullptr))
    {
        REQUIRE (display != nullptr);
        root = x.xDefaultRootWindow (display);
        x.xSelectInput (display, root, SubstructureNotifyMask);
        setNames (root, "_NET_SUPPORTED", does);
    }

    ~WindowManager()
    {
        x.xDeleteProperty (display, root, atom ("_NET_SUPPORTED"));
        x.xCloseDisplay (display);
    }

    // Whether the desktop has one of its own.
    static bool isThereAnother()
    {
        auto& x = getX();
        auto* display = x.xOpenDisplay (nullptr);
        REQUIRE (display != nullptr);
        const auto found = ! read (x, display, x.xDefaultRootWindow (display), "_NET_SUPPORTING_WM_CHECK").empty();
        x.xCloseDisplay (display);
        return found;
    }

    // What a window asked since the last call, but to come in front, as JUCE asks for it with a press.
    std::vector<Asked> hear (const juce::Component& window)
    {
        synchronise();
        std::vector<Asked> heard;
        XEvent event {};

        while (x.xCheckTypedWindowEvent (display, getXWindow (window), ClientMessage, &event) != 0)
        {
            auto* name = x.xGetAtomName (display, event.xclient.message_type);
            Asked asked { name, {} };
            x.xFree (name);
            std::copy (std::begin (event.xclient.data.l), std::end (event.xclient.data.l), asked.details.begin());

            if (asked.what != "_NET_ACTIVE_WINDOW")
                heard.push_back (std::move (asked));
        }

        return heard;
    }

    // Says that a window has these states now; and lays it out so, by which JUCE hears of them.
    void setStates (const juce::Component& window, const std::vector<const char*>& states)
    {
        setNames (getXWindow (window), "_NET_WM_STATE", states);
    }

    void place (const juce::Component& window, juce::Rectangle<int> bounds)
    {
        x.xMoveResizeWindow (display, getXWindow (window), bounds.getX(), bounds.getY(), (unsigned int) bounds.getWidth(),
                             (unsigned int) bounds.getHeight());
        x.xSync (display, 0);
    }

    long number (const char* name) { return (long) atom (name); }

    // A property of a window's that holds numbers.
    std::vector<unsigned long> getNumbers (const juce::Component& window, const char* property)
    {
        synchronise();
        return read (x, display, getXWindow (window), property);
    }

private:
    juce::X11Symbols& x;
    ::Display* display;
    ::Window root = 0;

    static ::Window getXWindow (const juce::Component& window)
    {
        REQUIRE (window.getPeer() != nullptr);
        return (::Window) window.getPeer()->getNativeHandle();
    }

    // Everything JUCE sent has reached the server, and what that brought is here.
    void synchronise()
    {
        x.xSync (juce::XWindowSystem::getInstance()->getDisplay(), 0);
        x.xSync (display, 0);
    }

    Atom atom (const char* name) { return x.xInternAtom (display, name, 0); }

    void setNames (::Window window, const char* property, const std::vector<const char*>& names)
    {
        std::vector<Atom> atoms;

        for (const auto* name : names)
            atoms.push_back (atom (name));

        x.xChangeProperty (display, window, atom (property), XA_ATOM, 32, PropModeReplace,
                           reinterpret_cast<const unsigned char*> (atoms.data()), (int) atoms.size());
        x.xSync (display, 0);
    }

    static std::vector<unsigned long> read (juce::X11Symbols& x, ::Display* display, ::Window window, const char* property)
    {
        Atom type = 0;
        int format = 0;
        unsigned long number = 0, left = 0;
        unsigned char* data = nullptr;
        x.xGetWindowProperty (display, window, x.xInternAtom (display, property, 0), 0, 1 << 20, 0, AnyPropertyType, &type, &format,
                              &number, &left, &data);
        std::vector<unsigned long> numbers;

        if (data != nullptr)
        {
            if (format == 32)
                numbers.assign (reinterpret_cast<unsigned long*> (data), reinterpret_cast<unsigned long*> (data) + number);

            x.xFree (data);
        }

        return numbers;
    }
};

const std::vector<const char*> everything { "_NET_WM_MOVERESIZE",           "_NET_WM_STATE",
                                            "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_MAXIMIZED_HORZ",
                                            "_NET_WM_STATE_FULLSCREEN",     "_GTK_SHOW_WINDOW_MENU" };

// What the window manager's message for a move or a resize says: the edge, counted from the top left corner on clockwise, or the move.
constexpr long topLeftEdge = 0, move = 8;

// Phazite's look as the app sets it, for the windows made while it lives.
struct Look
{
    explicit Look (bool drawsTitleBars = true)
    {
        lookAndFeel.setTitleBarsDrawn (drawsTitleBars);
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    }

    ~Look() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

    phazite::ui::LookAndFeel lookAndFeel;
};

// A window beside the main one, on the screen, 400 by 235 with its title bar, its frame aside.
class PopOut final : public phazite::ui::FramedWindow<juce::DocumentWindow>
{
public:
    explicit PopOut (bool shows = true)
        : FramedWindow ("Browser", juce::Colours::black, juce::DocumentWindow::allButtons)
    {
        setResizable (true, false);
        shown.setSize (400, 200);
        setContentNonOwned (&shown, true);
        setTopLeftPosition (200, 150);
        setVisible (shows);
        dispatchPendingMessages();
    }

    ~PopOut() override { clearContentComponent(); }

    juce::Point<int> getCaption() const { return { getWidth() / 2, phazite::ui::Shell::titleBarHeight / 2 }; }

    juce::Component shown;
};

bool isMouseDown()
{
    return juce::Desktop::getInstance().getMainMouseSource().isDragging() || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown();
}

// No screen, or one whose desktop has a window manager.
bool isNotRun()
{
    if (phazite::test::isScreenMissing())
        return true;

    if (! WindowManager::isThereAnother())
        return false;

    MESSAGE ("Not run: this desktop has a window manager of its own.");
    return true;
}
} // namespace

TEST_CASE ("Each of Phazite's windows has its icon on Linux, and one without the system's title bar says so in full")
{
    if (isNotRun())
        return;

    WindowManager manager ({});

    // As the X server keeps an icon: its width and height, then its pixels, whose topmost byte is how opaque each is.
    const auto hasIcon = [&manager] (const juce::Component& window)
    {
        const auto icon = manager.getNumbers (window, "_NET_WM_ICON");
        constexpr auto size = (size_t) phazite::ui::Shell::windowIconSize;
        return icon.size() == 2 + size * size && icon[0] == size && icon[1] == size
               && std::any_of (icon.begin() + 2, icon.end(), [] (unsigned long pixel) { return ((pixel >> 24) & 0xff) == 0xff; });
    };

    // Motif's hints: that they say which parts of a frame the window manager draws, and that it draws none. All five of them, or
    // some window managers (labwc's) read none, and drew their title bar above Phazite's.
    const auto wantsNoFrame = [&manager] (const juce::Component& window)
    {
        const auto hints = manager.getNumbers (window, "_MOTIF_WM_HINTS");
        constexpr unsigned long saysWhichParts = 2;
        return hints.size() == 5 && (hints[0] & saysWhichParts) != 0 && hints[2] == 0;
    };

    for (const auto drawsTitleBars : { true, false })
    {
        CAPTURE (drawsTitleBars);
        Look look (drawsTitleBars);
        PopOut window (false); // before it shows, or it would show with a title bar that then goes
        CHECK (window.isUsingNativeTitleBar() == ! drawsTitleBars);
        CHECK (hasIcon (window));
        CHECK (wantsNoFrame (window) == drawsTitleBars);

        // Its window made again, as JUCE makes one for another style.
        window.setResizable (false, false);
        CHECK (hasIcon (window));
        CHECK (wantsNoFrame (window) == drawsTitleBars);

        // A box that asks something, whatever the others wear: Phazite's, and one that JUCE makes itself, as a plug-in scan's.
        const auto question = look.lookAndFeel.createAlertWindowForOptions (
            juce::MessageBoxOptions().withTitle ("Save changes?").withMessage ("Save the changes first?").withButton ("Save", 1));
        juce::AlertWindow scan ("Select folders to scan...", {}, juce::MessageBoxIconType::NoIcon);
        scan.addButton ("Scan", 1);

        for (const auto* box : { question.get(), &scan })
        {
            CHECK (hasIcon (*box));
            CHECK (wantsNoFrame (*box));
        }
    }
}

TEST_CASE ("The window manager moves a window dragged by the title bar Phazite draws, and JUCE's mouse is let go of")
{
    if (isNotRun())
        return;

    WindowManager manager (everything);
    Look look;
    PopOut window;
    manager.hear (window);
    phazite::test::Mouse mouse (window);
    const auto start = window.getCaption();

    // A press, and a click's little way, move nothing.
    mouse.press (start);
    mouse.dragTo (start.translated (2, 1));
    CHECK (manager.hear (window).empty());

    // Further, the window manager has it, and the mouse: JUCE, which hears nothing of the button from then on, lets go of it.
    mouse.dragTo (start.translated (6, 0));
    const auto asked = manager.hear (window);
    REQUIRE (asked.size() == 1);
    CHECK (asked[0].what == "_NET_WM_MOVERESIZE");
    CHECK (asked[0].details[2] == move);
    dispatchPendingMessages();
    CHECK_FALSE (isMouseDown());
    CHECK (window.getPosition() == juce::Point<int> (200, 150)); // it is the window manager that moves it
    mouse.release();
    mouse.pause();

    // Nothing of what the window shows, nor its buttons, moves it.
    for (const auto& from :
         { juce::Point<int> (window.getWidth() / 2, titleBarHeight + 50), window.getCloseButton()->getBounds().getCentre() })
    {
        mouse.press (from);
        mouse.dragTo (from.translated (20, 0));
        mouse.dragTo (from.translated (200, 60));
        CHECK (manager.hear (window).empty());
        mouse.release();
        mouse.pause();
    }
}

TEST_CASE ("The mouse is let go of where the pointer is, at another interface size too")
{
    // JUCE took it to be over another part of the window, and showed that part's hint, until the mouse moved.
    if (isNotRun())
        return;

    struct InterfaceSize
    {
        InterfaceSize() { juce::Desktop::getInstance().setGlobalScaleFactor (1.5f); }
        ~InterfaceSize() { juce::Desktop::getInstance().setGlobalScaleFactor (1.0f); }
    };

    struct Release final : public juce::MouseListener
    {
        void mouseUp (const juce::MouseEvent& e) override { where = e.getScreenPosition(); }
        std::optional<juce::Point<int>> where;
    };

    const InterfaceSize larger;
    WindowManager manager (everything);
    Look look;
    PopOut window;
    Release release;
    window.addMouseListener (&release, true);
    phazite::test::Mouse mouse (window);
    const auto start = window.getCaption();
    mouse.press (start);
    mouse.dragTo (start.translated (10, 0));
    CHECK_FALSE (release.where.has_value());
    dispatchPendingMessages();
    REQUIRE (release.where.has_value());
    CHECK (release.where->getDistanceFrom (juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt()) <= 1);
    mouse.release();
    window.removeMouseListener (&release);
}

TEST_CASE ("Where no window manager moves windows, a window dragged by its title bar moves itself, and by its edge resizes itself")
{
    if (isNotRun())
        return;

    WindowManager manager ({});
    Look look;
    PopOut window;
    manager.hear (window);
    phazite::test::Mouse mouse (window);
    const auto start = window.getCaption();
    mouse.press (start);
    mouse.dragTo (start.translated (30, 20));

    // To the screen's own pointer, by which JUCE moves a window: where that is isn't the test's to say, as others run on this screen.
    const auto onScreen = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    CHECK (window.getX() == onScreen.x - start.x);
    mouse.release();
    mouse.pause();
    CHECK (manager.hear (window).empty());

    // An edge resizes it, for as long as the button is down.
    const auto width = window.getWidth();
    const juce::Point<int> edge (width - 2, titleBarHeight + 50);
    mouse.press (edge);
    dispatchPendingMessages();
    mouse.dragTo (edge.translated (30, 0));
    dispatchPendingMessages();
    CHECK (window.getWidth() == width + 30);
    mouse.dragTo (edge.translated (50, 0));
    CHECK (window.getWidth() == width + 50);
    mouse.release();
    mouse.pause();

    // Nor maximizes: JUCE does.
    window.maximiseButtonPressed();
    CHECK (window.isFullScreen());
}

TEST_CASE ("A double click on the title bar, and its button, have the window manager maximize the window, or put it back")
{
    if (isNotRun())
        return;

    WindowManager manager (everything);
    Look look;
    PopOut window;
    manager.hear (window);
    phazite::test::Mouse mouse (window);

    const auto isAsked = [&manager, &window] (bool toMaximise)
    {
        const auto asked = manager.hear (window);
        return asked.size() == 1 && asked[0].what == "_NET_WM_STATE" && asked[0].details[0] == (toMaximise ? 1 : 0)
               && asked[0].details[1] == manager.number ("_NET_WM_STATE_MAXIMIZED_HORZ")
               && asked[0].details[2] == manager.number ("_NET_WM_STATE_MAXIMIZED_VERT");
    };

    mouse.doubleClick (window.getCaption());
    CHECK (isAsked (true));
    window.maximiseButtonPressed();
    CHECK (isAsked (true));

    // Done, at the screen's edges, which its content reaches: it goes back.
    manager.setStates (window, { "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_MAXIMIZED_VERT" });
    manager.place (window, { 0, 0, 900, 700 });
    REQUIRE (dispatchMessagesUntil ([&window] { return window.isFullScreen(); }));
    CHECK (window.shown.getBounds() == juce::Rectangle<int> (0, titleBarHeight, 900, 700 - titleBarHeight));
    mouse.doubleClick (window.getCaption());
    CHECK (isAsked (false));
}

TEST_CASE ("A right click on the title bar asks for the window's menu, where the window manager shows one")
{
    if (isNotRun())
        return;

    Look look;
    PopOut window;
    phazite::test::Mouse mouse (window);
    const juce::ModifierKeys rightButton (juce::ModifierKeys::rightButtonModifier);

    {
        WindowManager manager (everything);
        manager.hear (window);
        mouse.click (window.getCaption(), rightButton);
        const auto asked = manager.hear (window);
        REQUIRE (asked.size() == 1);
        CHECK (asked[0].what == "_GTK_SHOW_WINDOW_MENU");
        dispatchPendingMessages();
        CHECK_FALSE (isMouseDown());
    }

    WindowManager without ({ "_NET_WM_MOVERESIZE" });
    mouse.click (window.getCaption(), rightButton);
    CHECK (without.hear (window).empty());
}

TEST_CASE ("A window under a dialog is still moved, resized and maximized by its frame, and its buttons wait")
{
    if (isNotRun())
        return;

    WindowManager manager (everything);
    Look look;
    PopOut window;
    juce::Component dialog;
    dialog.setBounds (300, 200, 100, 100);
    dialog.addToDesktop (0);
    dialog.setVisible (true);
    dialog.enterModalState (false);
    dispatchPendingMessages();
    REQUIRE (window.isCurrentlyBlockedByAnotherModalComponent());
    manager.hear (window);
    phazite::test::Mouse mouse (window);

    // JUCE gives the window nothing of the mouse but the press, so the window manager has it at once.
    const auto press = [&] (juce::Point<int> where)
    {
        mouse.press (where);
        dispatchPendingMessages();
        CHECK_FALSE (isMouseDown());
        mouse.release();
        mouse.pause();
        return manager.hear (window);
    };

    const auto moved = press (window.getCaption());
    REQUIRE (moved.size() == 1);
    CHECK (moved[0].what == "_NET_WM_MOVERESIZE");
    CHECK (moved[0].details[2] == move);

    const auto resized = press ({ 1, 1 });
    REQUIRE (resized.size() == 1);
    CHECK (resized[0].what == "_NET_WM_MOVERESIZE");
    CHECK (resized[0].details[2] == topLeftEdge);

    // The first press of a double click moves it, by nothing, and the second maximizes it.
    mouse.doubleClick (window.getCaption());
    const auto maximised = manager.hear (window);
    REQUIRE (maximised.size() == 2);
    CHECK (maximised[0].what == "_NET_WM_MOVERESIZE");
    CHECK (maximised[1].what == "_NET_WM_STATE");
    CHECK (maximised[1].details[0] == 1);

    for (const auto* button : { window.getMinimiseButton(), window.getMaximiseButton(), window.getCloseButton() })
    {
        REQUIRE (button != nullptr);
        mouse.click (button->getBounds().getCentre());
        CHECK (manager.hear (window).empty());
        CHECK (window.isVisible());
        CHECK_FALSE (window.isMinimised());
    }

    dialog.exitModalState();
}

TEST_CASE ("A window with the system's title bar asks the window manager for nothing with the mouse")
{
    if (isNotRun())
        return;

    WindowManager manager (everything);
    Look look (false);
    PopOut window;
    REQUIRE (window.isUsingNativeTitleBar());
    manager.hear (window);
    phazite::test::Mouse mouse (window);
    const juce::Point<int> where (window.getWidth() / 2, titleBarHeight / 2);

    mouse.press (where);
    mouse.dragTo (where.translated (40, 0));
    mouse.release();
    mouse.pause();
    mouse.doubleClick (where);
    mouse.click (where, juce::ModifierKeys::rightButtonModifier);
    CHECK (manager.hear (window).empty());
}

TEST_CASE ("The window manager lays a window over the whole screen, and what it says of it holds")
{
    if (isNotRun())
        return;

    juce::DocumentWindow window ("Phazite", juce::Colours::black, juce::DocumentWindow::allButtons);
    phazite::ui::LinuxWindow onLinux (window);
    window.setBounds (200, 150, 400, 300);
    window.setVisible (true);
    dispatchPendingMessages();

    {
        // One that can't: JUCE's own way is left to whoever asked.
        WindowManager without ({ "_NET_WM_STATE_MAXIMIZED_VERT" });
        without.hear (window);
        CHECK_FALSE (onLinux.setFillingScreen (true));
        CHECK_FALSE (onLinux.isFillingScreen());
        CHECK (without.hear (window).empty());
    }

    WindowManager manager (everything);
    manager.hear (window);

    const auto isAsked = [&] (bool toFill)
    {
        const auto asked = manager.hear (window);
        return asked.size() == 1 && asked[0].what == "_NET_WM_STATE" && asked[0].details[0] == (toFill ? 1 : 0)
               && asked[0].details[1] == manager.number ("_NET_WM_STATE_FULLSCREEN") && asked[0].details[2] == 0;
    };

    // Asked for, it counts as done, before the window manager has done it, and after.
    CHECK (onLinux.setFillingScreen (true));
    CHECK (isAsked (true));
    CHECK (onLinux.isFillingScreen());
    manager.setStates (window, { "_NET_WM_STATE_FULLSCREEN", "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_MAXIMIZED_HORZ" });
    CHECK (onLinux.isFillingScreen());

    // Put back by the window manager's own key, and filled by it again.
    manager.setStates (window, { "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_MAXIMIZED_HORZ" });
    CHECK_FALSE (onLinux.isFillingScreen());
    manager.setStates (window, { "_NET_WM_STATE_FULLSCREEN" });
    CHECK (onLinux.isFillingScreen());

    CHECK (onLinux.setFillingScreen (false));
    CHECK (isAsked (false));
    CHECK_FALSE (onLinux.isFillingScreen());
    manager.setStates (window, {});
    CHECK_FALSE (onLinux.isFillingScreen());
}

TEST_CASE ("A window that the window manager doesn't lay over the screen, though it says it can, is soon laid out as it is")
{
    // Or the main window would have no title bar buttons until F11 was pressed again.
    if (isNotRun())
        return;

    struct Counted final : public juce::DocumentWindow
    {
        using DocumentWindow::DocumentWindow;

        void resized() override
        {
            juce::DocumentWindow::resized();
            ++layouts;
        }

        int layouts = 0;
    };

    const WindowManager manager (everything);
    Counted window ("Phazite", juce::Colours::black, juce::DocumentWindow::allButtons);
    phazite::ui::LinuxWindow onLinux (window);
    window.setBounds (200, 150, 400, 300);
    window.setVisible (true);
    dispatchPendingMessages();
    REQUIRE (onLinux.setFillingScreen (true));
    CHECK (onLinux.isFillingScreen());
    const auto before = window.layouts;
    CHECK (dispatchMessagesUntil ([&onLinux] { return ! onLinux.isFillingScreen(); }));
    CHECK (window.layouts == before + 1);
}
#endif
