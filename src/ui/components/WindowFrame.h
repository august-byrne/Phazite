// SPDX-License-Identifier: AGPL-3.0-or-later
// The frame of the windows beside the main one: a dialog, a device's window, a panel in a window of its own. They wear the title
// bar Phazite draws where the main window does (ui/shell/TitleBar.h), with its colour, logo and buttons (ui::LookAndFeel draws
// them: LookAndFeel::drawsTitleBars()), and the system's where it has the system's, so that all of Phazite's windows match. The
// system moves, resizes and maximizes them by it, as it does the main window: the window tells it what each point of its frame
// does (findControlAtPoint(); on Linux through LinuxWindow.h).
#pragma once

#include "LinuxWindow.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <utility>

namespace phazite::ui
{
// What the edges of a window that Phazite draws the title bar of do at a point: resize it, in a band along its top, which Windows 11
// expects inside the window, and along the title bar's sides; elsewhere the client's. Below the title bar JUCE gives a window
// that resizes a band of its own along its other edges.
juce::Component::WindowControlKind findTitleBarEdgeAt (juce::Point<float>, int windowWidth, int titleBarBottom) noexcept;

// Whether something that pops up inside a window (a menu, a picker, a knob's box: ui/theme/Popups.h) has the mouse at a point of it,
// over the title bar Phazite draws too: a child that takes clicks, beside what the window shows and what its frame is made of.
bool isPopUpAt (const juce::ResizableWindow&, juce::Point<float>);

// On Linux the band along all of a window's edges that resizes it is a component of the window's (ResizableWindow's
// resizableBorder), which JUCE lays under what the window shows as it lays the window out: laid over it here, as wide as on
// Windows, after each layout. None where there is none.
void raiseResizingEdges (juce::ResizableBorderComponent*);

namespace detail
{
    juce::BorderSize<int> getFrameBorder (const juce::DocumentWindow&);
    juce::Component::WindowControlKind findFrameControlAt (const juce::DocumentWindow&, juce::Point<float>);
    void refreshTitleBarButtons (juce::DocumentWindow&);
    void dropTitleBarShortcuts (juce::DocumentWindow&);
} // namespace detail

// A window in that frame: a juce::DocumentWindow or a juce::DialogWindow, made with that class's own arguments.
template <typename Window>
class FramedWindow : public Window
{
public:
    template <typename... Arguments>
    explicit FramedWindow (Arguments&&... arguments)
        : Window (std::forward<Arguments> (arguments)...)
    {
        this->setTitleBarHeight (Shell::titleBarHeight);
        this->setDraggable (false); // by the title bar: the system moves it
        this->setUsingNativeTitleBar (! drawsTitleBars (*this));
    }

    // Its least and largest size by those of what it shows, its frame added. Again after its frame changed (setResizable()).
    void setContentLimits (int minimumWidth, int minimumHeight, int maximumWidth, int maximumHeight)
    {
        const auto frame = this->getContentComponentBorder();
        this->setResizeLimits (minimumWidth + frame.getLeftAndRight(), minimumHeight + frame.getTopAndBottom(),
                               maximumWidth + frame.getLeftAndRight(), maximumHeight + frame.getTopAndBottom());
    }

    // Its bounds by where what it shows goes, its frame round that, as setBounds() has it with the system's title bar.
    void setContentBounds (juce::Rectangle<int> bounds) { this->setBounds (this->getContentComponentBorder().addedTo (bounds)); }

    juce::BorderSize<int> getBorderThickness() const override { return detail::getFrameBorder (*this); }

    juce::Component::WindowControlKind findControlAtPoint (juce::Point<float> point) const override
    {
        return detail::findFrameControlAt (*this, point);
    }

    void activeWindowStatusChanged() override
    {
        Window::activeWindowStatusChanged();
        detail::refreshTitleBarButtons (*this);
    }

    void resized() override
    {
        Window::resized();
        raiseResizingEdges (this->resizableBorder.get());
        detail::dropTitleBarShortcuts (*this);
    }

    void maximiseButtonPressed() override
    {
        if (! onLinux.setMaximised (! this->isFullScreen()))
            Window::maximiseButtonPressed();
    }

    // By the system, on a double click on the title bar; JUCE would press the button too.
    void mouseDoubleClick (const juce::MouseEvent&) override {}

private:
    LinuxWindow onLinux { *this };
};

// A dialog in that frame, as LaunchOptions ask for it, but for its title bar: modal once it is launched, then deleted as it closes.
// It isn't on the desktop until then, so that its window is made once, whole.
class Dialog : public FramedWindow<juce::DialogWindow>
{
public:
    explicit Dialog (juce::DialogWindow::LaunchOptions&);

    void closeButtonPressed() override { setVisible (false); } // which dismisses it
};

juce::DialogWindow* launchDialog (juce::DialogWindow::LaunchOptions&);
} // namespace phazite::ui
