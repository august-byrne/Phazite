// SPDX-License-Identifier: AGPL-3.0-or-later
// A window that stands beside the song and is no dialog: the Genre Guide's (ui/shell/GenreGuidePanel.h) and the Sound
// Generator's (ui/shell/SoundGeneratorPanel.h). It stays open over the main window while the user works on the song, above it
// but not above other apps, and goes and comes back with it. Every shortcut works in it, and the computer keyboard, as in the
// main window (ui/input/PluginKeys.h). Its close button hides it and stops what it plays; Escape stops that first, if anything
// plays, and hides it the next time. Shown again, it is where it was, as it was left. Its title bar is that of Phazite's other
// windows (ui/components/WindowFrame.h).
#pragma once

#include "ui/components/WindowFrame.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>

namespace phazite::ui
{
class PluginKeys;
}

namespace phazite
{
// What such a window opens over and works with, the main window's.
struct SideWindowSurroundings
{
    juce::Component& mainWindow;
    juce::Array<juce::Rectangle<int>> screens; // the screens' areas for windows
    ui::PluginKeys& keys;                      // those that work over it

    // Makes the window's peer in place of the system's (null: the system's): the tests', with no window behind it
    // (MainWindowSurroundings).
    std::function<juce::ComponentPeer*(juce::Component&, const juce::DesktopWindowOptions&)> createPeer;
};

// The window but for what it shows (SideWindow, below).
class SideWindowFrame : public ui::FramedWindow<juce::DocumentWindow>
{
public:
    void show(); // in front, with the keys
    void hide();

    void closeButtonPressed() override { hide(); }
    void lookAndFeelChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void activeWindowStatusChanged() override;

protected:
    SideWindowFrame (const juce::String& title, SideWindowSurroundings);
    ~SideWindowFrame() override;

    // On the desktop, hidden until show(), in the middle of the main window: at the size that gives what it shows the one
    // given, no larger than the screen, and from then on no smaller than the least.
    void place (juce::Component& content, juce::Point<int> size, juce::Point<int> leastSize);

    virtual void takeKeys() = 0;    // as it shows: to what in it has them first
    virtual void stopPlaying() = 0; // as it hides

    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions&) override;

private:
    const SideWindowSurroundings surroundings;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SideWindowFrame)
};

// A panel in such a window. The panel gives its sizes (defaultWidth and defaultHeight, and the least that show everything in
// it: leastWidth and leastHeight), takes the keys (takeKeys()), stops what it plays (stop()), and asks to be closed (onClose).
template <typename Panel>
class SideWindow final : public SideWindowFrame
{
public:
    // The panel is made with the arguments after the surroundings.
    template <typename... Arguments>
    SideWindow (const juce::String& title, SideWindowSurroundings around, Arguments&&... arguments)
        : SideWindowFrame (title, std::move (around)),
          panel (std::forward<Arguments> (arguments)...)
    {
        place (panel, { Panel::defaultWidth, Panel::defaultHeight }, { Panel::leastWidth, Panel::leastHeight });
        panel.onClose = [this] { hide(); };
    }

    ~SideWindow() override { clearContentComponent(); }

    Panel& getPanel() noexcept { return panel; }

private:
    Panel panel;

    void takeKeys() override { panel.takeKeys(); }
    void stopPlaying() override { panel.stop(); }
};
} // namespace phazite
