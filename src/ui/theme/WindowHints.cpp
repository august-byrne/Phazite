// SPDX-License-Identifier: AGPL-3.0-or-later
// JUCE's own window system on Linux, for what its windows don't say, before any other include of JUCE's header.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#include <juce_gui_basics/juce_gui_basics.h>

#include "DesignTokens.h"
#include "Icons.h"
#include "WindowHints.h"

#include <array>

namespace phazite::ui
{
#if JUCE_LINUX || JUCE_BSD
namespace
{
    // Motif's hints, which every window manager still reads, all five: that the third says which parts of a frame the window manager
    // draws round the window, and that it draws none.
    constexpr unsigned long saysWhichParts = 2;
    constexpr std::array<unsigned long, 5> noFrame { saysWhichParts, 0, 0, 0, 0 };
} // namespace

void giveWindowHints (juce::Component& window)
{
    auto* peer = window.getPeer();

    if (peer == nullptr || &peer->getComponent() != &window || peer->getNativeHandle() == nullptr) // a test's window has none
        return;

    peer->setIcon (createLogoImage (Shell::windowIconSize));

    if ((peer->getStyleFlags() & juce::ComponentPeer::windowHasTitleBar) != 0)
        return;

    namespace x = juce::XWindowSystemUtilities;
    auto* display = juce::XWindowSystem::getInstance()->getDisplay();
    const x::ScopedXLock lock;
    const auto hints = x::Atoms::getCreating (display, "_MOTIF_WM_HINTS");
    juce::X11Symbols::getInstance()->xChangeProperty (display, (::Window) peer->getNativeHandle(), hints, hints, 32, PropModeReplace,
                                                      reinterpret_cast<const unsigned char*> (noFrame.data()), (int) noFrame.size());
}
#else
void giveWindowHints (juce::Component&)
{
}
#endif
} // namespace phazite::ui
