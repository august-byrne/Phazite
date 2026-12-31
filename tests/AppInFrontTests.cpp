// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether the user is at Phazite, rather than at another program (ui/input/AppInFront.h), on Linux with a real X server, where a
// second connection to it is the other program.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1 // JUCE's own window system, through which the other program asks the server too
#include <juce_gui_basics/juce_gui_basics.h>

// Macros of the X headers that would change the headers below.
#undef Always
#undef Bool
#undef False
#undef None
#undef Status
#undef Success
#undef True

#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "ui/input/AppInFront.h"

#if JUCE_LINUX || JUCE_BSD
namespace
{
using phazite::test::dispatchMessagesUntil;

class AnotherProgram
{
public:
    AnotherProgram()
        : x (*juce::X11Symbols::getInstance()),
          display (x.xOpenDisplay (nullptr))
    {
        REQUIRE (display != nullptr);
        window = x.xCreateWindow (display, x.xDefaultRootWindow (display), 300, 10, 100, 100, 0, CopyFromParent, InputOutput, nullptr, 0,
                                  nullptr);
        x.xMapWindow (display, window);
        x.xSync (display, 0);
    }

    ~AnotherProgram() { x.xCloseDisplay (display); }

    void takeKeyboard()
    {
        x.xSetInputFocus (display, window, RevertToParent, CurrentTime);
        x.xSync (display, 0);
    }

private:
    juce::X11Symbols& x;
    ::Display* display;
    ::Window window = 0;
};

// A window of Phazite's, which has the keyboard, and has heard so.
struct OwnWindow : juce::Component
{
    OwnWindow()
    {
        setWantsKeyboardFocus (true);
        setBounds (10, 10, 100, 100);
        addToDesktop (0);
        setVisible (true);
        takeKeyboard();
    }

    void takeKeyboard()
    {
        REQUIRE (dispatchMessagesUntil (
            [this]
            {
                getPeer()->grabFocus();
                return getPeer()->isFocused() && juce::Process::isForegroundProcess();
            }));
    }
};
} // namespace

TEST_CASE ("Phazite is in front while the X server says so, also where a window of its own closed as another program took over")
{
    if (juce::XWindowSystem::getInstance()->getDisplay() == nullptr)
    {
        MESSAGE ("Skipped: there is no X server.");
        return;
    }

    CHECK_FALSE (phazite::ui::isAppInFront()); // it has no window

    AnotherProgram another;
    OwnWindow window;
    CHECK (phazite::ui::isAppInFront());

    {
        const OwnWindow dialog;
        CHECK (phazite::ui::isAppInFront());
        another.takeKeyboard();
    }

    CHECK_FALSE (phazite::ui::isAppInFront());

    // Back in Phazite, and away again.
    window.takeKeyboard();
    CHECK (phazite::ui::isAppInFront());
    another.takeKeyboard();
    CHECK_FALSE (phazite::ui::isAppInFront());
}
#endif
