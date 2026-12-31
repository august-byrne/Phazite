// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GenreGuideWindow.h"
#include "MainWindow.h"
#include "ui/input/PluginKeys.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>

#include <utility>

namespace phazite
{
namespace
{
    constexpr int systemTitleBar = 32; // about as high as the system's, which is over the window's bounds; Phazite's is within them
} // namespace

GenreGuideWindow::GenreGuideWindow (ProjectContext& context, Previewer& previewer, juce::Component& mainWindow,
                                    const juce::Array<juce::Rectangle<int>>& screens, ui::PluginKeys& pluginKeys, MakePeer peerMaker)
    : FramedWindow (::phazite::text::ui::shell::genreGuidePanel::titles::genreGuide, juce::Colour(), juce::DocumentWindow::closeButton,
                    false), // on the desktop once placed
      keys (pluginKeys),
      makePeer (std::move (peerMaker)),
      panel (context, previewer)
{
    setBackgroundColour (ui::getPalette (*this).surface);
    setContentNonOwned (&panel, false);
    setResizable (true, false);
    getConstrainer()->setMinimumOnscreenAmounts (0x10000, 50, 30, 50);

    // In the middle of the main window, no larger than the screen, its title bar on it too.
    juce::Array<juce::Rectangle<int>> areas;

    for (const auto& screen : screens)
        areas.add (isUsingNativeTitleBar() ? screen.withTrimmedTop (systemTitleBar) : screen);

    const auto frame = getContentComponentBorder();
    const auto size =
        frame.addedTo (juce::Rectangle<int> (ui::GenreGuidePanel::defaultWidth, ui::GenreGuidePanel::defaultHeight)).withZeroOrigin();
    const auto place = placeWindow (size.withCentre (mainWindow.getScreenBounds().getCentre()), areas).value_or (size);
    const auto shown = frame.subtractedFrom (place);
    setContentLimits (juce::jmin (ui::GenreGuidePanel::leastWidth, shown.getWidth()),
                      juce::jmin (ui::GenreGuidePanel::leastHeight, shown.getHeight()), 8192, 8192);
    setBounds (place);

    // Over the main window, minimised and moved with it, and off the taskbar (JUCE's associated component).
    setAssociatedComponent (&mainWindow);
    addToDesktop();

    keys.watchAsOwnWindow (*this);
    panel.onClose = [this] { hide(); };
}

GenreGuideWindow::~GenreGuideWindow()
{
    keys.unwatch (*this);
    clearContentComponent();
}

juce::ComponentPeer* GenreGuideWindow::createNewPeer (const juce::DesktopWindowOptions& options)
{
    return makePeer != nullptr ? makePeer (*this, options) : FramedWindow::createNewPeer (options);
}

void GenreGuideWindow::show()
{
    setVisible (true);
    toFront (true);
    panel.takeKeys();
}

void GenreGuideWindow::hide()
{
    panel.stop();
    keys.releaseKeys (*this);
    setVisible (false);
}

void GenreGuideWindow::lookAndFeelChanged() // the theme changed
{
    FramedWindow::lookAndFeelChanged();
    setBackgroundColour (ui::getPalette (*this).surface);
}

bool GenreGuideWindow::keyPressed (const juce::KeyPress& key)
{
    return keys.keyPressedAfterListeners (*this, key) || FramedWindow::keyPressed (key);
}

void GenreGuideWindow::activeWindowStatusChanged()
{
    FramedWindow::activeWindowStatusChanged();

    // Keys let go in another window would never reach this one.
    if (! isActiveWindow())
        keys.releaseKeys (*this);
}
} // namespace phazite
