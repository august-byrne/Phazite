// SPDX-License-Identifier: AGPL-3.0-or-later
// JUCE's own window system on Linux, for what its windows don't pass on, before any other include of JUCE's header.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#include <juce_gui_basics/juce_gui_basics.h>

#include "LinuxWindow.h"
#include "ui/theme/WindowHints.h"

#include <algorithm>
#include <array>
#include <optional>

namespace phazite::ui
{
#if JUCE_LINUX || JUCE_BSD
namespace
{
    using ControlKind = juce::Component::WindowControlKind;
    using Zone = juce::ResizableBorderComponent::Zone;

    // How far the pointer goes, in pixels, before a press on the caption moves the window: less is a click's, or a double click's.
    constexpr int dragStartsAfter = 4;

    // How long a window manager has to do what it was asked, in milliseconds: each tried took a few.
    constexpr int doneWithin = 2000;

    // A window's own in the X server; None for one that isn't on the desktop, or has none (a test's).
    ::Window getXWindow (const juce::Component& component)
    {
        auto* peer = component.getPeer();
        return peer != nullptr && &peer->getComponent() == &component ? (::Window) peer->getNativeHandle() : None;
    }

    // Whether a property of a window that lists names, as its state does, has one of them.
    bool lists (::Window window, const char* property, const char* name)
    {
        namespace x = juce::XWindowSystemUtilities;
        auto* display = juce::XWindowSystem::getInstance()->getDisplay();
        const x::ScopedXLock lock;
        const auto atom = x::Atoms::getIfExists (display, property), wanted = x::Atoms::getIfExists (display, name);

        if (atom == None || wanted == None)
            return false;

        const x::GetXProperty list (display, window, atom, 0, 4096, false, XA_ATOM);

        if (! list.success || list.actualType != XA_ATOM || list.actualFormat != 32)
            return false;

        const auto* first = juce::unalignedPointerCast<const Atom*> (list.data);
        return std::find (first, first + list.numItems, wanted) != first + list.numItems;
    }

    // Whether the window manager says it does something: asked each time, as another can take its place.
    bool doesWindowManager (const char* something)
    {
        auto* display = juce::XWindowSystem::getInstance()->getDisplay();
        const auto* symbols = juce::X11Symbols::getInstance();
        return display != nullptr && lists (symbols->xRootWindow (display, symbols->xDefaultScreen (display)), "_NET_SUPPORTED", something);
    }

    // Asks the window manager for something with a window, as a message to the screen's root window.
    void askWindowManager (::Window window, const char* something, const std::array<long, 4>& details)
    {
        auto* display = juce::XWindowSystem::getInstance()->getDisplay();
        const auto* symbols = juce::X11Symbols::getInstance();
        const juce::XWindowSystemUtilities::ScopedXLock lock;

        XEvent event {};
        event.xclient.type = ClientMessage;
        event.xclient.window = window;
        event.xclient.message_type = juce::XWindowSystemUtilities::Atoms::getCreating (display, something);
        event.xclient.format = 32;
        std::copy (details.begin(), details.end(), event.xclient.data.l);
        symbols->xSendEvent (display, symbols->xRootWindow (display, symbols->xDefaultScreen (display)), False,
                             SubstructureRedirectMask | SubstructureNotifyMask, &event);
    }

    // A window's menu where the pointer is, as GTK's windows ask for it.
    void showWindowMenu (::Window window)
    {
        const auto pointer = juce::XWindowSystem::getInstance()->getCurrentMousePosition();

        {
            const juce::XWindowSystemUtilities::ScopedXLock lock;
            juce::X11Symbols::getInstance()->xUngrabPointer (juce::XWindowSystem::getInstance()->getDisplay(),
                                                             CurrentTime); // the press grabbed it, and the menu needs it
        }

        askWindowManager (window, "_GTK_SHOW_WINDOW_MENU", { 0, (long) pointer.x, (long) pointer.y, 0 });
    }

    // Tells JUCE that the mouse button is up, once what goes on now is over: the window manager has the mouse, and JUCE hears nothing
    // of its release, so it would take the next press for part of this one. JUCE workaround W109 (docs/juce-workarounds.md).
    void letGoOfMouse (juce::Component& window)
    {
        juce::MessageManager::callAsync (
            [safeWindow = juce::Component::SafePointer<juce::Component> (&window)]
            {
                auto* peer = safeWindow != nullptr ? safeWindow->getPeer() : nullptr;

                if (peer == nullptr)
                    return;

                using Source = juce::MouseInputSource;
                juce::ModifierKeys::currentModifiers = juce::ModifierKeys::currentModifiers.withoutMouseButtons();
                peer->handleMouseEvent (Source::InputSourceType::mouse, // where the pointer is, as a window has it: at no interface size
                                        peer->globalToLocal (juce::Desktop::getInstance().getMainMouseSource().getRawScreenPosition()),
                                        juce::ModifierKeys::currentModifiers, Source::defaultPressure, Source::defaultOrientation,
                                        juce::Time::currentTimeMillis());
            });
    }
} // namespace

//==============================================================================
// It hears the mouse as the desktop does, everywhere: what a dialog over the window holds up comes to nothing else.
struct LinuxWindow::Implementation final : private juce::MouseListener,
                                           private juce::ComponentListener,
                                           private juce::Timer
{
    explicit Implementation (juce::DocumentWindow& w)
        : window (w)
    {
        window.addComponentListener (this);
        juce::Desktop::getInstance().addGlobalMouseListener (this);
        giveWindowHints (window);
    }

    ~Implementation() override
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
        window.removeComponentListener (this);
    }

    bool setMaximised (bool shouldBe)
    {
        const auto xWindow = getXWindow (window);

        if (xWindow == None || window.isUsingNativeTitleBar() || ! doesWindowManager ("_NET_WM_STATE_MAXIMIZED_VERT"))
            return false;

        window.getPeer()->setMinimised (false); // shown first, as JUCE does: what isn't has no window manager yet
        juce::XWindowSystem::getInstance()->setMaximised (xWindow, shouldBe);
        return true;
    }

    bool setFillingScreen (bool shouldBe)
    {
        const auto xWindow = getXWindow (window);

        if (xWindow == None || ! doesWindowManager (fullScreen))
            return false;

        auto* display = juce::XWindowSystem::getInstance()->getDisplay();
        const auto state = (long) juce::XWindowSystemUtilities::Atoms::getCreating (display, fullScreen);
        askWindowManager (xWindow, "_NET_WM_STATE", { shouldBe ? 1 : 0, state, 0, 1 }); // 1: by the program itself
        fillingScreenAsked = shouldBe;
        startTimer (doneWithin);
        return true;
    }

    bool isFillingScreen()
    {
        const auto xWindow = getXWindow (window);
        const auto isFilling = xWindow != None && lists (xWindow, "_NET_WM_STATE", fullScreen);

        if (fillingScreenAsked == isFilling)
            fillingScreenAsked.reset(); // done: from now on the window manager's word, whose own keys and menu change it too

        return fillingScreenAsked.value_or (isFilling);
    }

private:
    static constexpr const char* fullScreen = "_NET_WM_STATE_FULLSCREEN";
    static constexpr const char* movesWindows = "_NET_WM_MOVERESIZE"; // and resizes them

    juce::DocumentWindow& window;
    juce::ComponentDragger dragger;
    bool captionPressed = false, movesItself = false;
    std::optional<bool> fillingScreenAsked; // of the window manager, until it has done it, or hasn't in time

    void componentParentHierarchyChanged (juce::Component&) override { giveWindowHints (window); } // made on the desktop anew

    // The window manager has had its time: a window that it didn't fill the screen with is laid out as it is.
    void timerCallback() override
    {
        stopTimer();
        isFillingScreen(); // which forgets what was asked, if it was done

        if (fillingScreenAsked.has_value())
        {
            fillingScreenAsked.reset();
            window.resized();
        }
    }

    bool isOnCaption (const juce::MouseEvent& e) const
    {
        return ! window.isUsingNativeTitleBar() && e.eventComponent->getTopLevelComponent() == &window
               && window.findControlAtPoint (e.getEventRelativeTo (&window).position) == ControlKind::caption;
    }

    // A double click's second press or release; of a third click's it is neither, as on Windows.
    static bool isDoubleClick (const juce::MouseEvent& e) { return e.getNumberOfClicks() % 2 == 0; }

    void toggleMaximised()
    {
        if ((window.getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasMaximiseButton) != 0)
            window.windowControlClickedMaximise();
    }

    // Moves the window, or resizes it from an edge (Zone), with the pointer from where it is now, until the button is let go.
    void handOver (Zone zone)
    {
        // Of JUCE's window system, as its window does it for one that resizes alone.
        juce::XWindowSystem::getInstance()->startHostManagedResize (getXWindow (window), zone);
        letGoOfMouse (window);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        captionPressed = false;

        if (window.isUsingNativeTitleBar() || getXWindow (window) == None || e.eventComponent->getTopLevelComponent() != &window)
            return;

        const auto isBlocked = e.eventComponent->isCurrentlyBlockedByAnotherModalComponent(); // JUCE gives it no more of the mouse

        if (auto* edges = dynamic_cast<juce::ResizableBorderComponent*> (e.eventComponent))
        {
            if (! doesWindowManager (movesWindows))
                return; // the edge resizes the window itself, as far as it gets the mouse

            if (isBlocked)
                handOver (Zone::fromPositionOnBorder (edges->getLocalBounds(), edges->getBorderThickness(), e.getPosition()));
            else
                letGoOfMouse (window); // it handed the mouse over itself
        }
        else if (isOnCaption (e))
        {
            if (e.mods.isPopupMenu())
            {
                if (doesWindowManager ("_GTK_SHOW_WINDOW_MENU"))
                {
                    showWindowMenu (getXWindow (window));
                    letGoOfMouse (window);
                }
            }
            else if (e.mods.isLeftButtonDown())
            {
                movesItself = ! doesWindowManager (movesWindows);

                if (movesItself)
                    dragger.startDraggingComponent (&window, e.getEventRelativeTo (&window));

                if (isBlocked && isDoubleClick (e))
                    toggleMaximised();
                else if (isBlocked && ! movesItself)
                    handOver ({});
                else
                    captionPressed = true;
            }
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! captionPressed || e.getDistanceFromDragStart() < dragStartsAfter)
            return;

        if (movesItself)
        {
            dragger.dragComponent (&window, e.getEventRelativeTo (&window), window.getConstrainer());
            return;
        }

        captionPressed = false;
        handOver ({});
    }

    void mouseUp (const juce::MouseEvent&) override { captionPressed = false; }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (isDoubleClick (e) && ! e.mods.isPopupMenu() && isOnCaption (e))
            toggleMaximised();
    }
};

LinuxWindow::LinuxWindow (juce::DocumentWindow& window)
    : implementation (std::make_unique<Implementation> (window))
{
}

LinuxWindow::~LinuxWindow() = default;

bool LinuxWindow::setMaximised (bool shouldBe)
{
    return implementation->setMaximised (shouldBe);
}

bool LinuxWindow::setFillingScreen (bool shouldBe)
{
    return implementation->setFillingScreen (shouldBe);
}

bool LinuxWindow::isFillingScreen() const
{
    return implementation->isFillingScreen();
}
#else
struct LinuxWindow::Implementation
{
};

LinuxWindow::LinuxWindow (juce::DocumentWindow&)
{
}
LinuxWindow::~LinuxWindow() = default;

bool LinuxWindow::setMaximised (bool)
{
    return false;
}

bool LinuxWindow::setFillingScreen (bool)
{
    return false;
}

bool LinuxWindow::isFillingScreen() const
{
    return false;
}
#endif
} // namespace phazite::ui
