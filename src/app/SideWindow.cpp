// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SideWindow.h"
#include "MainWindow.h"
#include "ui/input/PluginKeys.h"
#include "ui/theme/LookAndFeel.h"

#include <utility>

namespace phazite
{
namespace
{
    constexpr int systemTitleBar = 32; // about as high as the system's, which is over the window's bounds; Phazite's is within them
} // namespace

SideWindowFrame::SideWindowFrame (const juce::String& title, SideWindowSurroundings around)
    : FramedWindow (title, juce::Colour(), juce::DocumentWindow::closeButton, false), // on the desktop once placed
      surroundings (std::move (around))
{
    setBackgroundColour (ui::getPalette (*this).surface);
}

SideWindowFrame::~SideWindowFrame()
{
    surroundings.keys.unwatch (*this);
}

void SideWindowFrame::place (juce::Component& content, juce::Point<int> contentSize, juce::Point<int> leastSize)
{
    setContentNonOwned (&content, false);
    setResizable (true, false);
    getConstrainer()->setMinimumOnscreenAmounts (0x10000, 50, 30, 50);

    // On the screen with its title bar.
    juce::Array<juce::Rectangle<int>> areas;

    for (const auto& screen : surroundings.screens)
        areas.add (isUsingNativeTitleBar() ? screen.withTrimmedTop (systemTitleBar) : screen);

    const auto frame = getContentComponentBorder();
    const auto size = frame.addedTo (juce::Rectangle<int> (contentSize.x, contentSize.y)).withZeroOrigin();
    const auto bounds = placeWindow (size.withCentre (surroundings.mainWindow.getScreenBounds().getCentre()), areas).value_or (size);
    const auto shown = frame.subtractedFrom (bounds);
    setContentLimits (juce::jmin (leastSize.x, shown.getWidth()), juce::jmin (leastSize.y, shown.getHeight()), 8192, 8192);
    setBounds (bounds);

    // Over the main window, minimised and moved with it, and off the taskbar (JUCE's associated component).
    setAssociatedComponent (&surroundings.mainWindow);
    addToDesktop();
    surroundings.keys.watchAsOwnWindow (*this);
}

juce::ComponentPeer* SideWindowFrame::createNewPeer (const juce::DesktopWindowOptions& options)
{
    return surroundings.createPeer != nullptr ? surroundings.createPeer (*this, options) : FramedWindow::createNewPeer (options);
}

void SideWindowFrame::show()
{
    setVisible (true);
    toFront (true);
    takeKeys();
}

void SideWindowFrame::hide()
{
    stopPlaying();
    surroundings.keys.releaseKeys (*this);
    setVisible (false);
}

void SideWindowFrame::lookAndFeelChanged() // the theme changed
{
    FramedWindow::lookAndFeelChanged();
    setBackgroundColour (ui::getPalette (*this).surface);
}

bool SideWindowFrame::keyPressed (const juce::KeyPress& key)
{
    return surroundings.keys.keyPressedAfterListeners (*this, key) || FramedWindow::keyPressed (key);
}

void SideWindowFrame::activeWindowStatusChanged()
{
    FramedWindow::activeWindowStatusChanged();

    // Keys let go in another window would never reach this one.
    if (! isActiveWindow())
        surroundings.keys.releaseKeys (*this);
}
} // namespace phazite
