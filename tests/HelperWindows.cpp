// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HelperWindows.h"
#include "TestBasics.h"

#include <optional>
#include <vector>

// Last, so that their macros can't change the headers above.
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#elif JUCE_LINUX
// As juce_gui_basics.h includes them (JUCE_GUI_BASICS_INCLUDE_XHEADERS).
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wvariadic-macros")
 #include <X11/Xatom.h>
 #include <X11/Xlib.h>
 #include <X11/keysym.h>
JUCE_END_IGNORE_WARNINGS_GCC_LIKE

 #include <dlfcn.h>
 #include <unistd.h>
#endif

namespace phazite::test
{
#if JUCE_WINDOWS
void ignoreXErrors()
{
}

void makeWindowStateNames()
{
}

bool hasScreen()
{
    return true;
}

SystemWindow findHelperWindow (const juce::Component& windowOnDesktop)
{
    HWND found = nullptr;

    if (auto* peer = windowOnDesktop.getPeer())
        EnumChildWindows (
            static_cast<HWND> (peer->getNativeHandle()),
            [] (HWND child, LPARAM result) -> BOOL
            {
                DWORD process = 0;
                GetWindowThreadProcessId (child, &process);

                if (process == GetCurrentProcessId())
                    return TRUE;

                *reinterpret_cast<HWND*> (result) = child;
                return FALSE;
            },
            reinterpret_cast<LPARAM> (&found));

    return found;
}

SystemWindow getWindowAround (SystemWindow window)
{
    return GetParent (static_cast<HWND> (window));
}

bool isWindowThere (SystemWindow window)
{
    return IsWindow (static_cast<HWND> (window)) != FALSE;
}

bool isWindowSeen (SystemWindow window)
{
    return IsWindowVisible (static_cast<HWND> (window)) != FALSE;
}

juce::Point<int> getWindowSize (SystemWindow window)
{
    RECT area {};
    return GetClientRect (static_cast<HWND> (window), &area) ? juce::Point<int> { (int) area.right, (int) area.bottom }
                                                             : juce::Point<int>();
}

void pressSpaceIn (SystemWindow window)
{
    PostMessageW (static_cast<HWND> (window), WM_KEYDOWN, VK_SPACE, 0);
}

#elif JUCE_LINUX
namespace
{
    // A display of the tests' own (libX11 loaded at run time, as JUCE and the app's sockets load it): opened once and never
    // closed, as the app's (JUCE workaround W53, docs/juce-workarounds.md). What is asked of a window that has gone is
    // answered with an error, which is an answer here (ignoreXErrors()).
    struct XServer
    {
        XServer()
        {
            if (const auto open = get<decltype (&::XOpenDisplay)> ("XOpenDisplay"))
                display = open (nullptr);
        }

        template <typename Function>
        Function get (const char* name) const
        {
            return library != nullptr ? reinterpret_cast<Function> (dlsym (library, name)) : nullptr;
        }

        void* const library = dlopen ("libX11.so.6", RTLD_LOCAL | RTLD_NOW);
        ::Display* display = nullptr;

        decltype (&::XFree) freeData = get<decltype (&::XFree)> ("XFree");
        decltype (&::XGetWindowAttributes) getAttributes = get<decltype (&::XGetWindowAttributes)> ("XGetWindowAttributes");
        decltype (&::XGetWindowProperty) getProperty = get<decltype (&::XGetWindowProperty)> ("XGetWindowProperty");
        decltype (&::XInternAtom) internAtom = get<decltype (&::XInternAtom)> ("XInternAtom");
        decltype (&::XKeysymToKeycode) toKeycode = get<decltype (&::XKeysymToKeycode)> ("XKeysymToKeycode");
        decltype (&::XQueryTree) queryTree = get<decltype (&::XQueryTree)> ("XQueryTree");
        decltype (&::XSendEvent) sendEvent = get<decltype (&::XSendEvent)> ("XSendEvent");
        decltype (&::XSync) sync = get<decltype (&::XSync)> ("XSync");
        decltype (&::XDefaultRootWindow) getRoot = get<decltype (&::XDefaultRootWindow)> ("XDefaultRootWindow");
    };

    XServer& getServer()
    {
        static auto* const server = new XServer();
        return *server;
    }

    ::Window toXWindow (SystemWindow window)
    {
        return (::Window) (juce::pointer_sized_uint) window;
    }

    SystemWindow fromXWindow (::Window window)
    {
        return (SystemWindow) (juce::pointer_sized_uint) window;
    }

    // The process that says it made a window (JUCE's windows say so), or 0.
    unsigned long getProcessOf (::Window window)
    {
        auto& x = getServer();
        ::Atom type = 0;
        int format = 0;
        unsigned long count = 0, left = 0, process = 0;
        unsigned char* data = nullptr;

        if (x.getProperty (x.display, window, x.internAtom (x.display, "_NET_WM_PID", False), 0, 1, False, XA_CARDINAL, &type, &format,
                           &count, &left, &data)
                == Success
            && type == XA_CARDINAL && format == 32 && count == 1)
            process = *reinterpret_cast<const unsigned long*> (data);

        if (data != nullptr)
            x.freeData (data);

        return process;
    }

    // The windows in a window, and the one it is in; false for one that isn't there.
    bool lookIn (::Window window, ::Window& around, std::vector<::Window>& inside)
    {
        auto& x = getServer();
        ::Window root = 0;
        ::Window* children = nullptr;
        unsigned int count = 0;

        if (x.queryTree (x.display, window, &root, &around, &children, &count) == 0)
            return false;

        inside.assign (children, children + count);

        if (children != nullptr)
            x.freeData (children);

        return true;
    }

    ::Window findInside (::Window window)
    {
        ::Window around = 0;
        std::vector<::Window> inside;
        lookIn (window, around, inside);

        for (const auto child : inside)
        {
            if (const auto process = getProcessOf (child); process != 0 && process != (unsigned long) getpid())
                return child;

            if (const auto found = findInside (child); found != 0)
                return found;
        }

        return 0;
    }

    std::optional<::XWindowAttributes> getAttributes (SystemWindow window)
    {
        auto& x = getServer();

        if (x.display == nullptr || window == nullptr)
            return {};

        ::XWindowAttributes attributes {};
        return x.getAttributes (x.display, toXWindow (window), &attributes) != 0 ? std::optional (attributes) : std::nullopt;
    }
} // namespace

void ignoreXErrors()
{
    // Of the library JUCE loads too, whose one handler is the program's.
    if (auto* const library = dlopen ("libX11.so.6", RTLD_LOCAL | RTLD_NOW))
        if (const auto set = reinterpret_cast<decltype (&::XSetErrorHandler)> (dlsym (library, "XSetErrorHandler")))
            set ([] (::Display*, ::XErrorEvent*) { return 0; });
}

void makeWindowStateNames()
{
    if (auto& x = getServer(); x.display != nullptr)
        for (const auto* name : { "_NET_WM_STATE", "_NET_WM_STATE_HIDDEN", "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_MAXIMIZED_VERT" })
            x.internAtom (x.display, name, False);
}

bool hasScreen()
{
    return getServer().display != nullptr;
}

SystemWindow findHelperWindow (const juce::Component& windowOnDesktop)
{
    auto* peer = windowOnDesktop.getPeer();

    if (peer == nullptr || getServer().display == nullptr)
        return nullptr;

    return fromXWindow (findInside (toXWindow (peer->getNativeHandle())));
}

SystemWindow getWindowAround (SystemWindow window)
{
    ::Window around = 0;
    std::vector<::Window> inside;
    return lookIn (toXWindow (window), around, inside) ? fromXWindow (around) : nullptr;
}

bool isWindowThere (SystemWindow window)
{
    return getAttributes (window).has_value();
}

bool isWindowSeen (SystemWindow window)
{
    const auto attributes = getAttributes (window);
    return attributes.has_value() && attributes->map_state == IsViewable;
}

juce::Point<int> getWindowSize (SystemWindow window)
{
    const auto attributes = getAttributes (window);
    return attributes.has_value() ? juce::Point<int> { attributes->width, attributes->height } : juce::Point<int>();
}

void pressSpaceIn (SystemWindow window)
{
    auto& x = getServer();
    ::XEvent event {};
    event.xkey.type = KeyPress;
    event.xkey.display = x.display;
    event.xkey.window = toXWindow (window);
    event.xkey.root = x.getRoot (x.display);
    event.xkey.time = CurrentTime;
    event.xkey.same_screen = True;
    event.xkey.keycode = x.toKeycode (x.display, XK_space);
    x.sendEvent (x.display, toXWindow (window), True, KeyPressMask, &event);
    event.xkey.type = KeyRelease;
    x.sendEvent (x.display, toXWindow (window), True, KeyReleaseMask, &event);
    x.sync (x.display, False);
}

#else // the tests can't look at another process's window there yet
void ignoreXErrors()
{
}

void makeWindowStateNames()
{
}

bool hasScreen()
{
    return false;
}

SystemWindow findHelperWindow (const juce::Component&)
{
    return nullptr;
}

SystemWindow getWindowAround (SystemWindow)
{
    return nullptr;
}

bool isWindowThere (SystemWindow)
{
    return false;
}

bool isWindowSeen (SystemWindow)
{
    return false;
}

juce::Point<int> getWindowSize (SystemWindow)
{
    return {};
}

void pressSpaceIn (SystemWindow)
{
}
#endif

bool isScreenMissing()
{
    if (hasScreen())
        return false;

    MESSAGE ("Not run: there is no screen to show a window on (on Linux, xvfb-run gives the tests one).");
    return true;
}
} // namespace phazite::test
