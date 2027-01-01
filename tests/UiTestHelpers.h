// SPDX-License-Identifier: AGPL-3.0-or-later
// Helpers for tests that drive Phazite's components (phazite_ui) as the app does: a window that isn't on any
// screen, which JUCE sends the tests' mouse and key events through as it would through a real one (to the
// component under the pointer or with the keyboard focus, mouse and key listeners included), and the
// messages the app's message loop delivers. Nothing appears on the screen, so the tests also run where there
// is none (the Linux builds in CI).
#pragma once

#include "TestHelpers.h"
#include "ui/devices/DeviceLayout.h"

#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <set>
#include <thread>
#include <vector>

namespace phazite::ui
{
class DeviceEditorBase;
class DeviceLayout;
class LookAndFeel;
} // namespace phazite::ui

namespace phazite::test
{
// Delivers the messages that are waiting (AsyncUpdater callbacks, change messages, posted calls) and what they post in
// turn, and runs the timers that are due, as the app's message loop would between two events. Every message posted
// before the call is delivered, even while another thread's wake-up for JUCE's queue is late (it waits for that, and
// fails the test after hangTimeout). A message that another thread posts may come later, even after that thread's work
// looks done: wait for its effect with dispatchMessagesUntil(). (settle(), GoldenFiles.h, lets the loop run for a time by
// the wall clock: for a test about time itself passing, never as a wait for something to happen.)
void dispatchPendingMessages();

// Delivers messages and runs the timers that are due until the condition holds, for a message another thread posts
// (SoundPack's thread posts its change message after it sets the state that waitForSoundPack() sees). False if the
// condition still doesn't hold after timeoutMilliseconds: by default hangTimeout (TestBasics.h), which only a hang reaches.
bool dispatchMessagesUntil (const std::function<bool()>& condition, int timeoutMilliseconds = hangTimeout);

// Delivers what waits on the system queue now, and what that posts in turn, without waiting for more: for a loop that waits
// as the app's does (host/ThreadCpu.h: waitForMessages()). How many it delivered.
int dispatchWaitingMessages();

#if JUCE_WINDOWS
// Leaves JUCE's message queue as another thread leaves it halfway through posting (JUCE's timer thread, say): a message
// queued (one that does nothing), and the window message that wakes the message thread for it (WM_USER + 123,
// juce_Messaging_windows.cpp) not posted yet. Until it is, a message posted here gets no wake-up of its own: JUCE posts
// one only into an empty queue. A thread of its own posts the wake-up after delayMilliseconds; the std::jthread
// returned waits for that when it goes.
std::jthread queueWithoutWakeUp (int delayMilliseconds);
#endif

// The first component in parent's tree (parent included) with this title, or nullptr.
juce::Component* findComponentWithTitle (juce::Component& parent, const juce::String& title);

// A menu's item, found by the texts of the submenus that lead to it and its own, or nullptr.
const juce::PopupMenu::Item* findMenuItem (const juce::PopupMenu&, const std::vector<juce::String>& path);

// Runs a menu's item, found as findMenuItem() finds it, if it is enabled and has an action. Returns whether it did.
bool runMenuItem (const juce::PopupMenu&, const std::vector<juce::String>& path);

// Whether a menu shows now (JUCE's menu window, the modal component). Check it right after the press that shows the menu, and
// never by the component itself or by whether there was one to dismiss: JUCE's menu window takes itself down on a timer where
// the program isn't the foreground one, which a test on CI's machines never is, soonest in the slow builds; where it has
// already, this says so (a MESSAGE) and is true.
bool isMenuShown();

// Whether the menu shown now is at a point of the screen as JUCE places a menu at the pointer: its left or right edge within a
// few pixels of it, and under it or over it (a menu too tall for either moved up or down as far as it must, beside it). True,
// as isMenuShown(), where JUCE took it down already.
bool isMenuShownAt (juce::Point<int> screenPosition);

//==============================================================================
// Whether a component had left its parent as it was destroyed. One that goes with the keyboard's focus hands it to the next
// component there, of which the parent hears (focusOfChildComponentChanged()): a parent that listens lets its children go while
// it is whole, before its members have gone.
struct LeavingWatch final : public juce::ComponentListener
{
    void componentBeingDeleted (juce::Component& c) override { leftFirst = c.getParentComponent() == nullptr; }

    bool leftFirst = false; // once it is destroyed
};

//==============================================================================
// The window, holding the component under test, which fills it.
class TestWindow : public juce::Component
{
public:
    TestWindow (juce::Component& content, int width, int height);
    ~TestWindow() override;

    // A key going down (again for each repeat while it is held), and the keys being let go. The window's key
    // listeners hear about them, as the app's main window's do. (JUCE asks the computer which keys are down,
    // and none is while the tests run.) A key typed goes down before it is pressed, as JUCE hears it on Windows: that
    // the key state changed (keyGoesDown()), then the key (pressKey()).
    void pressKey (const juce::KeyPress&);
    void keyGoesDown();
    void releaseKeys();

    // A frame of the display, at a time in seconds (the engine's clock's, devices/core/Clock.h): what follows the display's
    // frames (juce::VBlankAttachment), as the playhead and the position do while the song plays, moves to where it is then.
    // The tests' windows are on no screen, so they get a frame only when a test shows one.
    void showFrame (double seconds);

    // Paints the window into an image, as the screen would: by the platform's renderer (Direct2D on Windows), or by another,
    // such as JUCE's software renderer, which Linux's windows paint with.
    juce::Image paintEverything (const juce::ImageType& renderer = juce::NativeImageType());

    void paint (juce::Graphics&) override; // a background where the content paints nothing

    // What the window was asked to repaint since the last call (or since it opened), in its own coordinates: where
    // components called repaint(), or moved.
    juce::RectangleList<int> takeRepaintedArea();

    void resized() override; // the content fills the window
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions&) override;
};

// The image of what is dragged where JUCE shows it in a window of its own, as it does for a drag that may leave the window (the
// browser's rows, a modulator's grip, a track's header): in front of the others, and the mouse goes through it. As large as the
// tests' screen, so that it needn't follow the pointer. Made before the press, which its own window would end, and shown once
// something is dragged.
class DraggedImageWindow
{
public:
    DraggedImageWindow();

    void show() { window.setVisible (true); }

private:
    juce::Component image;
    TestWindow window { image, 1920, 1080 };
};

// A peer for a component on the desktop that has no window behind it, as TestWindow's: for a window that the app makes
// (the main window, a dialog), whose createNewPeer() a test's subclass of it gives this. It has the style the options ask
// for, and belongs to the window they name: a top-level window whose peer differs from what it wants makes its peer again,
// and again.
juce::ComponentPeer* createHeadlessPeer (juce::Component&, const juce::DesktopWindowOptions&);

// The components of a type in a tree (the root included).
template <typename ComponentType>
juce::Array<ComponentType*> findAll (juce::Component& root)
{
    juce::Array<ComponentType*> found;

    if (auto* c = dynamic_cast<ComponentType*> (&root))
        found.add (c);

    for (auto* child : root.getChildren())
        found.addArray (findAll<ComponentType> (*child));

    return found;
}

// Checks that a component's visible children are inside it and don't overlap, but for a device editor's part placed in the
// room another part leaves (DeviceLayout::getPartsInCorners()), in front of it and inside that room; or but for the parts
// placed so in a layout of the component's own.
void checkChildrenApart (juce::Component&);
void checkChildrenApart (juce::Component&, const std::vector<phazite::ui::DeviceLayout::InCorner>&);

// How well a small mark (a switch's symbol or the arm's sign, out) reads where it sits: the most contrast (WCAG's ratio) of any
// pixel of its bounds against the pixel at their left edge, the surface behind, its holder clear at rest. Painted at twice the
// size of `root`, which holds it, where a 1 px ring covers whole pixels.
double getMarkContrast (juce::Component& root, juce::Component& mark);

// How well a lit switch (an arm's light, a switch's key) reads where it sits (WCAG 2.2, 1.4.11), by its own pixels: of the
// pixels whose middles lie inside the disc in its middle (as wide as ui::getSwitchKey() of the switch's bounds: the arm's light,
// and inside a switch's key), how many reach 3:1 against the pixel at the switch's left edge,
// the surface behind it, and how many must: half its circumference's, as many as an edge a pixel wide round half of it (as
// tests/MaterialsTests.cpp counts half an outline), so that neither one soft pixel nor a ring outside the disc (a soloed
// key's) carries it. Painted at twice the size of `root`, which holds it.
struct LitLightReading
{
    int readable = 0, needed = 0;
};

LitLightReading readLitLight (juce::Component& root, juce::Component& lamp);

// The controls showing in a component (whatever takes the keyboard, and every button, knob, list, text and label) that
// aren't whole inside each component that holds them, up to that one, by their titles: a label without one by its words in
// quotes, a list's own text not at all (the list counts), anything else without one as "(untitled)".
juce::StringArray findCutControls (juce::Component&);

// The labels showing in a component, one line tall, whose words don't fit them even squeezed as far as they squeeze them, so
// that they are cut short with an ellipsis: each by its words in quotes.
juce::StringArray findCutWords (juce::Component&);

// The same in a device's editor, its layout's pages each shown in turn and, on each, each part of a column under tabs:
// each title once. The page and the parts shown before show again after.
juce::StringArray findCutOnEveryPage (juce::Component& editor, ui::DeviceLayout&);

// Calls look with each of a device's layout's pages shown in turn and, on each, each part of a column under tabs; the page
// and the parts shown before show again after.
void forEveryPage (ui::DeviceLayout&, const std::function<void()>& look);

// Calls look with each of a device's editor's views shown in turn, in each of its modes (each shown by its tab, as a click
// shows it; a view of another mode doesn't show), and in each its pages and its parts under tabs (forEveryPage()); then shows
// the mode and the view it showed again.
void forEveryView (ui::DeviceEditorBase&, const std::function<void()>& look);

// The app's look, every component's while it lives, as the app sets it.
class AppLook
{
public:
    AppLook();
    ~AppLook();

private:
    std::unique_ptr<ui::LookAndFeel> look;

    JUCE_DECLARE_NON_COPYABLE (AppLook)
};

// The app's look in its own font, Inter, as the window draws it on every machine, for a test that measures words: AppLook's is
// the machine's own font.
class AppFontLook
{
public:
    AppFontLook();
    ~AppFontLook();

    ui::LookAndFeel& get() const noexcept { return *look; }

private:
    std::unique_ptr<ui::LookAndFeel> look;

    JUCE_DECLARE_NON_COPYABLE (AppFontLook)
};

// The heights of the fonts a component draws its letters in, painted whole (with its children) into an image, as
// juce::Font::getHeight() gives them: a font that took its size from its box shows here where it falls between the steps.
std::set<float> findFontHeights (juce::Component&);

// While it lives, JUCE has a display, as a screen gives, where the machine has none (Linux CI's), for what JUCE places
// or scales by its display: a drag's image let go, which a test mouse's release fades out through a copy that JUCE's
// animator scales (with no display it read nothing and crashed, 2026-11-01), or a menu. Only then: otherwise the machine
// is one without a screen, as it is (Desktop::isHeadless()), to what asks, such as code that turns the screen saver off,
// which without a screen crashes. JUCE workaround T3 (docs/juce-workarounds.md).
class ScopedDisplay
{
public:
    ScopedDisplay();
    ~ScopedDisplay();

private:
    juce::Displays& displays = const_cast<juce::Displays&> (juce::Desktop::getInstance().getDisplays());
    bool added = false;

    JUCE_DECLARE_NON_COPYABLE (ScopedDisplay)
};

// The mouse, in a test window. Positions are in the coordinates of a component in the window.
class Mouse
{
public:
    explicit Mouse (juce::Component& relativeTo);

    // With the left button, unless the modifiers name another one. Modifier keys stay held until the release.
    void press (juce::Point<int>, juce::ModifierKeys = {});
    void dragTo (juce::Point<int>);
    void release();
    void holdKeys (juce::ModifierKeys); // the modifier keys held from now on, in the middle of a drag (the button stays down)

    void click (juce::Point<int>, juce::ModifierKeys = {});
    void doubleClick (juce::Point<int>, juce::ModifierKeys = {});
    void moveTo (juce::Point<int>);
    void wheel (juce::Point<int>, float deltaY, juce::ModifierKeys = {}); // deltaY: as JUCE reports it

    // A trackpad's scroll, both ways at once, as JUCE reports a precision touchpad's (smooth, parts of a notch); and its
    // pinch, by a factor (above 1 spreading the fingers).
    void scroll (juce::Point<int>, float deltaX, float deltaY, juce::ModifierKeys = {},
                 bool inertial = false); // inertial: after the fingers lift
    void pinch (juce::Point<int>, float scaleFactor);

    // Lets time pass, long enough that the next click isn't part of a double-click with the last press (clicks and
    // double-clicks pause after themselves; a drag doesn't).
    void pause();

    // How far apart in time its events are (juce::MouseEvent::eventTime), in milliseconds: 20 unless set, as a mouse
    // reporting 50 times a second; a moving mouse reports up to a thousand.
    void setEventInterval (int milliseconds) noexcept { interval = milliseconds; }

private:
    juce::Component& relativeTo;
    juce::ModifierKeys keys, button; // the modifier keys held, and the mouse button
    juce::Point<int> position;
    juce::int64 time = juce::Time::currentTimeMillis();
    int interval = 20;

    void send (juce::Point<int>, juce::ModifierKeys);
};
} // namespace phazite::test
