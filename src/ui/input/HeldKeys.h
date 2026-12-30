// SPDX-License-Identifier: AGPL-3.0-or-later
// A key that is held down is one press, however busy the computer is.
#pragma once

namespace phazite::ui
{
// On Linux, asks the X server to tell of a key's release only once the key is let go. Without this it repeats a held key as
// if it were let go and pressed again each time, and JUCE knows such a release by the press of the same moment, which on a
// busy computer isn't always there yet: a held key could run its command again and again, and a note held on the computer
// keyboard could begin anew. Asked once, it holds for every window of this program. It does nothing without a display, nor
// on Windows and macOS, where a repeat comes with no release. JUCE workaround W104 (docs/juce-workarounds.md).
void keepHeldKeysDown();
} // namespace phazite::ui
