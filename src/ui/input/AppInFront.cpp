// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppInFront.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
bool isAppInFront()
{
    if (! juce::Process::isForegroundProcess())
        return false;

#if JUCE_LINUX || JUCE_BSD
    // JUCE goes by what its windows heard of the keyboard, and one that closes hears no more: that it had lost the keyboard to
    // another program, say. A window's own answer is the X server's of now.
    for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
        if (juce::ComponentPeer::getPeer (i)->isFocused())
            return true;

    return false;
#else
    return true;
#endif
}
} // namespace phazite::ui
