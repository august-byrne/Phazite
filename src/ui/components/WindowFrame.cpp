// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WindowFrame.h"
#include "ui/theme/WindowButton.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace phazite::ui
{
using ControlKind = juce::Component::WindowControlKind;

ControlKind findTitleBarEdgeAt (juce::Point<float> point, int windowWidth, int titleBarBottom) noexcept
{
    const auto band = (float) Shell::resizeBand;
    const auto left = point.x < band, right = point.x >= (float) windowWidth - band;

    if (point.y < band)
        return left ? ControlKind::sizeTopLeft : right ? ControlKind::sizeTopRight : ControlKind::sizeTop;

    if (point.y < (float) titleBarBottom && (left || right))
        return left ? ControlKind::sizeLeft : ControlKind::sizeRight;

    return ControlKind::client;
}

bool isPopUpAt (const juce::ResizableWindow& window, juce::Point<float> point)
{
    const auto isOfWindow = [&window] (const juce::Component* child)
    {
        return child == window.getContentComponent() || dynamic_cast<const WindowButton*> (child) != nullptr
               || dynamic_cast<const juce::ResizableBorderComponent*> (child) != nullptr
               || dynamic_cast<const juce::ResizableCornerComponent*> (child) != nullptr;
    };

    const auto& children = window.getChildren();

    return std::any_of (children.begin(), children.end(),
                        [&isOfWindow, point] (const juce::Component* child)
                        {
                            auto clicks = false, clicksChildren = false;
                            child->getInterceptsMouseClicks (clicks, clicksChildren);

                            // By its bounds alone: contains() could ask Windows, which would ask the window this again.
                            return clicks && child->isVisible() && ! isOfWindow (child) && child->getBounds().toFloat().contains (point);
                        });
}

void raiseResizingEdges (juce::ResizableBorderComponent* edges)
{
#if JUCE_LINUX || JUCE_BSD
    if (edges != nullptr)
    {
        edges->setBorderThickness ({ Shell::resizeBand, Shell::edgeInset, Shell::edgeInset, Shell::edgeInset });
        edges->setAlwaysOnTop (true);
    }
#else
    juce::ignoreUnused (edges);
#endif
}

namespace detail
{
    juce::BorderSize<int> getFrameBorder (const juce::DocumentWindow& window)
    {
        if (window.isUsingNativeTitleBar() || window.isFullScreen())
            return {};

        // Beside and under what the window shows, the band that resizes it, which is inside the window: what it shows keeps out of
        // it, as the main window's panels do, so that a scroll bar there can be dragged, and a plug-in's editor, a window of its own
        // there, leaves it the mouse.
        if (window.isResizable())
            return { 0, Shell::edgeInset, Shell::edgeInset, Shell::edgeInset };

        // And on Linux the line round the window (LookAndFeel::drawResizableWindowBorder()).
#if JUCE_LINUX || JUCE_BSD
        return { 0, 1, 1, 1 };
#else
        return {};
#endif
    }

    ControlKind findFrameControlAt (const juce::DocumentWindow& window, juce::Point<float> point)
    {
        const auto bottom = window.getTitleBarHeight(); // none with the system's title bar

        if (bottom > 0 && window.isResizable() && ! window.isFullScreen())
            if (const auto edge = findTitleBarEdgeAt (point, window.getWidth(), bottom); edge != ControlKind::client)
                return edge;

        if (! window.getLocalBounds().withHeight (bottom).toFloat().contains (point) || isPopUpAt (window, point))
            return ControlKind::client;

        const std::pair<const juce::Button*, ControlKind> buttons[] { { window.getMinimiseButton(), ControlKind::minimise },
                                                                      { window.getMaximiseButton(), ControlKind::maximise },
                                                                      { window.getCloseButton(), ControlKind::close } };

        for (const auto& [button, kind] : buttons)
            if (button != nullptr && button->getBounds().toFloat().contains (point))
                return kind;

        return ControlKind::caption;
    }

    void refreshTitleBarButtons (juce::DocumentWindow& window)
    {
        // Faint while another window is in front, and still working, as the main window's: JUCE greys them, so that a press on one
        // would only bring the window forward. JUCE workaround W107 (docs/juce-workarounds.md)
        for (auto* button : { window.getMinimiseButton(), window.getMaximiseButton(), window.getCloseButton() })
        {
            if (button == nullptr)
                continue;

            button->setEnabled (true);

            if (auto* drawn = dynamic_cast<WindowButton*> (button))
                drawn->setDimmed (! window.isActiveWindow());
        }
    }

    void dropTitleBarShortcuts (juce::DocumentWindow& window)
    {
        // JUCE gives Close the keys that close the window (Alt+F4, and Escape in a dialog), which the button follows by itself, whatever
        // has the keyboard: a field that Escape leaves would close the dialog too, once the key is let go. The window's own ways stay:
        // the system's Alt+F4, and the dialog's Escape, for a key nothing in it took. JUCE workaround W107 (docs/juce-workarounds.md)
        if (auto* button = window.getCloseButton())
            button->clearShortcuts();
    }
} // namespace detail

//==============================================================================
Dialog::Dialog (juce::DialogWindow::LaunchOptions& options)
    : FramedWindow<juce::DialogWindow> (options.dialogTitle, options.dialogBackgroundColour, options.escapeKeyTriggersCloseButton, false,
                                        options.componentToCentreAround != nullptr
                                            ? juce::Component::getApproximateScaleFactorForComponent (options.componentToCentreAround)
                                            : 1.0f)
{
    setAlwaysOnTop (juce::WindowUtils::areThereAnyAlwaysOnTopWindows());
    setAssociatedComponent (options.associatedComponent);
    setResizable (options.resizable, false);

    if (options.content.willDeleteObject())
        setContentOwned (options.content.release(), true);
    else
        setContentNonOwned (options.content.release(), true);

    centreAroundComponent (options.componentToCentreAround, getWidth(), getHeight());
}

juce::DialogWindow* launchDialog (juce::DialogWindow::LaunchOptions& options)
{
    auto dialog = std::make_unique<Dialog> (options);
    dialog->addToDesktop();
    dialog->enterModalState (true, nullptr, true); // deletes it as it is dismissed
    return dialog.release();
}
} // namespace phazite::ui
