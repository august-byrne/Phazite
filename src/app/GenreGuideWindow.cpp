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
    constexpr int systemTitleBar = 32; // about as high as the system's title bar, which is over the window's bounds
} // namespace

GenreGuideWindow::GenreGuideWindow (ProjectContext& context, Previewer& previewer, juce::Component& mainWindow,
                                    const juce::Array<juce::Rectangle<int>>& screens, ui::PluginKeys& pluginKeys, MakePeer peerMaker)
    : juce::DocumentWindow (::phazite::text::ui::shell::genreGuidePanel::titles::genreGuide, {}, juce::DocumentWindow::closeButton,
                            false), // on the desktop once placed
      keys (pluginKeys),
      makePeer (std::move (peerMaker)),
      panel (context, previewer)
{
    setBackgroundColour (ui::getPalette (*this).surface);
    setUsingNativeTitleBar (true);
    setContentNonOwned (&panel, false);
    setResizable (true, false);
    getConstrainer()->setMinimumOnscreenAmounts (0x10000, 50, 30, 50);

    // In the middle of the main window, no larger than the screen, its title bar on it too.
    juce::Array<juce::Rectangle<int>> areas;

    for (const auto& screen : screens)
        areas.add (screen.withTrimmedTop (systemTitleBar));

    const juce::Rectangle<int> size (ui::GenreGuidePanel::defaultWidth, ui::GenreGuidePanel::defaultHeight);
    const auto place = placeWindow (size.withCentre (mainWindow.getScreenBounds().getCentre()), areas).value_or (size);
    setResizeLimits (juce::jmin (ui::GenreGuidePanel::leastWidth, place.getWidth()),
                     juce::jmin (ui::GenreGuidePanel::leastHeight, place.getHeight()), 8192, 8192);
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
    return makePeer != nullptr ? makePeer (*this, options) : juce::DocumentWindow::createNewPeer (options);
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
    juce::DocumentWindow::lookAndFeelChanged();
    setBackgroundColour (ui::getPalette (*this).surface);
}

bool GenreGuideWindow::keyPressed (const juce::KeyPress& key)
{
    return keys.keyPressedAfterListeners (*this, key) || juce::DocumentWindow::keyPressed (key);
}

void GenreGuideWindow::activeWindowStatusChanged()
{
    juce::DocumentWindow::activeWindowStatusChanged();

    // Keys let go in another window would never reach this one.
    if (! isActiveWindow())
        keys.releaseKeys (*this);
}
} // namespace phazite
