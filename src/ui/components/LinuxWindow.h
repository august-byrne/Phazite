// SPDX-License-Identifier: AGPL-3.0-or-later
// What a window of Phazite's needs on Linux, where Windows does it by itself.
#pragma once

#include <memory>

namespace juce
{
class DocumentWindow;
}

namespace phazite::ui
{
// Held by a window for as long as it lives. On Linux it gives the window its icon and the word that it wears no title bar of the
// system's (ui/theme/WindowHints.h), each time it is made on the desktop. And where the window wears the title bar Phazite draws,
// it has the window manager do with it what Windows does, by what the window says each of its points does
// (juce::Component::findControlAtPoint()): a drag of the caption moves it, to a screen's edge or off a maximized window as any
// other, a double click maximizes it or puts it back, and a right click shows its menu. A dialog over the window holds none of
// these up, nor its edges. Where no window manager moves windows, the window moves itself. On Windows and macOS it does nothing.
class LinuxWindow
{
public:
    explicit LinuxWindow (juce::DocumentWindow&);
    ~LinuxWindow();

    LinuxWindow (const LinuxWindow&) = delete;
    LinuxWindow& operator= (const LinuxWindow&) = delete;

    // Has the window manager maximize the window, or put it back, and says whether it could: not with the system's title bar, nor
    // without a window manager that maximizes windows, where juce::ResizableWindow::setFullScreen() does it. JUCE workaround W110
    // (docs/juce-workarounds.md).
    bool setMaximised (bool);

    // Has the window manager lay the window over the whole screen, the desktop's panels too, or put it back as it was, maximized
    // or not, and says whether it could: not without a window manager that does, where JUCE's kiosk mode does it. And whether
    // it is over the whole screen so, by this or by the window manager's own keys. JUCE workaround W111
    // (docs/juce-workarounds.md).
    bool setFillingScreen (bool);
    bool isFillingScreen() const;

private:
    struct Implementation;
    std::unique_ptr<Implementation> implementation;
};
} // namespace phazite::ui
