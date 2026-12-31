// SPDX-License-Identifier: AGPL-3.0-or-later
#include "HeldKeys.h"

// With JUCE's own window system on Linux, whose display its windows' keys come from: the X server takes what is asked here
// for one display alone.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
void keepHeldKeysDown()
{
#if JUCE_LINUX || JUCE_BSD
    // From libX11 as JUCE loads it, at run time: Phazite doesn't link it.
    static juce::DynamicLibrary library { "libX11.so.6" };
    static auto* const setDetectable =
        reinterpret_cast<decltype (&::XkbSetDetectableAutoRepeat)> (library.getFunction ("XkbSetDetectableAutoRepeat"));

    if (auto* display = juce::XWindowSystem::getInstance()->getDisplay(); display != nullptr && setDetectable != nullptr)
        setDetectable (display, True, nullptr);
#endif
}
} // namespace phazite::ui
