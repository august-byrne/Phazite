// SPDX-License-Identifier: AGPL-3.0-or-later
// The Genre Guide's window (ui/shell/GenreGuidePanel.h). It is no dialog: it stays open over the main window while the user
// works on the song, above it but not above other apps, and goes and comes back with it. Every shortcut works in it, and the
// computer keyboard, as in the main window (ui/input/PluginKeys.h). Its close button and Escape hide it and stop what it plays;
// shown again, it is where it was, at the genre looked at last. Its title bar is that of Phazite's other windows
// (ui/components/WindowFrame.h).
#pragma once

#include "ui/components/WindowFrame.h"
#include "ui/shell/GenreGuidePanel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class PluginKeys;
}

namespace phazite
{
class GenreGuideWindow final : public ui::FramedWindow<juce::DocumentWindow>
{
public:
    // Makes the window's peer in place of the system's: the tests', with no window behind it (MainWindowSurroundings).
    using MakePeer = std::function<juce::ComponentPeer*(juce::Component&, const juce::DesktopWindowOptions&)>;

    // Over the main window, on the screens there are, with the keys that work over it. Hidden until show().
    GenreGuideWindow (ProjectContext&, Previewer&, juce::Component& mainWindow, const juce::Array<juce::Rectangle<int>>& screens,
                      ui::PluginKeys&, MakePeer);
    ~GenreGuideWindow() override;

    void show(); // in front, with the keys
    void hide();

    ui::GenreGuidePanel& getPanel() noexcept { return panel; }

    void closeButtonPressed() override { hide(); }
    void lookAndFeelChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void activeWindowStatusChanged() override;

protected:
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions&) override;

private:
    ui::PluginKeys& keys;
    const MakePeer makePeer; // null: the system's
    ui::GenreGuidePanel panel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GenreGuideWindow)
};
} // namespace phazite
