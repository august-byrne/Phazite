// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window's content built as the app builds it (Main.cpp and MainWindow), without a screen: the session, the
// services, AppShell and the commands, in the app's order. Nothing here may open a dialog, popup or window (the palette,
// the plug-in picker, New, Open or Save As), as a machine may have no display; but for the panels' own windows, whose tests
// are left out there.
#include "AppScreen.h"
#include "ButtonIntentWalk.h"
#include "GoldenFiles.h"
#include "HelperWindows.h"
#include "InstrumentFiles.h"
#include "NotesScreen.h"
#include "PaintCheck.h"
#include "RepresentativeSong.h"
#include "SandboxedPlugins.h"
#include "SharedNotes.h"
#include "TestClips.h"
#include "TestPlugin.h"
#include "UndoCheck.h"
#include "devices/sampler/Sampler.h"
#include "player/devices/InstrumentLoads.h"
#include "services/Library.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/commands/CommandRegistry.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/SamplerInstrumentModel.h"
#include "song/devices/internal/DeviceHandle.h"
#include "song/mixer/internal/Freeze.h"
#include "song/mixer/internal/Mixer.h"
#include "song/project/internal/ProjectContext.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/browser/Browser.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ViewTitle.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/InputGate.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/input/KeyboardLayout.h"
#include "ui/input/Keymap.h"
#include "ui/input/LibraryDrag.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixCheckView.h"
#include "ui/mixer/MixerView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/Playlist.h"
#include "ui/project/ProjectView.h"
#include "ui/shell/ActivityBar.h"
#include "ui/shell/PanelLayout.h"
#include "ui/shell/ProgressPanel.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/versions/VersionsView.h"

#include <PhaziteText/app.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <typeinfo>
#include <utility>
#include <vector>

#if defined(__GNUG__)
 #include <cxxabi.h>
#endif

namespace
{
using Screen = phazite::test::AppScreen;

// What a part of the window takes of it: a divider takes drags a little way into the cards beside it, over their edges, on
// purpose (PanelDivider::place()), so it takes its gap alone.
juce::Rectangle<int> getTakenArea (const juce::Component& part)
{
    const auto bounds = part.getBounds();

    if (dynamic_cast<const phazite::ui::PanelDivider*> (&part) == nullptr)
        return bounds;

    return bounds.getWidth() < bounds.getHeight() ? bounds.reduced (phazite::ui::Shell::dividerGrab, 0)
                                                  : bounds.reduced (0, phazite::ui::Shell::dividerGrab);
}

// The window's parts, as checkChildrenApart() checks them, except the panels' buttons (maximize, a window of its own,
// hide), which sit in their panel's top right corner on purpose: each lies inside a panel; and what lies over them all
// and takes no clicks, the panels' cards' corners and edges (ui::PanelCards).
void checkPartsApart (juce::Component& shell)
{
    juce::Array<juce::Component*> parts, cornerButtons;

    for (auto* child : shell.getChildren())
    {
        bool takesClicks = true, childrenTakeClicks = true;
        child->getInterceptsMouseClicks (takesClicks, childrenTakeClicks);

        if (child->isVisible() && ! child->getBounds().isEmpty() && (takesClicks || childrenTakeClicks))
            (child->getTitle() == "Panel buttons" ? cornerButtons : parts).add (child);
    }

    for (int i = 0; i < parts.size(); ++i)
    {
        CAPTURE (parts[i]->getTitle().toStdString());
        CHECK (shell.getLocalBounds().contains (parts[i]->getBounds()));

        for (int j = i + 1; j < parts.size(); ++j)
        {
            CAPTURE (parts[j]->getTitle().toStdString());
            CHECK_FALSE (getTakenArea (*parts[i]).intersects (getTakenArea (*parts[j])));
        }
    }

    for (auto* button : cornerButtons)
    {
        CAPTURE (button->getTitle().toStdString());
        CHECK (std::any_of (parts.begin(), parts.end(),
                            [button] (juce::Component* part) { return part->getBounds().contains (button->getBounds()); }));
    }
}

// What a walk of the window found that a user can't use alone: controls a screen reader has no name or role for, and
// controls that don't explain themselves in the hint bar (with a tooltip or a description); each by the titles of the
// components it is in.
struct Unexplained
{
    juce::StringArray nameless, silent;
};

// A component's class, as it is written: GCC and Clang give typeid's name mangled, MSVC as written.
juce::String getClassName (const juce::Component& c)
{
    const char* name = typeid (c).name();

#if defined(__GNUG__)
    int status = 0;

    if (char* written = abi::__cxa_demangle (name, nullptr, nullptr, &status); written != nullptr)
    {
        const juce::String result (written);
        std::free (written);
        return result;
    }
#endif

    return name;
}

// Walks what shows of a component: each visible control (a button, slider, combo box or text field, whose own parts, a
// slider's text box say, are its) and each component that takes the keyboard (which Narrator moves to). A list's scroll
// bar is the list's.
void walkControls (juce::Component& c, const juce::String& path, Unexplained& found)
{
    if (! c.isVisible() || dynamic_cast<juce::ScrollBar*> (&c) != nullptr)
        return;

    const auto here = path + " > " + (c.getTitle().isNotEmpty() ? c.getTitle() : getClassName (c));
    const auto isControl = dynamic_cast<juce::Button*> (&c) != nullptr || dynamic_cast<juce::Slider*> (&c) != nullptr
                           || dynamic_cast<juce::ComboBox*> (&c) != nullptr || dynamic_cast<juce::TextEditor*> (&c) != nullptr;

    if (isControl || c.getWantsKeyboardFocus())
    {
        const auto handler = c.isAccessible() ? c.createAccessibilityHandler() : nullptr;

        if (handler == nullptr || handler->getTitle().trim().isEmpty() || handler->getRole() == juce::AccessibilityRole::ignored)
            found.nameless.addIfNotAlreadyThere (here);
    }

    if (! isControl)
    {
        for (auto* child : c.getChildren())
            walkControls (*child, here, found);

        return;
    }

    auto* client = dynamic_cast<juce::TooltipClient*> (&c);

    if ((client == nullptr || client->getTooltip().isEmpty()) && c.getDescription().isEmpty())
        found.silent.addIfNotAlreadyThere (here);
}

constexpr const char* aboutTheAppCatalogue =
    "# The commands Phazite registers before the main window's own (app.quit, options.*, input.computerKeyboard, the keymaps "
    "and themes, view.interface*, view.fullScreen, view.hoverHelp, help.welcome and help.phaziteSounds, which come after these), "
    "in order, with their keys as Windows and Linux write them, and whether they get the plug-ins' states first (plugin-states, "
    "or plugin-states-when for what is selected). Regenerate with PHAZITE_UPDATE_GOLDEN=1 (CLAUDE.md).";
} // namespace

TEST_CASE ("The window's content works without a screen: a project opens, the panels and layouts change, and commands are found")
{
    Screen screen;

    // No recent projects: the first start makes an untitled project, with no tracks.
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    REQUIRE (findSong (screen.session.getContext()) != nullptr);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.session.getProject()->hasUnsavedChanges());

    // At the smallest size the window can be (MainWindow's resize limits), at a large screen's, and at the size it opens at.
    for (const auto& size : { juce::Point<int> (800, 500), juce::Point<int> (1920, 1080), juce::Point<int> (1280, 800) })
    {
        CAPTURE (size.toString().toStdString());
        screen.window.setSize (size.x, size.y);

        for (const auto* id :
             { "view.toggleLeftPanel", "view.toggleLeftPanel", "view.toggleInspector", "view.toggleInspector",   "view.pianoRoll",
               "view.devices",         "view.mixer",           "view.playlist",        "view.toggleEditor",      "view.toggleEditor",
               "view.toggleSong",      "view.toggleSong",      "view.maximizeEditor",  "view.maximizeLeftPanel", "view.maximizeLeftPanel",
               "view.maximizePanel",   "view.maximizePanel",   "view.layoutBeat",      "view.layoutMix",         "view.layoutFull" })
        {
            INFO ("after " << id);
            CHECK (screen.registry.invoke (id));
            phazite::test::dispatchPendingMessages();
            checkPartsApart (screen.shell);
        }
    }

    CHECK (screen.window.paintEverything().isValid());

    // By default the whole song in the upper panel, as tabs anyone can see, and the selection in the lower panel under it.
    // Automation has no tab: it is edited in its lanes in the playlist.
    auto* song = dynamic_cast<juce::TabbedComponent*> (phazite::test::findComponentWithTitle (screen.shell, "Upper panel"));
    REQUIRE (song != nullptr);
    CHECK (song->getTabNames() == juce::StringArray { "Playlist", "Mixer" });
    auto* dock = dynamic_cast<juce::TabbedComponent*> (
        phazite::test::findComponentWithTitle (screen.shell.getPanel (phazite::ui::Panel::editor), "Lower panel"));
    REQUIRE (dock != nullptr);
    CHECK (dock->getTabNames() == juce::StringArray { "Piano roll", "Devices" });

    // F9's command shows the mixer in the centre, F5's the playlist again; the Mix layout shows the mixer over the
    // selected track's devices.
    REQUIRE (screen.registry.invoke ("view.mixer"));
    CHECK (song->getCurrentTabName() == juce::String ("Mixer"));
    REQUIRE (screen.registry.invoke ("view.playlist"));
    CHECK (song->getCurrentTabName() == juce::String ("Playlist"));
    REQUIRE (screen.registry.invoke ("view.layoutMix"));
    CHECK (song->getCurrentTabName() == juce::String ("Mixer"));
    CHECK (dock->getCurrentTabName() == juce::String ("Devices"));
    REQUIRE (screen.registry.invoke ("view.layoutFull"));
    CHECK (song->getCurrentTabName() == juce::String ("Playlist"));

    const auto found = screen.registry.search ("mixer");
    REQUIRE_FALSE (found.isEmpty());
    CHECK (found.getFirst()->id == "view.mixer");

    // Its first save goes where the save dialog says (here, what it suggests).
    const auto* save = screen.registry.find ("project.save");
    REQUIRE (save != nullptr);
    CHECK (save->isEnabled());
    REQUIRE (screen.registry.invoke ("project.save"));
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); })); // copied in the background
    CHECK (screen.session.getProject()->getFile() == screen.temp.folder.getChildFile ("Projects/Untitled/Untitled.phazite"));
    CHECK_FALSE (screen.session.getProject()->hasUnsavedChanges());
}

TEST_CASE ("The inspector's title is laid out as the browser's: as far in, as tall, in the same text, its X where their actions are")
{
    // The owner, 2026-11-19: "the right wing (inspector) doesn't have the same padding/spacing for its header elements as every
    // other panel". Its title was its own label, larger and lower, its name further in.
    namespace SideBar = phazite::ui::SideBar;
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();

    const auto titleOf = [] (juce::Component& view) -> phazite::ui::ViewTitle*
    {
        for (auto* title : phazite::test::findAll<phazite::ui::ViewTitle> (view))
            if (title->isShowing())
                return title;

        return nullptr;
    };

    auto* inspector = phazite::test::findAll<phazite::ui::Inspector> (screen.shell).getFirst();
    auto* browser = phazite::test::findAll<phazite::ui::Browser> (screen.shell).getFirst();
    REQUIRE (inspector != nullptr);
    REQUIRE (browser != nullptr);
    REQUIRE (inspector->isShowing());
    REQUIRE (browser->isShowing());
    auto* inspectorTitle = titleOf (*inspector);
    auto* browserTitle = titleOf (*browser);
    REQUIRE (inspectorTitle != nullptr);
    REQUIRE (browserTitle != nullptr);

    // Each along its view's top from its left edge, as tall: its name drawn as far in, in the same text (ViewTitle).
    const auto inView = [] (juce::Component& title, juce::Component& view) { return view.getLocalArea (&title, title.getLocalBounds()); };
    CHECK (inView (*inspectorTitle, *inspector).getTopLeft() == inView (*browserTitle, *browser).getTopLeft());
    CHECK (inspectorTitle->getHeight() == browserTitle->getHeight());
    CHECK (inspectorTitle->getHeight() == SideBar::titleHeight);

    // Its X as big as the browser's actions, as far from the edge, in the middle of the title's height.
    juce::Component* inspectorHide = nullptr;

    for (auto* buttons : phazite::test::findAll<phazite::ui::PanelButtons> (screen.shell))
        if (buttons->isShowing() && inspector->getScreenBounds().contains (buttons->getScreenBounds()))
            inspectorHide = phazite::test::findComponentWithTitle (*buttons, "Hide");

    REQUIRE (inspectorHide != nullptr);
    const auto x = inspectorHide->getScreenBounds();
    const auto titleBounds = inspectorTitle->getScreenBounds();
    CHECK (x.getWidth() == SideBar::actionSize);
    CHECK (x.getHeight() == SideBar::actionSize);
    CHECK (x.getRight() == inspector->getScreenBounds().getRight() - SideBar::titlePadding);
    CHECK (x.getCentreY() == titleBounds.getCentreY());
    CHECK (titleBounds.getRight() <= x.getX());
}

TEST_CASE ("The lower panel's corner maximizes and hides it, as VS Code's panel's; the inspector's X hides it; the other "
           "panels have no buttons there")
{
    using phazite::ui::Panel;
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();

    auto& browser = screen.shell.getPanel (Panel::left);
    auto& song = screen.shell.getPanel (Panel::song);
    auto& editor = screen.shell.getPanel (Panel::editor);
    auto& inspector = screen.shell.getPanel (Panel::inspector);

    // The buttons in a panel's top right corner: the lower panel's and the inspector's only.
    const auto cornerOf = [&screen] (juce::Component& panel) -> juce::Component*
    {
        for (auto* buttons : phazite::test::findAll<phazite::ui::PanelButtons> (screen.shell))
            if (buttons->isShowing() && panel.getScreenBounds().contains (buttons->getScreenBounds()))
                return buttons;

        return nullptr;
    };

    for (auto* panel : { &browser, &song })
        CHECK (cornerOf (*panel) == nullptr);

    REQUIRE (cornerOf (editor) != nullptr);
    REQUIRE (cornerOf (inspector) != nullptr);

    const auto clickIn = [&cornerOf] (juce::Component& panel, const juce::String& title)
    {
        auto* corner = cornerOf (panel);
        REQUIRE (corner != nullptr);
        auto* button = phazite::test::findComponentWithTitle (*corner, title);
        REQUIRE (button != nullptr);
        phazite::test::Mouse mouse (*button);
        mouse.click (button->getLocalBounds().getCentre());
        phazite::test::dispatchPendingMessages();
    };

    const auto click = [&clickIn, &editor] (const juce::String& title) { clickIn (editor, title); };

    for (auto* panel : { &browser, &song, &editor, &inspector })
        CHECK (panel->isShowing());

    const auto browserWidth = browser.getWidth(), editorHeight = editor.getHeight(), songHeight = song.getHeight();

    // Its Maximize: it fills the window between the bars, the other panels out of sight, and its first button restores
    // them, as they were.
    click ("Maximize");
    // Beside the activity bar's card, with the cards' gaps from the window's sides and between them.
    CHECK (editor.getWidth() == screen.shell.getWidth() - phazite::ui::Shell::activityBarWidth - 3 * phazite::ui::Shell::cardGap);
    CHECK_FALSE (browser.isShowing());
    CHECK_FALSE (song.isShowing());
    CHECK_FALSE (inspector.isShowing());
    CHECK (phazite::getCurrentName (*screen.registry.find ("view.maximizeEditor")) == juce::String ("Restore the Panels"));
    checkPartsApart (screen.shell);
    click ("Restore the panels");
    CHECK (browser.isShowing());
    CHECK (song.isShowing());
    CHECK (inspector.isShowing());
    CHECK (browser.getWidth() == browserWidth);
    CHECK (editor.getHeight() == editorHeight);

    // Its X hides it, giving the upper panel the centre; its command shows it again and names what it does.
    click ("Hide");
    CHECK_FALSE (editor.isShowing());
    CHECK (song.getHeight() > songHeight);
    CHECK (phazite::getCurrentName (*screen.registry.find ("view.toggleEditor")) == juce::String ("Show the Lower Panel"));
    REQUIRE (screen.registry.invoke ("view.toggleEditor"));
    CHECK (editor.isShowing());
    CHECK (editor.getHeight() == editorHeight);

    // The inspector's X, alone at the right end of its title (which stops short of it), hides it, as its command and its
    // switch in the title bar do; they show it again (2026-11-07).
    auto* inspectorCorner = cornerOf (inspector);
    REQUIRE (inspectorCorner != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*inspectorCorner, "Maximize") == nullptr);
    CHECK (inspectorCorner->getScreenBounds().getRight() == inspector.getScreenBounds().getRight() - phazite::ui::Space::xs);

    for (auto* label : phazite::test::findAll<juce::Label> (inspector))
        if (label->isShowing())
            CHECK_FALSE (label->getScreenBounds().intersects (inspectorCorner->getScreenBounds()));

    clickIn (inspector, "Hide");
    CHECK_FALSE (inspector.isShowing());
    CHECK (phazite::getCurrentName (*screen.registry.find ("view.toggleInspector")) == juce::String ("Show the Inspector"));
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    CHECK (inspector.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    CHECK_FALSE (inspector.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    CHECK (inspector.isShowing());

    // In a window of its own, it has no X: closing the window puts it back.
    screen.shell.setDetached (Panel::inspector, true);
    phazite::test::dispatchPendingMessages();
    CHECK (cornerOf (inspector) == nullptr);
    screen.shell.setDetached (Panel::inspector, false);
    phazite::test::dispatchPendingMessages();
    CHECK (cornerOf (inspector) != nullptr);

    // A divider dragged sizes the left panel, which keeps that width while it hides and shows, in the settings too.
    auto* divider = phazite::test::findComponentWithTitle (screen.shell, "Left panel's edge");
    REQUIRE (divider != nullptr);
    CHECK (divider->getX() + phazite::ui::Shell::dividerGrab == browser.getRight()); // it takes drags a little way into the card
    CHECK (browserWidth == phazite::ui::Shell::leftPanelWidth);
    phazite::test::Mouse dividerMouse (screen.shell); // the divider moves with the drag
    const auto middle = divider->getBounds().getCentre();
    dividerMouse.press (middle);
    dividerMouse.dragTo (middle + juce::Point<int> (1, 0));
    dividerMouse.dragTo (middle + juce::Point<int> (40, 0));
    dividerMouse.release();
    const auto dragged = browser.getWidth();
    CHECK (dragged == browserWidth + 40);
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    CHECK_FALSE (browser.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    CHECK (browser.getWidth() == dragged);
    CHECK (screen.services.settings.get (phazite::Settings::panelLayout).contains ("left=" + juce::String (dragged)));

    // The panel in use is the one with the keyboard focus (which the shell hears about after the focus moved).
    browser.grabKeyboardFocus();
    phazite::test::dispatchPendingMessages();
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    REQUIRE (focused != nullptr);
    REQUIRE (browser.isParentOf (focused));
    REQUIRE (screen.registry.invoke ("view.maximizePanel"));
    CHECK (screen.shell.getPanelLayout().isMaximized (Panel::left));
    CHECK_FALSE (song.isShowing());
    REQUIRE (screen.registry.invoke ("view.maximizePanel"));
    CHECK_FALSE (screen.shell.getPanelLayout().getMaximized().has_value());
    CHECK (song.isShowing());

    // Once that panel hides, the song's views are the ones in use.
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    REQUIRE (screen.registry.invoke ("view.maximizePanel"));
    CHECK (screen.shell.getPanelLayout().isMaximized (Panel::song));
    CHECK_FALSE (browser.isShowing());
}

TEST_CASE ("A sound the browser previews, and a swap open in it, go on as the left panel moves into a window of its own and back")
{
    // Between the main window and its own, the panel is out of either for a moment (SightWatcher.h): no going out of sight.
    using phazite::ui::Panel;
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    const auto browsers = phazite::test::findAll<phazite::ui::Browser> (screen.shell);
    REQUIRE (browsers.size() == 1);
    auto& browser = *browsers[0];
    REQUIRE (browser.isShowing());
    auto& previewer = *screen.services.previewer;
    const auto moveBothWays = [&screen, &browser] (const std::function<bool()>& goesOn)
    {
        for (const auto detached : { true, false })
        {
            INFO (detached);
            screen.shell.setDetached (Panel::left, detached);
            phazite::test::dispatchPendingMessages();
            REQUIRE (screen.shell.isDetached (Panel::left) == detached);
            CHECK (browser.isShowing());
            CHECK (browser.isTicking());
            CHECK (goesOn());
        }
    };

    // A loop of four seconds, previewing.
    phazite::LibraryItem loop;
    loop.name = "Groove 120 BPM";
    loop.file = phazite::test::writeSound (screen.temp.folder.getChildFile ("Groove 120 BPM.wav"), 4.0);
    browser.preview (loop);
    REQUIRE (previewer.isPlaying());
    moveBothWays ([&previewer] { return previewer.isPlaying(); });
    previewer.stop();

    // A swap open on a reverb's presets.
    REQUIRE (screen.registry.invoke ("track.add"));
    auto& context = screen.session.getContext();
    auto& song = *findSong (context);
    const auto track = phazite::getTrackIDs (song).back();
    const auto types = phazite::getDeviceTypes (context);
    const auto reverb = std::find_if (types.begin(), types.end(), [] (const phazite::DeviceType& type)
                                      { return type.identity.identifier == juce::String ("phaziteReverb"); });
    REQUIRE (reverb != types.end());
    phazite::addEffect (context, track, *reverb);
    const auto devices = phazite::getDevices (song, track);
    REQUIRE_FALSE (devices.empty());
    browser.startSwap (devices.back());
    phazite::test::dispatchPendingMessages();
    REQUIRE (browser.isSwapping());
    moveBothWays ([&browser] { return browser.isSwapping(); });
    browser.putBackSwap();
}

TEST_CASE ("A divider dragged far enough closes its panel, as VS Code's sashes do, and a double-click puts its size back")
{
    using phazite::ui::Panel, phazite::ui::Shell::minimumLeftPanelWidth;
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();

    auto& browser = screen.shell.getPanel (Panel::left);
    auto& song = screen.shell.getPanel (Panel::song);
    auto& editor = screen.shell.getPanel (Panel::editor);
    auto& inspector = screen.shell.getPanel (Panel::inspector);
    phazite::test::Mouse mouse (screen.shell);

    // A divider by its title, and its middle in the shell (the one over the lower panel is in the centre).
    const auto findDivider = [&screen] (const char* title)
    {
        auto* divider = phazite::test::findComponentWithTitle (screen.shell, title);
        REQUIRE (divider != nullptr);
        return divider;
    };

    const auto middleOf = [&screen] (juce::Component& divider)
    { return screen.shell.getLocalArea (divider.getParentComponent(), divider.getBounds()).getCentre(); };

    const auto drag = [&mouse] (juce::Point<int> from, std::initializer_list<juce::Point<int>> by, bool release = true)
    {
        mouse.press (from);

        for (const auto distance : by)
            mouse.dragTo (from + distance);

        if (release)
        {
            mouse.release();
            mouse.pause();
        }
    };

    // The left panel's edge: dragged until the panel would be under half its least, the panel closes; the edge stays while
    // the drag goes on, and dragged back, it opens again. Let go there, it stays closed.
    auto* left = findDivider ("Left panel's edge");
    const auto width = browser.getWidth();
    const auto start = middleOf (*left);
    drag (start, { { -1, 0 }, { minimumLeftPanelWidth / 2 - 4 - width, 0 } }, false);
    CHECK_FALSE (browser.isShowing());
    CHECK (left->isShowing());
    mouse.dragTo (start + juce::Point<int> (-20, 0));
    CHECK (browser.isShowing());
    CHECK (browser.getWidth() == width - 20);
    mouse.dragTo (start + juce::Point<int> (-width, 0));
    mouse.release();
    mouse.pause();
    CHECK_FALSE (browser.isShowing());
    CHECK_FALSE (left->isVisible());

    // Shown again by its switch, at the width it had before that drag.
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    CHECK (browser.getWidth() == width);

    // Double-clicked, the edge puts the panel back at the width it starts at.
    drag (middleOf (*left), { { 1, 0 }, { 40, 0 } });
    CHECK (browser.getWidth() == width + 40);
    mouse.doubleClick (middleOf (*left));
    CHECK (browser.getWidth() == phazite::ui::Shell::leftPanelWidth);

    // The inspector's edge, dragged right past it, closes it.
    auto* right = findDivider ("Inspector's edge");
    const auto inspectorWidth = inspector.getWidth();
    drag (middleOf (*right), { { 1, 0 }, { inspectorWidth, 0 } });
    CHECK_FALSE (inspector.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    CHECK (inspector.getWidth() == inspectorWidth);

    // The edge between the upper and lower panels: dragged down, the lower panel closes; dragged on up, past the upper one's
    // least, the lower one opens again and the upper one closes. Shown again, each has the height it had.
    auto* between = findDivider ("Editor's edge");
    const auto editorHeight = editor.getHeight(), songHeight = song.getHeight();
    const auto middle = middleOf (*between);
    drag (middle, { { 0, 1 }, { 0, editorHeight } }, false);
    CHECK_FALSE (editor.isShowing());
    CHECK (song.isShowing());
    CHECK (between->isShowing());
    mouse.dragTo (middle - juce::Point<int> (0, songHeight));
    CHECK (editor.isShowing());
    CHECK_FALSE (song.isShowing());
    mouse.release();
    mouse.pause();
    CHECK_FALSE (song.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleSong"));
    CHECK (song.getHeight() == songHeight);
    CHECK (editor.getHeight() == editorHeight);

    // Double-clicked, it gives the lower panel its first share of the height again.
    drag (middleOf (*between), { { 0, 1 }, { 0, 30 } });
    CHECK (editor.getHeight() == editorHeight - 30);
    mouse.doubleClick (middleOf (*between));
    CHECK (editor.getHeight() == editorHeight);
}

TEST_CASE ("A side panel dragged to its widest leaves the other side panel as it was, and is stored no wider than it shows")
{
    // Known bug 256: the drag's room counted the activity bar and the window's margins, and both panels were then trimmed.
    using phazite::ui::Panel;
    Screen screen;
    screen.session.openAtStartup();
    screen.shell.setSize (phazite::ui::Shell::minimumCentreWidth + 620, screen.shell.getHeight()); // less room than their most
    phazite::test::dispatchPendingMessages();
    auto& browser = screen.shell.getPanel (Panel::left);
    auto& inspector = screen.shell.getPanel (Panel::inspector);
    phazite::test::Mouse mouse (screen.shell);

    const auto dragBy = [&] (const char* title, int distance)
    {
        auto* divider = phazite::test::findComponentWithTitle (screen.shell, title);
        REQUIRE (divider != nullptr);
        const auto from = divider->getBounds().getCentre();
        mouse.press (from);
        mouse.dragTo (from.translated (distance > 0 ? 1 : -1, 0));
        mouse.dragTo (from.translated (distance, 0));
        mouse.release();
        mouse.pause();
    };

    const auto inspectorWidth = inspector.getWidth(), browserWidth = browser.getWidth();
    dragBy ("Left panel's edge", 300);
    CHECK (browser.getWidth() > browserWidth);
    CHECK (browser.getWidth() < phazite::ui::Shell::maximumLeftPanelWidth);
    CHECK (inspector.getWidth() == inspectorWidth);
    CHECK (screen.shell.getPanelLayout().leftWidth == browser.getWidth());

    // The inspector's edge the same, the left panel narrow again.
    dragBy ("Left panel's edge", browserWidth - browser.getWidth());
    REQUIRE (browser.getWidth() == browserWidth);
    dragBy ("Inspector's edge", -300);
    CHECK (inspector.getWidth() > inspectorWidth);
    CHECK (browser.getWidth() == browserWidth);
    CHECK (screen.shell.getPanelLayout().inspectorWidth == inspector.getWidth());
}

TEST_CASE ("The panels are cards, as VS Code's Modern UI's: apart on the window's frame, the activity bar one with the left panel")
{
    using phazite::ui::Panel, phazite::ui::Shell::cardGap;
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& shell = screen.shell;
    const auto overlays = phazite::test::findAll<phazite::ui::PanelCards> (shell);
    const auto bars = phazite::test::findAll<phazite::ui::ActivityBar> (shell);
    REQUIRE (overlays.size() == 1);
    REQUIRE (bars.size() == 1);
    const auto& cards = overlays[0]->getCards();
    const auto rail = bars[0]->getBounds();

    // The activity bar and the left panel one card, the inspector one, and the upper and lower panels' areas one each.
    CHECK (cards.size() == 4);
    CHECK (cards.contains (rail.getUnion (shell.getPanel (Panel::left).getBounds())));
    CHECK (cards.contains (shell.getPanel (Panel::inspector).getBounds()));

    // Under the bars, each the gap apart from the others and from the window's sides and the status bar.
    for (int i = 0; i < cards.size(); ++i)
    {
        CAPTURE (i);
        CHECK (cards[i].getY() >= shell.getTitleBar().getHeight() + phazite::ui::Shell::transportBarHeight + cardGap);
        CHECK (shell.getLocalBounds().reduced (cardGap).contains (cards[i]));
        CHECK (cards[i].getBottom() + cardGap <= shell.getStatusBar().getY());

        for (int j = i + 1; j < cards.size(); ++j)
            CHECK_FALSE (cards[i].expanded (cardGap - 1).intersects (cards[j]));
    }

    // Over the panels, it takes no clicks: they still get theirs.
    CHECK (shell.getComponentAt (shell.getPanel (Panel::inspector).getBounds().getCentre()) != overlays[0]);

    // The left panel hidden: the activity bar a card of its own; the cards follow the panels as they change.
    REQUIRE (screen.registry.invoke ("view.toggleLeftPanel"));
    phazite::test::dispatchPendingMessages();
    CHECK (overlays[0]->getCards().contains (rail));
    CHECK (overlays[0]->getCards().size() == 4);
}

// A panel's own window is a real one, on a screen.
TEST_CASE ("A panel moved to a window of its own fills it at once, and keeps filling it")
{
    using phazite::ui::Panel;

    if (phazite::test::isScreenMissing())
        return;

    Screen screen;

    for (const auto which : { Panel::left, Panel::inspector, Panel::editor })
    {
        auto& panel = screen.shell.getPanel (which);
        screen.shell.setDetached (which, true);
        REQUIRE (screen.shell.isDetached (which));

        auto* window = panel.getParentComponent();
        REQUIRE (window != nullptr);
        CHECK (panel.isVisible());
        CHECK (panel.getWidth() > 0);
        CHECK (panel.getHeight() > 0);
        const auto bounds = panel.getBounds();

        // The main window laying itself out again leaves the panel as its window has it.
        screen.shell.setSize (screen.shell.getWidth() - 10, screen.shell.getHeight());
        CHECK (panel.getBounds() == bounds);

        screen.shell.setDetached (which, false);
        CHECK_FALSE (screen.shell.isDetached (which));
    }
}

TEST_CASE ("A panel's own window wears the main window's title bar, its frame around the panel and not off it")
{
    using phazite::ui::Panel;

    if (phazite::test::isScreenMissing())
        return;

    // The app's look, which draws the title bar (not on macOS), or on Linux leaves it to the system.
    struct Look
    {
        explicit Look (bool drawsTitleBars)
        {
            lookAndFeel.setTitleBarsDrawn (drawsTitleBars);
            juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        }

        ~Look() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

        phazite::ui::LookAndFeel lookAndFeel;
    };

    for (const auto drawsTitleBars : { true, false })
    {
        CAPTURE (drawsTitleBars);
        const Look look (drawsTitleBars);
        Screen screen;
        screen.window.setSize (1000, 600); // so that the panel's window fits a small screen, frame and all
        auto& panel = screen.shell.getPanel (Panel::inspector);
        const auto width = panel.getWidth(), height = panel.getHeight();
        screen.shell.setDetached (Panel::inspector, true);
        const auto* window = dynamic_cast<juce::DocumentWindow*> (panel.getParentComponent());
        REQUIRE (window != nullptr);
        CHECK (window->isUsingNativeTitleBar() == ! look.lookAndFeel.drawsTitleBars());
        CHECK (window->getTitleBarHeight() == (look.lookAndFeel.drawsTitleBars() ? phazite::ui::Shell::titleBarHeight : 0));
        CHECK (panel.getWidth() == std::max (width, 360)); // as in the main window, or as wide as a window of its own begins
        CHECK (panel.getHeight() == std::max (height, 400));
        CHECK (window->getLocalBounds().contains (panel.getBounds()));
        screen.shell.setDetached (Panel::inspector, false);
    }
}

TEST_CASE ("In a panel's own window the computer keyboard plays its letters, and Shift and a letter runs that letter's shortcut")
{
    // Known bug 111: there the letters ran their single-key shortcuts, and Shift and a letter nothing.
    using phazite::ui::Panel;

    if (phazite::test::isScreenMissing())
        return;

    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();

    struct Invoked : public phazite::CommandRegistry::Listener
    {
        void commandAdded (const phazite::Command&) override {}
        void commandInvoked (const phazite::Command& command) override { ids.add (command.id); }
        juce::StringArray ids;
    } invoked;

    screen.registry.addListener (&invoked);
    screen.keyboard.setEnabled (true);
    screen.shell.setDetached (Panel::editor, true);
    auto* window = screen.shell.getPanel (Panel::editor).getParentComponent();
    REQUIRE (window != nullptr);
    REQUIRE (window->getPeer() != nullptr);

    // O, a black key here, and the metronome's key: a note, no shortcut.
    window->getPeer()->handleKeyPress (juce::KeyPress ('o'));
    CHECK (invoked.ids.isEmpty());

    // Shift and O: the metronome, as in the main window.
    window->getPeer()->handleKeyPress (juce::KeyPress ('O', juce::ModifierKeys::shiftModifier, 'O'));
    CHECK (invoked.ids == juce::StringArray ("transport.metronome"));

    screen.keyboard.releaseAll();
    screen.keyboard.setEnabled (false);
    screen.shell.setDetached (Panel::editor, false);
    screen.registry.removeListener (&invoked);
}

TEST_CASE ("A note held in a panel's own window ends as the panel docks again or its window closes")
{
    // The reviewer's finding: the window let go of its keys before it heard that it lost the keyboard, so the note sounded on.
    using phazite::ui::Panel;

    if (phazite::test::isScreenMissing())
        return;

    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    screen.keyboard.setEnabled (true);
    screen.shell.setDetached (Panel::editor, true);

    // A held, as the window's keys hear it.
    const auto before = screen.keyboardSent.size();
    screen.keyboard.update ([] (int keyCode) { return keyCode == 'a'; }, {});
    REQUIRE (screen.keyboardSent.size() == before + 1);
    const auto note = screen.keyboardSent.getLast();
    REQUIRE (note.isNoteOn());

    const auto ended = [&screen, &note, before]
    {
        for (int i = before + 1; i < screen.keyboardSent.size(); ++i)
            if (screen.keyboardSent[i].isNoteOff() && screen.keyboardSent[i].getNoteNumber() == note.getNoteNumber())
                return true;

        return false;
    };

    CHECK_FALSE (ended());
    screen.shell.setDetached (Panel::editor, false);
    CHECK (ended());
    screen.keyboard.setEnabled (false);
}

TEST_CASE ("The hint bar shows the guide's next step, which a note on the computer keyboard moves on")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& hints = screen.shell.getHintBar();

    // With the pointer on nothing, the guide's first step: something to play, as a new project starts empty.
    CHECK (phazite::test::dispatchMessagesUntil ([&hints] { return hints.getHint().contains ("drag an instrument or a sound"); }));

    // Something put into the song from the browser (which tells the guide).
    screen.shell.getGuide().markDone (phazite::ui::Guide::Step::addSound);
    CHECK (phazite::test::dispatchMessagesUntil ([&hints] { return hints.getHint().contains ("on your computer keyboard"); }));

    // A note played on the computer keyboard, as its keys reach it. The guide moves on after the note has gone out, in a
    // message of its own, so that saving the step doesn't delay the note.
    screen.keyboard.update ([] (int keyCode) { return keyCode == 'a'; }, {});
    screen.keyboard.update ([] (int) { return false; }, {});
    CHECK_FALSE (screen.shell.getGuide().isDone (phazite::ui::Guide::Step::playNotes));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shell.getGuide().isDone (phazite::ui::Guide::Step::playNotes));
    CHECK (phazite::test::dispatchMessagesUntil ([&hints] { return hints.getHint().startsWith ("Try this: press Space to play"); }));
}

TEST_CASE ("While an item from the browser is held over a place that says what a drop does, the hint bar says it; after the drop or "
           "Escape, nothing of it")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto typeOf = [&context] (const juce::String& id)
    {
        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.identity.identifier == id)
                return type;

        FAIL ("no such device");
        return phazite::DeviceType();
    };

    // A track with a Sampler and an EQ, in the Devices view, beside the browser.
    const auto track = phazite::addTrackAtEnd (song, false, nullptr);
    const auto sampler = phazite::addDeviceTo (song, track, typeOf (phazite::devices::Sampler::typeID), nullptr);
    const auto eq = phazite::addDeviceTo (song, track, typeOf ("phaziteEq"), nullptr);
    REQUIRE (sampler.isValid());
    REQUIRE (eq.isValid());
    auto& devices = screen.showInDevicesView (sampler);
    auto& browser = screen.showView<phazite::ui::Browser> ("view.browser");
    REQUIRE (devices.isShowing());

    const auto lineOf = [&devices] (const juce::String& name) -> juce::Component*
    {
        for (auto* each : phazite::test::findAll<juce::Component> (devices))
            if (each->isShowing() && each->getTitle() == name && dynamic_cast<phazite::ui::DropReadout*> (each) != nullptr)
                return each;

        return nullptr;
    };

    auto* samplerLine = lineOf ("Sampler");
    auto* eqLine = lineOf (phazite::getDeviceName (song, eq));
    REQUIRE (samplerLine != nullptr);
    REQUIRE (eqLine != nullptr);
    const auto centreOf = [&screen] (juce::Component& c) { return screen.shell.getLocalPoint (&c, c.getLocalBounds().getCentre()); };

    // The press in the browser (its search), as a row's drag begins, and the drag held from there as a row starts it, its
    // image a window of its own under the pointer.
    auto* search = phazite::test::findAll<juce::TextEditor> (browser).getFirst();
    REQUIRE (search != nullptr);
    phazite::LibraryItem item { .kind = phazite::LibraryItem::Kind::instrumentFile,
                                .name = "Grand",
                                .file = phazite::test::writeGrand (screen.temp.folder) };
    phazite::test::Mouse mouse (screen.shell);
    auto& hints = screen.shell.getHintBar();
    const auto tick = [] { juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); };
    const juce::String onlyOnASampler ("An SFZ instrument goes on a Sampler: drop it on a Sampler's line");

    std::optional<phazite::test::DraggedImageWindow> image;
    const auto startDrag = [&]
    {
        image.emplace();
        mouse.press (centreOf (*search));
        mouse.dragTo (centreOf (*search) + juce::Point<int> (8, 0));
        screen.shell.startDragging (phazite::ui::toDragDescription (item), &browser, juce::ScaledImage(), false); // the button held
        image->show();
        REQUIRE (screen.shell.isDragAndDropActive());
    };

    // Over the EQ's line: it goes on a Sampler alone. Over the Sampler's: nothing to say, it takes it.
    startDrag();
    mouse.dragTo (centreOf (*eqLine));
    tick();
    CHECK (hints.getHint() == onlyOnASampler);

    mouse.dragTo (centreOf (*samplerLine));
    tick();
    CHECK (dynamic_cast<phazite::ui::DropReadout*> (samplerLine)->getDropReadout().isEmpty());
    CHECK (hints.getHint() != onlyOnASampler);

    // Dropped on the EQ's line, which takes nothing: nothing of it said after.
    mouse.dragTo (centreOf (*eqLine));
    tick();
    CHECK (hints.getHint() == onlyOnASampler);
    mouse.release();
    tick();
    CHECK (hints.getHint() != onlyOnASampler);
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.shell.isDragAndDropActive(); })); // its image gone, faded

    // Escape while it is held over the EQ's line: nothing of it, though the button is still down.
    mouse.pause();
    startDrag();
    mouse.dragTo (centreOf (*eqLine));
    tick();
    CHECK (hints.getHint() == onlyOnASampler);

    {
        // Escape lets the drag's image go as a mouse's release does: by a copy JUCE's animator scales for its display.
        const phazite::test::ScopedDisplay display;
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    }

    CHECK_FALSE (screen.shell.isDragAndDropActive());
    tick();
    CHECK (hints.getHint() != onlyOnASampler);
    mouse.release();
}

TEST_SUITE ("golden")
{
    TEST_CASE ("Golden commands: the app registers its commands in the same order, with the same keys")
    {
        Screen screen;
        juce::StringArray lines;

        for (const auto* command : screen.registry.getAll())
        {
            auto line = command->id;

            if (const auto keys = screen.commands.getShortcutDescriptions (command->id); ! keys.isEmpty())
                line << " | " << keys.joinIntoString (", ");

            // Whether it gets the plug-ins' states first (known bug 166): a flag dropped fails this.
            if (command->needsPluginStates)
                line << " | plugin-states";
            else if (command->readsPluginStates != nullptr)
                line << " | plugin-states-when";

            lines.add (line);
        }

        const auto text = juce::String (aboutTheAppCatalogue) + "\n" + lines.joinIntoString ("\n") + "\n";
        phazite::test::checkGoldenText ("commands/app-catalogue.txt", text, [] (const juce::String& expected, const juce::String& actual)
                                        { return phazite::test::compareLines (expected, actual, 40); });
    }
}

TEST_CASE ("The window shows Opening... until a project is open, and says when no audio output plays")
{
    Screen screen;
    CHECK (screen.shell.showsOpening());

    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (screen.shell.showsOpening());

    // The tests open no audio device: the hint bar says so, in place of its hints.
    CHECK (screen.shell.getHintBar().getAlert().startsWith ("No audio output"));
}

TEST_CASE ("Every command has help text: a name, a category, and a sentence that says what it does")
{
    Screen screen;

    for (const auto* command : screen.registry.getAll())
    {
        CAPTURE (command->id.toStdString());
        CHECK (command->name.isNotEmpty());
        CHECK (command->category.isNotEmpty());
        CHECK (command->description.length() > command->name.length());
        CHECK (juce::CharacterFunctions::isUpperCase (command->description[0]));
        CHECK (command->description.endsWithChar ('.'));
    }
}

TEST_CASE ("Every command the built-in keymaps give a key to is one the app has")
{
    Screen screen;

    // The main window's own (src/app/MainWindow.cpp), which this screen doesn't make.
    const juce::StringArray mainWindows { "app.quit",
                                          "options.settings",
                                          "options.audioSettings",
                                          "options.midiSettings",
                                          "input.computerKeyboard",
                                          "view.interfaceLarger",
                                          "view.interfaceSmaller",
                                          "view.interfaceNormal",
                                          "view.fullScreen",
                                          "view.hoverHelp" };

    for (const auto& keymap : phazite::ui::Keymap::getBuiltIn())
    {
        CAPTURE (keymap.name.toStdString());

        for (const auto& entry : keymap.keys)
        {
            CAPTURE (entry.first.toStdString());
            CHECK ((screen.registry.find (entry.first) != nullptr || mainWindows.contains (entry.first)));
        }
    }
}

TEST_CASE ("No built-in keymap gives Shift and a letter another command than the letter alone")
{
    // While the computer keyboard plays notes, Shift and a letter run that letter's single-key shortcut (CLAUDE.md, "Code
    // conventions"): a keymap's own Shift+B would take B's command from anyone playing. Shift and a letter that has no key
    // of its own may have a command (FL Studio's Shift+Q).
    for (const auto& keymap : phazite::ui::Keymap::getBuiltIn())
    {
        CAPTURE (keymap.name.toStdString());
        std::map<int, juce::StringArray> letters, shiftedLetters; // by the letter, in capitals, the commands on it

        for (const auto& [id, descriptions] : keymap.keys)
        {
            for (const auto& description : descriptions)
            {
                // The key is a letter by its name, the description's last word ("shift + B"): a function key's code can be a
                // letter's (Windows' F6 is 'u').
                const auto key = juce::KeyPress::createFromDescription (description);
                const auto name = description.fromLastOccurrenceOf ("+", false, false).trim();
                const auto code = juce::CharacterFunctions::toUpperCase (name[0]);

                if (! key.isValid() || name.length() != 1 || ! juce::CharacterFunctions::isLetter (code))
                    continue;

                if (key.getModifiers() == juce::ModifierKeys())
                    letters[(int) code].addIfNotAlreadyThere (id);
                else if (key.getModifiers() == juce::ModifierKeys (juce::ModifierKeys::shiftModifier))
                    shiftedLetters[(int) code].addIfNotAlreadyThere (id);
            }
        }

        for (const auto& [code, commands] : shiftedLetters)
        {
            CAPTURE (juce::String::charToString ((juce::juce_wchar) code).toStdString());
            CAPTURE (commands.joinIntoString (", ").toStdString());

            if (const auto alone = letters.find (code); alone != letters.end())
            {
                auto shifted = commands, plain = alone->second;
                shifted.sort (false);
                plain.sort (false);
                CHECK (shifted == plain);
            }
        }
    }
}

TEST_CASE ("A view its key shows gets the keyboard, and a screen reader its name, for working with the keyboard alone")
{
    Screen screen;
    screen.session.openAtStartup();
    REQUIRE (screen.registry.invoke ("help.example.exodus"));
    phazite::test::dispatchPendingMessages();
    phazite::test::dispatchPendingMessages();

    // The view the keyboard went to: the focused component, or the view it is in, by its title.
    const auto focusedView = []
    {
        for (auto* c = juce::Component::getCurrentlyFocusedComponent(); c != nullptr; c = c->getParentComponent())
            for (const auto* title : { "Playlist", "Mixer", "Piano roll", "Devices" })
                if (c->getTitle() == juce::String (title))
                    return juce::String (title);

        return juce::String();
    };

    REQUIRE (screen.registry.invoke ("view.mixer"));
    phazite::test::dispatchPendingMessages();
    CHECK (focusedView() == "Mixer");
    REQUIRE (screen.registry.invoke ("view.playlist"));
    phazite::test::dispatchPendingMessages();
    CHECK (focusedView() == "Playlist");
    REQUIRE (screen.registry.invoke ("view.devices"));
    phazite::test::dispatchPendingMessages();
    CHECK (focusedView() == "Devices");

    // A clip selected for the piano roll, the first track's that has clips (the first is a folder): F7 gives it the keys (or,
    // where it showed, hides it: then again shows it).
    auto& context = screen.session.getContext();
    std::vector<phazite::ClipInfo> clips;

    for (const auto track : phazite::getAllPlaylistTracks (context))
        if (clips = phazite::getClips (context, track); ! clips.empty())
            break;

    REQUIRE_FALSE (clips.empty());
    context.getSongSelection().selectOnly (clips.front().id);
    phazite::test::dispatchPendingMessages();
    const auto findPianoRoll = [&screen]() -> juce::Component*
    {
        phazite::test::dispatchPendingMessages();
        auto* found = phazite::test::findAll<phazite::ui::PianoRoll> (screen.shell).getFirst();
        return found != nullptr && found->isShowing() ? found : nullptr;
    };

    REQUIRE (screen.registry.invoke ("view.pianoRoll"));

    if (findPianoRoll() == nullptr)
        REQUIRE (screen.registry.invoke ("view.pianoRoll"));

    CHECK (findPianoRoll() != nullptr);
    CHECK (focusedView() == "Piano roll");
}

TEST_CASE ("Every control in the window has a name and a role for screen readers and explains itself in the hint bar, in each "
           "theme and at each size, over a song with something of everything")
{
    // The song has the tests' stand-in plug-ins, and every kind of track, clip, lane and strip (RepresentativeSong.h), and a
    // track for each of Phazite's own devices. Each look walks the window and each view in turn, every one checked showing
    // before it is walked: the dark theme at the size the window opens at, the light one at the smallest it can be
    // (MainWindow's resize limits), where tool rows fold into their More menus, and high contrast on a large screen.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::TestPlugin testPlugin;
    const phazite::test::SandboxedPlugins sandboxedPlugins;
    Screen screen;
    // The settings' icon is named after its command, which the main window registers (src/app/MainWindow.cpp), as here.
    REQUIRE (screen.registry.add (
        { .id = "options.settings", .name = phazite::text::app::commands::options::settings::name, .perform = [] {} }));
    screen.shell.refreshShortcutTexts();
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    phazite::test::addRepresentativeSong (*screen.session.getProject(), context, screen.temp.folder.getChildFile ("Sounds"));
    auto devices = screen.addEveryOwnDevice();

    // And a sampler playing an SFZ instrument, loaded: its editor's Instrument mode, its map and its lines.
    const auto grand = phazite::test::writeGrand (screen.temp.folder.getChildFile ("Instruments"));
    const auto instrumentSampler = phazite::addInstrumentTrack (context, grand, {});
    REQUIRE (instrumentSampler.isValid());
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            return phazite::getInstrumentInfo (phazite::makeDeviceHandle (*phazite::findSong (context), instrumentSampler)).state
                   == phazite::InstrumentInfo::State::loaded;
        }));
    devices.push_back (instrumentSampler);
    phazite::test::dispatchPendingMessages();

    // A MIDI clip and an audio clip, for the piano roll and the audio clip editor.
    std::optional<phazite::ClipID> notes, audio;

    for (const auto track : phazite::getAllPlaylistTracks (context))
        for (const auto& clip : phazite::getClips (context, track))
            (clip.kind == phazite::ClipType::audio ? audio : notes) = clip.id;

    REQUIRE (notes.has_value());
    REQUIRE (audio.has_value());

    struct Look
    {
        phazite::ui::ThemeName theme;
        int width, height;
    };

    for (const auto& look : { Look { phazite::ui::ThemeName::dark, 1280, 800 }, Look { phazite::ui::ThemeName::light, 800, 500 },
                              Look { phazite::ui::ThemeName::highContrast, 1920, 1080 } })
    {
        const auto where = "Window at " + juce::String (look.width) + " x " + juce::String (look.height);
        CAPTURE (where.toStdString());
        lookAndFeel.setTheme (look.theme);
        phazite::ui::refreshTheme (screen.window);
        screen.window.setSize (look.width, look.height);
        phazite::test::dispatchPendingMessages();
        Unexplained found;
        const auto walk = [&found, &where] (juce::Component& view, const juce::String& what)
        { walkControls (view, where + ", " + what, found); };

        walk (screen.shell, "as it opens");
        walk (screen.showView<phazite::ui::Playlist> ("view.playlist"), "playlist");
        walk (screen.showView<phazite::ui::MixerView> ("view.mixer"), "mixer");
        context.getSongSelection().selectOnly (*notes);
        walk (screen.showView<phazite::ui::PianoRoll> ("view.pianoRoll"), "piano roll");
        context.getSongSelection().selectOnly (*audio);
        walk (screen.showView<phazite::ui::AudioClipEditor> ("view.pianoRoll"), "audio clip editor");
        walk (screen.showView<phazite::ui::Inspector> ("view.toggleInspector"), "inspector, an audio clip");
        walk (screen.showView<phazite::ui::Browser> ("view.browser"), "browser");
        walk (screen.showView<phazite::ui::ProjectView> ("view.project"), "project");
        walk (screen.showView<phazite::ui::VersionsView> ("view.versions"), "source control");
        walk (screen.showView<phazite::ui::AssistantView> ("view.assistant"), "the AI Assistant");
        walk (screen.showView<phazite::ui::MixCheckView> ("view.mixCheck"), "mix check");

        for (const auto device : devices)
            walk (screen.showInDevicesView (device), "Devices view, " + phazite::getDeviceName (*phazite::findSong (context), device));

        // The card that offers a preset's sound pack, as it opens and after its download failed (the stand-in for the web
        // knows no address of the piano's: it answers 404).
        if (auto* piano = screen.services.soundPacks.find ("Phazite Grand Piano"); piano != nullptr && ! piano->isInstalled())
        {
            REQUIRE (screen.shell.offerPack ("Phazite Grand Piano", "Grand Piano", {}));
            REQUIRE (screen.shell.getPackCard() != nullptr);
            walk (*screen.shell.getModal(), "the pack's card");
            screen.shell.getPackCard()->getRow().getMainButton().triggerClick();
            REQUIRE (phazite::test::dispatchMessagesUntil ([piano] { return piano->getState() == phazite::SoundPack::State::failed; }));
            walk (*screen.shell.getModal(), "the pack's card, its download failed");
            screen.shell.closeModal();
        }
        else
        {
            FAIL_CHECK ("no Phazite Grand Piano to offer");
        }

        // Known bug 146 until 2026-11-15: thirteen controls (a pane's header, the EQ's band controls, the Vinyl's and the Delay's
        // band ends) said nothing in the hint bar. Every control explains itself now.
        INFO (found.nameless.joinIntoString ("\n").toStdString());
        CHECK (found.nameless.isEmpty());
        INFO (found.silent.joinIntoString ("\n").toStdString());
        CHECK (found.silent.isEmpty());
    }

    screen.window.setSize (1280, 800);
}

TEST_CASE ("So has every control of what listeners wrote above the tracks: the strip, the open note, its replies and the form")
{
    phazite::test::NotesScreen screen (800, 500);
    screen.shared.addReply ("friends", 1, "bens", "The snare");
    screen.look();
    screen.click (1);
    screen.press ("Reply to this listener note");
    REQUIRE (screen.getInBand ("Your reply").isShowing());
    Unexplained found;

    for (auto* part : std::initializer_list<juce::Component*> { &screen.lane, &screen.header, &screen.band })
        walkControls (*part, "Playlist", found);

    INFO (found.nameless.joinIntoString ("\n").toStdString());
    CHECK (found.nameless.isEmpty());
    INFO (found.silent.joinIntoString ("\n").toStdString());
    CHECK (found.silent.isEmpty());
}

TEST_CASE ("An SFZ instrument the browser puts into the song, at Enter or a double-click, gets a track of its own named after it, "
           "its sampler playing it, as one undo step")
{
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto grand = phazite::test::writeGrand (screen.temp.folder.getChildFile ("Instruments"));
    const auto browsers = phazite::test::findAll<phazite::ui::Browser> (screen.shell);
    REQUIRE (browsers.size() == 1);
    REQUIRE (browsers[0]->onPlace != nullptr); // what Enter and a double-click on a row call

    phazite::LibraryItem item;
    item.kind = phazite::LibraryItem::Kind::instrumentFile;
    item.name = "Grand";
    item.file = grand;
    const auto tracksBefore = phazite::getTrackIDs (song).size();
    phazite::test::UndoCheck (context).check ("an SFZ instrument placed from the browser",
                                              [&] { CHECK (browsers[0]->onPlace (item, {}) == phazite::ui::PresetPick::put); });
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Add Grand"));

    const auto tracks = phazite::getTrackIDs (song);
    REQUIRE (tracks.size() == tracksBefore + 1);
    CHECK (phazite::getTrackName (song, tracks.back()) == juce::String ("Grand"));
    const auto sampler = phazite::getInstrument (song, tracks.back());
    REQUIRE (sampler.isValid());
    CHECK (phazite::makeDeviceHandle (song, sampler).getInstrumentFile() == grand);
    CHECK (phazite::makeDeviceHandle (song, sampler).getParameter ("mode").getValue()
           == (float) phazite::devices::Sampler::Mode::instrument);
}

TEST_CASE ("Switching the theme puts what the window shows already in the new theme's colours")
{
    // Known bug 8 until 2026-11-06: after a switch from the dark theme to the light one, the text already in a field stayed
    // light grey on white, and a button asking for an instrument kept the dark theme's tint.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();

    // A track with notes and no instrument, selected: the inspector shows its name in a field, and the Devices view asks for
    // an instrument.
    REQUIRE (screen.registry.invoke ("track.add"));
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto clip = phazite::test::addMidiClip (song, track, { phazite::test::at (0.0), phazite::test::at (4.0) });
    phazite::test::addMidiNote (song, clip, 60, phazite::test::at (0.0), phazite::test::lasting (1.0));
    context.getSongSelection().selectOnly (track);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("view.devices"));

    if (phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst() == nullptr
        || ! phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst()->isShowing())
        REQUIRE (screen.registry.invoke ("view.devices"));

    phazite::test::dispatchPendingMessages();
    const auto name = phazite::getTrackRow (context, track)->name;
    juce::TextEditor* nameField = nullptr;

    for (auto* field : phazite::test::findAll<juce::TextEditor> (screen.shell))
        if (field->isShowing() && field->getText() == name)
            nameField = field;

    const auto tinted = [&screen]
    {
        juce::Array<juce::TextButton*> found;

        for (auto* button : phazite::test::findAll<juce::TextButton> (screen.shell))
            if (button->isShowing() && button->getButtonText() == "Choose instrument"
                && ! button->findColour (juce::TextButton::buttonColourId).isTransparent())
                found.add (button);

        return found;
    };

    REQUIRE (nameField != nullptr);
    REQUIRE_FALSE (tinted().isEmpty());

    // Each theme in turn, from the one before: the button's tint is the theme's, and the name is in the theme's text colour.
    // Its pixel that stands out most from the field's background (the colour most of the field is) is nearer the theme's
    // text than the last theme's: light grey on white was the bug; and, from the second switch on, the first switch's text
    // colour, which refreshing a field made its own colour (black on black in high contrast after the light theme).
    auto previousText = lookAndFeel.getPalette().text;

    for (const auto theme : { phazite::ui::ThemeName::light, phazite::ui::ThemeName::highContrast, phazite::ui::ThemeName::dark })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        phazite::ui::refreshTheme (screen.window);
        phazite::test::dispatchPendingMessages();

        const auto& palette = lookAndFeel.getPalette();
        const auto attention = palette.surfaceRaised.interpolatedWith (palette.warning, phazite::ui::attentionTint);
        REQUIRE_FALSE (tinted().isEmpty());

        for (auto* button : tinted())
            CHECK (button->findColour (juce::TextButton::buttonColourId) == attention);

        const auto image = phazite::test::paintComponent (*nameField);
        const auto inside = image.getBounds().reduced (3); // not its border, nor the corners outside its rounded box
        std::map<juce::uint32, int> counts;

        for (int y = inside.getY(); y < inside.getBottom(); ++y)
            for (int x = inside.getX(); x < inside.getRight(); ++x)
                ++counts[image.getPixelAt (x, y).getARGB()];

        REQUIRE_FALSE (counts.empty());
        const auto background = juce::Colour (
            std::max_element (counts.begin(), counts.end(), [] (const auto& a, const auto& b) { return a.second < b.second; })->first);
        auto text = background;

        for (const auto& [argb, count] : counts)
            if (phazite::ui::getContrastRatio (juce::Colour (argb), background) > phazite::ui::getContrastRatio (text, background))
                text = juce::Colour (argb);

        const auto distance = [] (juce::Colour a, juce::Colour b)
        {
            return std::abs ((int) a.getRed() - (int) b.getRed()) + std::abs ((int) a.getGreen() - (int) b.getGreen())
                   + std::abs ((int) a.getBlue() - (int) b.getBlue());
        };

        CAPTURE (text.toDisplayString (false).toStdString());
        CHECK (distance (text, palette.text) < distance (text, previousText));
        previousText = palette.text;
    }
}

TEST_CASE ("While the window holds its input, a key runs only what runs while a mouse button is down, and Escape cancels a hold's window")
{
    // Found in review (known bug 126's round): the hold took every key, so a long read couldn't be stopped from playing, and
    // its progress window had no Escape.
    phazite::CommandRegistry registry;
    int played = 0, deleted = 0;
    registry.add ({ .id = "transport.playStop", .name = "Play", .perform = [&played] { ++played; } });
    registry.add ({ .id = "edit.delete", .name = "Delete", .perform = [&deleted] { ++deleted; } });
    phazite::ui::CommandBridge bridge { registry };
    phazite::ui::Keymap keymap;
    keymap.name = "Test";
    keymap.keys["transport.playStop"] = { "spacebar" };
    keymap.keys["edit.delete"] = { "delete" };
    bridge.setKeymap (keymap);
    phazite::ui::InputGate gate;
    phazite::ui::KeyDispatcher dispatcher { bridge, phazite::ui::getUsLayout(), &gate };

    gate.setHolding (true);
    CHECK (dispatcher.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey), nullptr));
    dispatcher.releaseHeldKeys();
    CHECK (dispatcher.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey), nullptr)); // not run: the hold uses it up
    dispatcher.releaseHeldKeys();
    CHECK (played == 1);
    CHECK (deleted == 0);

    // With the settings' card over the window too, only what both let through: neither (known bug 217: Space played).
    gate.setCardShowing (true);
    CHECK (dispatcher.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey), nullptr));
    dispatcher.releaseHeldKeys();
    CHECK (played == 1);

    // Free again: both run.
    gate.setCardShowing (false);
    gate.setHolding (false);
    CHECK (dispatcher.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey), nullptr));
    CHECK (dispatcher.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey), nullptr));
    dispatcher.releaseHeldKeys();
    CHECK (played == 2);
    CHECK (deleted == 1);

    // A hold's progress window: Escape is its Cancel, and the other keys go to what runs them while it holds.
    struct Hold final : phazite::ProgressItem
    {
        bool& gone;
        explicit Hold (bool& g)
            : gone (g)
        {
        }
        ~Hold() override { gone = true; }
        float getProgress() const override { return -1.0f; }
        juce::String getTitle() const override { return "Reading branch 'main'"; }
        bool isHold() const override { return true; }
    };

    bool gone = false;
    phazite::ui::ProgressPanel panel (std::make_unique<Hold> (gone));
    phazite::test::checkButtonIntents (panel, "the progress panel");
    juce::Array<juce::KeyPress> passedOn;
    panel.onHeldKey = [&passedOn] (const juce::KeyPress& key)
    {
        passedOn.add (key);
        return true;
    };

    auto& asComponent = static_cast<juce::Component&> (panel);
    CHECK (asComponent.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));
    CHECK (passedOn.size() == 1);
    CHECK_FALSE (gone);
    CHECK (asComponent.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (gone);
    CHECK_FALSE (panel.isInProgress());
}

TEST_CASE ("What the window's views look at, each at its own rate on the displays' ticker, shows a change within a second and "
           "repaints nothing at rest")
{
    // The title, top and status bars, the hint bar, the mixer's strips and its master, the inspector and the Devices view:
    // each looks at values that tell it nothing as they change, at the displays' ticks, and repaints only what moved.
    Screen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto* song = findSong (context);
    REQUIRE (song != nullptr);
    const auto track = phazite::addTrackAtEnd (*song, false, nullptr);
    REQUIRE (track.isValid());
    context.getSongSelection().selectOnly (track);
    phazite::test::dispatchPendingMessages();

    screen.showView<phazite::ui::MixerView> ("view.mixer");
    screen.showView<phazite::ui::DevicesView> ("view.devices");
    auto& inspector = screen.showView<phazite::ui::Inspector> ("view.toggleInspector");
    REQUIRE (inspector.getShown() == juce::String ("Track"));

    // The timer's own ticks, which serve each display at its rate.
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto tickFor = [&ticker] (int seconds)
    {
        for (int i = 0; i < seconds * phazite::ui::DisplayTicker::ticksPerSecond; ++i)
            ticker.tickOnce();
    };

    tickFor (1);

    // The track's volume changed through the model, as an undo step: its strip's fader, and Undo's name in the title bar,
    // show it at their ticks within a second, and not before.
    phazite::ui::ChannelStrip* strip = nullptr;

    for (auto* each : phazite::test::findAll<phazite::ui::ChannelStrip> (screen.shell))
        if (each->getTrack() == track && each->isShowing())
            strip = each;

    REQUIRE (strip != nullptr);
    auto* fader = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (*strip, "Volume"));
    REQUIRE (fader != nullptr);
    auto* undo = dynamic_cast<juce::TooltipClient*> (phazite::test::findComponentWithTitle (screen.shell.getTitleBar(), "Undo"));
    REQUIRE (undo != nullptr);
    const auto faderBefore = fader->getValue();
    CHECK_FALSE (undo->getTooltip().contains ("Volume"));

    auto volume = phazite::getVolume (context, track);
    volume.setValue (volume.getValue() * 0.5f); // the fader's position, halved
    CHECK (fader->getValue() == doctest::Approx (faderBefore));
    CHECK_FALSE (undo->getTooltip().contains ("Volume"));
    tickFor (1);
    CHECK (fader->getValue() != doctest::Approx (faderBefore));
    CHECK (undo->getTooltip().contains ("Volume"));

    // Two seconds more at rest: nothing repaints.
    phazite::test::dispatchPendingMessages();
    tickFor (1);
    screen.window.takeRepaintedArea();
    tickFor (2);
    CHECK (screen.window.takeRepaintedArea().isEmpty());
}
