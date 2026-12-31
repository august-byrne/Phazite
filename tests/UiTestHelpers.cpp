// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UiTestHelpers.h"
#include "GoldenFiles.h"
#include "ui/components/PowerSwitch.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <algorithm>
#include <cstdlib>

// juce_events' own function, declared the same way in juce_MessageManager.cpp, whose dispatch loops call it
// (on Windows and Linux; macOS will need another way): delivers the next message on the system queue, or
// returns false if there is none and returnIfNoPendingMessages is set. JUCE workaround T1 (docs/juce-workarounds.md).
namespace juce::detail
{
bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages);
} // namespace juce::detail

namespace phazite::test
{
namespace
{
    // Dispatches what is waiting on the system queue (on Windows, window messages, JUCE's wake-ups among them) and what
    // that posts in turn, and returns how many it dispatched. With a limit, in case something posts a new message each
    // time it gets one.
    int dispatchSystemQueue()
    {
        int count = 0;

        while (count < 10000 && juce::detail::dispatchNextMessageOnSystemQueue (true))
            ++count;

        return count;
    }
} // namespace

int dispatchWaitingMessages()
{
    return dispatchSystemQueue();
}

void dispatchPendingMessages()
{
    // On Windows, JUCE wakes the message thread for its queue with one window message, which the thread that finds the
    // queue empty posts just after adding its message (juce_Messaging_windows.cpp). A message posted here while another
    // thread (JUCE's timer thread, say) is between those two steps gets no wake-up of its own, so "no window message
    // waiting" doesn't mean "nothing to deliver": CI once saw a click in the playlist miss the selection's change
    // message that way. So each pass also queues a marker behind everything else, and dispatches until the marker has
    // run, waiting for a wake-up that is on its way. The passes go on until one in which the marker came alone: nothing
    // was waiting before it, its own wake-up delivered it, and nothing came after. (Linux's queue has no such gap; there
    // the passes cost little.)
    for (int pass = 0; pass < 100; ++pass)
    {
        const auto before = dispatchSystemQueue();
        auto markerRan = std::make_shared<bool> (false);

        if (! juce::MessageManager::callAsync ([markerRan] { *markerRan = true; }))
            break; // the message loop is shutting down

        const auto start = juce::Time::getMillisecondCounter();
        int tries = 0;

        while (! *markerRan)
        {
            ++tries;

            if (juce::detail::dispatchNextMessageOnSystemQueue (true))
                continue;

            if (juce::Time::getMillisecondCounter() - start > (juce::uint32) hangTimeout)
            {
                FAIL_CHECK ("A message waiting for the message thread wasn't delivered (hangTimeout)");
                return;
            }

            juce::Thread::sleep (1); // its wake-up is on its way from another thread
        }

        if (const auto after = dispatchSystemQueue(); before == 0 && tries == 1 && after == 0)
            break;
    }

    juce::Timer::callPendingTimersSynchronously();
}

bool dispatchMessagesUntil (const std::function<bool()>& condition, int timeoutMilliseconds)
{
    const auto start = juce::Time::getMillisecondCounter();

    for (;;)
    {
        dispatchPendingMessages();

        if (condition())
            return true;

        if (juce::Time::getMillisecondCounter() - start > (juce::uint32) timeoutMilliseconds)
            return false;

        juce::Thread::sleep (5);
    }
}

juce::Component* findComponentWithTitle (juce::Component& parent, const juce::String& title)
{
    if (parent.getTitle() == title)
        return &parent;

    for (auto* child : parent.getChildren())
        if (auto* found = findComponentWithTitle (*child, title))
            return found;

    return nullptr;
}

const juce::PopupMenu::Item* findMenuItem (const juce::PopupMenu& menu, const std::vector<juce::String>& path)
{
    const auto* current = &menu;

    for (size_t level = 0; level < path.size(); ++level)
    {
        const juce::PopupMenu::Item* found = nullptr;

        for (juce::PopupMenu::MenuItemIterator it (*current); it.next() && found == nullptr;)
            if (it.getItem().text == path[level])
                found = &it.getItem();

        if (found == nullptr || level + 1 == path.size())
            return found;

        current = found->subMenu.get();

        if (current == nullptr)
            return nullptr;
    }

    return nullptr;
}

bool runMenuItem (const juce::PopupMenu& menu, const std::vector<juce::String>& path)
{
    const auto* item = findMenuItem (menu, path);

    if (item == nullptr || ! item->isEnabled || item->action == nullptr)
        return false;

    item->action();
    return true;
}

bool isMenuShown()
{
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
        return true;

    // JUCE's menu window takes itself down at its timer's tick where the program isn't the foreground one, which a test on CI's
    // machines never is: there this can't be checked (the master volume's case failed so on every one of CI's jobs,
    // 2026-11-19, with no message loop run in between).
    MESSAGE ("no menu shows");
    return ! juce::Process::isForegroundProcess();
}

bool isMenuShownAt (juce::Point<int> screenPosition)
{
    auto* menu = juce::Component::getCurrentlyModalComponent();

    if (menu == nullptr)
        return isMenuShown();

    constexpr int near = 8; // pixels: JUCE's menu has a border of a few
    const auto bounds = menu->getScreenBounds();
    // Its left edge at the pointer, or the whole of it left of the pointer: its right edge at the pointer where it fits
    // there, and further left where the screen ends first (CI's screen is 1024 pixels wide, narrower than some tests'
    // windows: the master volume's menu ended 56 pixels left of the click there, 2026-11-19). A menu hung on its component
    // starts at the component's left and reaches right of the pointer.
    const auto nearX = std::abs (bounds.getX() - screenPosition.x) <= near || screenPosition.x >= bounds.getRight() - near;
    // Under the pointer or over it; a menu too tall for either JUCE moves up or down as far as it must, beside the pointer.
    const auto nearY = screenPosition.y >= bounds.getY() - near && screenPosition.y <= bounds.getBottom() + near;

    if (! (nearX && nearY))
        MESSAGE ("the menu at " << bounds.toString() << ", the pointer at " << screenPosition.toString());

    return nearX && nearY;
}

//==============================================================================
namespace
{
    // A window without a native one behind it: it is always showing and focused, and paints nothing itself. It keeps
    // what it was asked to repaint, for TestWindow::takeRepaintedArea(). JUCE workaround T2 (docs/juce-workarounds.md).
    class HeadlessPeer final : public juce::ComponentPeer
    {
    public:
        HeadlessPeer (juce::Component& c, const juce::DesktopWindowOptions& options)
            : juce::ComponentPeer (c, options.getStyleFlags(), options.getAssociatedComponent())
        {
        }

        void* getNativeHandle() const override { return nullptr; }
        void setVisible (bool) override {}
        void setTitle (const juce::String&) override {}
        void setBounds (const juce::Rectangle<int>& newBounds, bool) override { bounds = newBounds; }
        juce::Rectangle<int> getBounds() const override { return bounds; }

        // Keeps the base class's other overloads visible, as JUCE's own peers do (GCC's -Woverloaded-virtual).
        using juce::ComponentPeer::globalToLocal;
        using juce::ComponentPeer::localToGlobal;
        juce::Point<float> localToGlobal (juce::Point<float> p) override { return p + bounds.getPosition().toFloat(); }
        juce::Point<float> globalToLocal (juce::Point<float> p) override { return p - bounds.getPosition().toFloat(); }
        void setMinimised (bool) override {}
        bool isMinimised() const override { return false; }
        bool isShowing() const override { return true; }
        void setFullScreen (bool shouldBe) override { fullScreen = shouldBe; } // maximized, as a window says it is
        bool isFullScreen() const override { return fullScreen; }
        void setIcon (const juce::Image&) override {}

        // A frame of the display, which a window on a screen gets from it: what follows the frames (a playhead while the
        // song plays) moves to where it is at that time, in seconds.
        void showFrame (double seconds) { callVBlankListeners (seconds); }

        // As a window on a Linux screen answers: not where another of the program's windows lies in front of it, though that
        // one lets the mouse through, as the image of what is dragged does (DraggedImageWindow). That kind alone counts here:
        // a test's own windows all lie at one place, on no screen.
        bool contains (juce::Point<int> p, bool) const override
        {
            if (! bounds.withZeroOrigin().contains (p))
                return false;

            const auto& desktop = juce::Desktop::getInstance();

            for (int i = desktop.getNumComponents(); --i >= 0 && desktop.getComponent (i) != &component;)
            {
                const auto* front = desktop.getComponent (i);
                bool takesMouse = true, childrenTakeMouse = true;
                front->getInterceptsMouseClicks (takesMouse, childrenTakeMouse);

                if (! takesMouse && ! childrenTakeMouse && front->isVisible()
                    && front->getScreenBounds().contains (p + bounds.getPosition()))
                    return false;
            }

            return true;
        }

        OptionalBorderSize getFrameSizeIfPresent() const override { return OptionalBorderSize (juce::BorderSize<int>()); }

        // Deprecated on Linux in favour of the one above, but still to be implemented.
        JUCE_BEGIN_IGNORE_DEPRECATION_WARNINGS
        juce::BorderSize<int> getFrameSize() const override { return {}; }
        JUCE_END_IGNORE_DEPRECATION_WARNINGS

        bool setAlwaysOnTop (bool) override { return true; }
        void toFront (bool) override {}
        void toBehind (juce::ComponentPeer*) override {}
        bool isFocused() const override { return true; }
        void grabFocus() override {}
        void repaint (const juce::Rectangle<int>& area) override { repainted.add (area); }
        void performAnyPendingRepaintsNow() override {}
        void setAlpha (float) override {}
        juce::StringArray getAvailableRenderingEngines() override { return { "Software Renderer" }; }
        void textInputRequired (juce::Point<int>, juce::TextInputTarget&) override {}

        juce::RectangleList<int> repainted;

    private:
        juce::Rectangle<int> bounds;
        bool fullScreen = false;
    };
} // namespace

ScopedDisplay::ScopedDisplay()
{
    if (! displays.displays.isEmpty())
        return;

    juce::Displays::Display screen;
    screen.isMain = true;
    screen.logicalBounds = screen.userBounds = { 0.0f, 0.0f, 1920.0f, 1080.0f };
    screen.physicalBounds = { 0, 0, 1920, 1080 };
    screen.scale = 1.0;
    screen.dpi = 96.0;
    displays.displays.add (screen);
    added = true;
}

ScopedDisplay::~ScopedDisplay()
{
    if (added)
        displays.displays.clear();
}

TestWindow::TestWindow (juce::Component& content, int width, int height)
{
    setTitle ("Test window");
    setOpaque (true);
    setBounds (0, 0, width, height);
    addAndMakeVisible (content);
    content.setBounds (getLocalBounds());
    setVisible (true);
    addToDesktop (0);

    // The pointer nowhere in the window as it opens. JUCE's mouse keeps where the last event put the pointer and the peer it
    // came through, checked only by its address: a window opened where an earlier test's closed one's peer was takes that
    // place as the pointer's, and the first move JUCE makes up after a component of it moves or shows enters what is there.
    // An overlay scroll bar there faded in, during a test that counts what repaints. JUCE workaround T9
    // (docs/juce-workarounds.md).
    if (auto* peer = getPeer())
        peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, { -10000.0f, -10000.0f }, {},
                                juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                juce::Time::currentTimeMillis());
}

TestWindow::~TestWindow()
{
    removeFromDesktop();
}

DraggedImageWindow::DraggedImageWindow()
{
    window.setInterceptsMouseClicks (false, false);
    window.setVisible (false);
}

juce::ComponentPeer* createHeadlessPeer (juce::Component& component, const juce::DesktopWindowOptions& options)
{
    return new HeadlessPeer (component, options);
}

juce::ComponentPeer* TestWindow::createNewPeer (const juce::DesktopWindowOptions& options)
{
    return new HeadlessPeer (*this, options);
}

void TestWindow::pressKey (const juce::KeyPress& key)
{
    if (auto* peer = getPeer())
        peer->handleKeyPress (key);
}

void TestWindow::keyGoesDown()
{
    if (auto* peer = getPeer())
        peer->handleKeyUpOrDown (true);
}

void TestWindow::releaseKeys()
{
    if (auto* peer = getPeer())
        peer->handleKeyUpOrDown (false);
}

void TestWindow::showFrame (double seconds)
{
    if (auto* peer = dynamic_cast<HeadlessPeer*> (getPeer()))
        peer->showFrame (seconds);
}

juce::Image TestWindow::paintEverything (const juce::ImageType& renderer)
{
    return createComponentSnapshot (getLocalBounds(), true, 1.0f, renderer);
}

void TestWindow::paint (juce::Graphics& g)
{
    // All of it, as JUCE asks of an opaque component: its snapshot is made without clearing it first
    // (Component::createComponentSnapshot()), so what the content leaves unpainted, a rounded corner's pixels, would be
    // whatever that memory held, in a release build often the last picture's (Linux CI, 2026-11-11).
    g.fillAll (juce::Colours::black);
}

juce::RectangleList<int> TestWindow::takeRepaintedArea()
{
    if (auto* peer = dynamic_cast<HeadlessPeer*> (getPeer()))
        return std::exchange (peer->repainted, {});

    return {};
}

void TestWindow::resized()
{
    if (auto* content = getChildComponent (0))
        content->setBounds (getLocalBounds());
}

double getMarkContrast (juce::Component& root, juce::Component& mark)
{
    constexpr float scale = 2.0f;
    const auto picture = root.createComponentSnapshot (root.getLocalBounds(), true, scale);
    const auto area = (root.getLocalArea (&mark, mark.getLocalBounds()).toFloat() * scale).toNearestInt();
    const auto background = picture.getPixelAt (area.getX() + 1, area.getCentreY());
    auto most = 1.0;

    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            most = std::max (most, ui::getContrastRatio (picture.getPixelAt (x, y), background));

    return most;
}

LitLightReading readLitLight (juce::Component& root, juce::Component& lamp)
{
    constexpr float scale = 2.0f;
    const auto picture = root.createComponentSnapshot (root.getLocalBounds(), true, scale);
    const auto bounds = root.getLocalArea (&lamp, lamp.getLocalBounds()).toFloat();
    const auto disc = root.getLocalArea (&lamp, ui::getSwitchKey (lamp.getLocalBounds())).toFloat() * scale;
    const auto area = (bounds * scale).toNearestInt();
    const auto background = picture.getPixelAt (area.getX() + 1, area.getCentreY());
    const auto radius = disc.getWidth() / 2.0f;
    LitLightReading reading;
    reading.needed = juce::roundToInt (juce::MathConstants<float>::pi * disc.getWidth() / 2.0f);

    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            if (disc.getCentre().getDistanceFrom ({ (float) x + 0.5f, (float) y + 0.5f }) <= radius
                && ui::getContrastRatio (picture.getPixelAt (x, y), background) >= 3.0)
                ++reading.readable;

    return reading;
}

void checkChildrenApart (juce::Component& parent)
{
    std::vector<phazite::ui::DeviceLayout::InCorner> inCorners;

    if (const auto* editor = dynamic_cast<const phazite::ui::DeviceEditorBase*> (&parent))
    {
        for (int v = 0; v < editor->getNumViews(); ++v)
            for (const auto& inCorner : editor->getViewLayout (v).getPartsInCorners())
                inCorners.push_back (inCorner);

        if (const auto* corner = editor->getCorner())
            for (const auto& inCorner : corner->getPartsInCorners())
                inCorners.push_back (inCorner);
    }

    checkChildrenApart (parent, inCorners);
}

void checkChildrenApart (juce::Component& parent, const std::vector<phazite::ui::DeviceLayout::InCorner>& inCorners)
{
    CAPTURE (parent.getTitle().toStdString());
    juce::Array<juce::Component*> shown;

    // A part placed in the room another leaves: the one pair that may overlap, where the one in front lies inside the room the
    // other declares and is drawn after it.
    const auto inItsCorner = [&parent, &inCorners] (const juce::Component& a, const juce::Component& b)
    {
        for (const auto& inCorner : inCorners)
        {
            const auto* front = &a == inCorner.host ? &b : &a;

            if ((&a == inCorner.host || &b == inCorner.host) && front == inCorner.front)
            {
                CHECK (inCorner.room.contains (front->getBounds()));
                CHECK (parent.getIndexOfChildComponent (front) > parent.getIndexOfChildComponent (inCorner.host));
                return true;
            }
        }

        return false;
    };

    for (auto* child : parent.getChildren())
        if (child->isVisible() && ! child->getBounds().isEmpty())
            shown.add (child);

    for (int i = 0; i < shown.size(); ++i)
    {
        CAPTURE (shown[i]->getTitle().toStdString());
        CHECK (parent.getLocalBounds().contains (shown[i]->getBounds()));

        for (int j = i + 1; j < shown.size(); ++j)
        {
            CAPTURE (shown[j]->getTitle().toStdString());

            if (! inItsCorner (*shown[i], *shown[j]))
                CHECK_FALSE (shown[i]->getBounds().intersects (shown[j]->getBounds()));
        }
    }
}

juce::StringArray findCutControls (juce::Component& within)
{
    juce::StringArray cut;

    for (auto* control : findAll<juce::Component> (within))
    {
        const auto isControl = control->getWantsKeyboardFocus() || dynamic_cast<juce::Button*> (control) != nullptr
                               || dynamic_cast<juce::Slider*> (control) != nullptr || dynamic_cast<juce::ComboBox*> (control) != nullptr
                               || dynamic_cast<juce::TextEditor*> (control) != nullptr || dynamic_cast<juce::Label*> (control) != nullptr;

        if (! control->isShowing() || ! isControl || control == &within
            || dynamic_cast<juce::ComboBox*> (control->getParentComponent()) != nullptr)
            continue;

        // Whole inside each component that holds it, up to within.
        auto whole = true;

        for (auto* holder = control->getParentComponent(); holder != nullptr && whole; holder = holder->getParentComponent())
        {
            whole = holder->getLocalBounds().contains (holder->getLocalArea (control, control->getLocalBounds()));

            if (holder == &within)
                break;
        }

        if (! whole)
        {
            const auto* label = dynamic_cast<juce::Label*> (control);
            cut.add (control->getTitle().isNotEmpty() ? control->getTitle()
                     : label != nullptr               ? label->getText().quoted()
                                                      : juce::String ("(untitled)"));
        }
    }

    return cut;
}

void forEveryPage (ui::DeviceLayout& layout, const std::function<void()>& look)
{
    const auto shownPage = layout.getShownPage();

    for (int page = 0; page < std::max (1, layout.getNumPages()); ++page)
    {
        layout.showPage (page);
        look();

        for (int column = 0; column < layout.getNumColumns(); ++column)
        {
            const auto shown = layout.getShownPart (column);
            auto* content = layout.getContent (column, shown);

            if (! layout.usesTabs (column) || content == nullptr || ! content->isShowing())
                continue;

            for (int part = 0; part < layout.getNumParts (column); ++part)
            {
                layout.showPart (column, part);
                look();
            }

            layout.showPart (column, shown);
        }
    }

    layout.showPage (shownPage);
}

void forEveryView (ui::DeviceEditorBase& editor, const std::function<void()>& look)
{
    auto* modes = editor.getModeTabs();
    const auto modeShown = editor.getShownMode();
    const auto shown = editor.getShownView();

    const auto showMode = [&editor, modes] (int mode)
    {
        auto& tab = modes->getTab (mode);
        REQUIRE (tab.onClick != nullptr);
        tab.onClick();
        dispatchPendingMessages();
        REQUIRE (editor.getShownMode() == mode);
    };

    for (int mode = 0; mode < (modes != nullptr ? modes->getNumTabs() : 1); ++mode)
    {
        if (modes != nullptr)
            showMode (mode);

        // The views of the mode shown: a view of another mode doesn't show.
        for (int view = 0; view < editor.getNumViews(); ++view)
        {
            editor.showView (view);

            if (editor.getShownView() == view)
                forEveryPage (editor.getLayout(), look);
        }
    }

    if (modes != nullptr)
        showMode (modeShown);

    editor.showView (shown);
}

AppLook::AppLook()
    : look (std::make_unique<ui::LookAndFeel>())
{
    juce::LookAndFeel::setDefaultLookAndFeel (look.get());
}

AppLook::~AppLook()
{
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

// JUCE's cache of typefaces is emptied as the look is set and unset: a case before may have filled it with the system's font for
// the same family and style.
AppFontLook::AppFontLook()
    : look (std::make_unique<ui::LookAndFeel> (
          getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("resources/fonts/Inter")))
{
    REQUIRE (look->hasInter());
    juce::LookAndFeel::setDefaultLookAndFeel (look.get());
    juce::Typeface::clearTypefaceCache();
}

AppFontLook::~AppFontLook()
{
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    juce::Typeface::clearTypefaceCache();
}

juce::StringArray findCutWords (juce::Component& within)
{
    juce::StringArray cut;

    for (auto* label : findAll<juce::Label> (within))
    {
        if (! label->isShowing() || label->getText().isEmpty() || dynamic_cast<juce::ComboBox*> (label->getParentComponent()) != nullptr)
            continue;

        // Wider, squeezed as far as the label squeezes its words, than what its border leaves of it, on a label one line tall (a
        // taller one breaks its words into lines).
        const auto font = label->getFont();
        const auto room = label->getBorderSize().subtractedFrom (label->getLocalBounds());
        const auto width = juce::GlyphArrangement::getStringWidth (font, label->getText());

        if (room.getHeight() < 2 * juce::roundToInt (font.getHeight())
            && width * label->getMinimumHorizontalScale() > (float) room.getWidth())
            cut.add (label->getText().quoted());
    }

    return cut;
}

juce::StringArray findCutOnEveryPage (juce::Component& editor, ui::DeviceLayout& layout)
{
    juce::StringArray cut;
    forEveryPage (layout, [&] { cut.addArray (findCutControls (editor)); });
    cut.removeDuplicates (false);
    return cut;
}

namespace
{
    // A software renderer that notes the height of the font of each run of letters it draws. JUCE workaround T13
    // (docs/juce-workarounds.md).
    class FontHeightRecorder final : public juce::LowLevelGraphicsSoftwareRenderer
    {
    public:
        FontHeightRecorder (const juce::Image& image, std::set<float>& h)
            : juce::LowLevelGraphicsSoftwareRenderer (image),
              heights (h)
        {
        }

        void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> positions,
                         const juce::AffineTransform& transform) override
        {
            if (! glyphs.empty())
                heights.insert (getFont().getHeight());

            juce::LowLevelGraphicsSoftwareRenderer::drawGlyphs (glyphs, positions, transform);
        }

    private:
        std::set<float>& heights;
    };
} // namespace

std::set<float> findFontHeights (juce::Component& component)
{
    std::set<float> heights;
    const juce::Image image (juce::Image::ARGB, std::max (1, component.getWidth()), std::max (1, component.getHeight()), true,
                             juce::SoftwareImageType());
    FontHeightRecorder recorder (image, heights);
    juce::Graphics g (recorder);
    component.paintEntireComponent (g, false);
    return heights;
}

//==============================================================================
Mouse::Mouse (juce::Component& c)
    : relativeTo (c)
{
}

void Mouse::send (juce::Point<int> where, juce::ModifierKeys mods)
{
    auto* peer = relativeTo.getPeer();
    jassert (peer != nullptr); // the component isn't in a TestWindow

    if (peer == nullptr)
        return;

    position = where;
    time += interval; // milliseconds after the event before

    // As the platform code does before it passes an event on.
    juce::ModifierKeys::currentModifiers = mods;
    peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse,
                            peer->getComponent().getLocalPoint (&relativeTo, where).toFloat(), mods,
                            juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation, time);

    // A drag's auto-repeat (juce::Desktop::beginDragAutoRepeat(), which the editors start so that they go on scrolling while
    // the mouse rests past an edge) repeats it at the real pointer's position, wherever that is on the screen, while a test
    // waits with the button down. Tests move the mouse themselves. JUCE workaround T4 (docs/juce-workarounds.md).
    juce::Desktop::getInstance().beginDragAutoRepeat (0);
}

void Mouse::press (juce::Point<int> where, juce::ModifierKeys mods)
{
    // A press outside the window would reach nothing (drags may leave it).
    if (auto* peer = relativeTo.getPeer())
        CHECK_MESSAGE (peer->getComponent().getLocalBounds().contains (peer->getComponent().getLocalPoint (&relativeTo, where)),
                       "the mouse is pressed outside the test window");

    // The pointer gets there first, as a real one does.
    keys = mods.withoutMouseButtons();
    send (where, keys);
    button = mods.isAnyMouseButtonDown() ? mods.withOnlyMouseButtons() : juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    send (where, keys.withFlags (button.getRawFlags()));
}

void Mouse::dragTo (juce::Point<int> where)
{
    send (where, keys.withFlags (button.getRawFlags()));
}

void Mouse::holdKeys (juce::ModifierKeys mods)
{
    keys = mods.withoutMouseButtons();
}

void Mouse::release()
{
    button = {};
    const ScopedDisplay display; // a drag let go fades its image out on its display
    send (position, keys);
    keys = {};
    juce::ModifierKeys::currentModifiers = {};
}

void Mouse::click (juce::Point<int> where, juce::ModifierKeys mods)
{
    press (where, mods);
    release();
    pause();
}

void Mouse::doubleClick (juce::Point<int> where, juce::ModifierKeys mods)
{
    press (where, mods);
    release();
    press (where, mods);
    release();
    pause();
}

void Mouse::moveTo (juce::Point<int> where)
{
    send (where, keys);
}

void Mouse::wheel (juce::Point<int> where, float deltaY, juce::ModifierKeys mods)
{
    auto* peer = relativeTo.getPeer();
    jassert (peer != nullptr);

    if (peer == nullptr)
        return;

    position = where;
    time += interval;
    juce::ModifierKeys::currentModifiers = mods.withoutMouseButtons();

    juce::MouseWheelDetails details {};
    details.deltaY = deltaY;
    peer->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse,
                            peer->getComponent().getLocalPoint (&relativeTo, where).toFloat(), time, details);
    juce::ModifierKeys::currentModifiers = {};
}

void Mouse::scroll (juce::Point<int> where, float deltaX, float deltaY, juce::ModifierKeys mods, bool inertial)
{
    auto* peer = relativeTo.getPeer();
    jassert (peer != nullptr);

    if (peer == nullptr)
        return;

    position = where;
    time += interval;
    juce::ModifierKeys::currentModifiers = mods.withoutMouseButtons();

    juce::MouseWheelDetails details {};
    details.deltaX = deltaX;
    details.deltaY = deltaY;
    details.isSmooth = true;
    details.isInertial = inertial;
    peer->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse,
                            peer->getComponent().getLocalPoint (&relativeTo, where).toFloat(), time, details);
    juce::ModifierKeys::currentModifiers = {};
}

void Mouse::pinch (juce::Point<int> where, float scaleFactor)
{
    auto* peer = relativeTo.getPeer();
    jassert (peer != nullptr);

    if (peer == nullptr)
        return;

    position = where;
    time += interval;
    peer->handleMagnifyGesture (juce::MouseInputSource::InputSourceType::mouse,
                                peer->getComponent().getLocalPoint (&relativeTo, where).toFloat(), time, scaleFactor);
}

void Mouse::pause()
{
    time += juce::MouseEvent::getDoubleClickTimeout() + 100;
}
} // namespace phazite::test

//==============================================================================
#if JUCE_WINDOWS
// Windows' header comes last, so that its macros reach nothing above. It is included as JUCE includes it
// (juce_BasicNativeHeaders.h): without min and max macros, and without warnings of its own.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
JUCE_BEGIN_IGNORE_WARNINGS_LEVEL_MSVC (0, 4201)
#include <windows.h>
JUCE_END_IGNORE_WARNINGS_MSVC

namespace phazite::test
{
namespace
{
    // InternalMessageQueue::customMessageID, juce_Messaging_windows.cpp. JUCE workaround T1 (docs/juce-workarounds.md).
    constexpr UINT jucesWakeUp = WM_USER + 123;
} // namespace

std::jthread queueWithoutWakeUp (int delayMilliseconds)
{
    // Into the empty queue, this message's post sends a wake-up (if another thread's message got in first, that
    // thread's comes instead, a moment later)...
    dispatchPendingMessages();
    juce::MessageManager::callAsync ([] {});

    // ...which is taken back...
    MSG wakeUp {};
    const auto start = juce::Time::getMillisecondCounter();

    while (! PeekMessageW (&wakeUp, nullptr, jucesWakeUp, jucesWakeUp, PM_REMOVE))
    {
        REQUIRE_MESSAGE (juce::Time::getMillisecondCounter() - start < (juce::uint32) hangTimeout,
                         "no WM_USER + 123 for JUCE's queue: if juce_Messaging_windows.cpp changed it, change this");
        juce::Thread::sleep (1);
    }

    // ...and posted again later, from a thread of its own. Until then no post sends one: the queue isn't empty.
    return std::jthread (
        [window = wakeUp.hwnd, delayMilliseconds]
        {
            juce::Thread::sleep (delayMilliseconds);
            PostMessageW (window, jucesWakeUp, 0, 0);
        });
}
} // namespace phazite::test
#endif
