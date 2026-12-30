// SPDX-License-Identifier: AGPL-3.0-or-later
// A key held down on Linux (ui/input/HeldKeys.h): what hears the keys asks the X server to tell of a release only once the key
// is let go. What a held key then runs and plays is in ShortcutTests.cpp and ComputerKeyboardTests.cpp.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1 // JUCE's own window system, whose display is asked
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
#include "ui/input/KeyDispatcher.h"

#if JUCE_LINUX || JUCE_BSD
TEST_CASE ("The X server tells a program with shortcuts of a held key's release once, as the key is let go")
{
    auto* const display = juce::XWindowSystem::getInstance()->getDisplay();

    if (display == nullptr)
    {
        MESSAGE ("Skipped: there is no X server.");
        return;
    }

    juce::DynamicLibrary library { "libX11.so.6" };
    auto* const set = reinterpret_cast<decltype (&::XkbSetDetectableAutoRepeat)> (library.getFunction ("XkbSetDetectableAutoRepeat"));
    auto* const get = reinterpret_cast<decltype (&::XkbGetDetectableAutoRepeat)> (library.getFunction ("XkbGetDetectableAutoRepeat"));
    REQUIRE ((set != nullptr && get != nullptr));

    // As it is until a program asks: a release and a press at each repeat.
    int isSupported = 0;
    set (display, 0, &isSupported);
    REQUIRE (isSupported != 0);
    REQUIRE (get (display, nullptr) == 0);

    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    const phazite::ui::KeyDispatcher keys { commands, phazite::ui::getUsLayout() };
    CHECK (get (display, nullptr) != 0);
}
#endif
