// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether the user is at Phazite, rather than at another program.
#pragma once

namespace phazite::ui
{
// Whether one of Phazite's windows is the one that the user is at now, a plug-in's in it included. In place of JUCE's
// Process::isForegroundProcess(), which on Linux can go on saying so while the user is at another program. JUCE workaround W105
// (docs/juce-workarounds.md).
bool isAppInFront();
} // namespace phazite::ui
