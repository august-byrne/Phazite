// SPDX-License-Identifier: AGPL-3.0-or-later
// A device's header in the Devices view's tab row (src/ui/shell/Panels.h, DeviceEditorBase::moveHeaderToRow(); the owner,
// 2026-12-21): the shown device's modes, views' tabs and settings in the lower panel's tab row, right of the chain column's
// line, which runs on up through the row; a mark beside the shown device's line; the track's name at the row's right end;
// where the row is narrow, the name first, then the views' tabs as their list, then the least needed into the row's More
// menu; and Tab from the tabs to the header, then into the editor. Its own window keeps the header at the editor's top.
#include "AppScreen.h"
#include "TestClips.h"
#include "UndoCheck.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/Freezing.h"
#include "model/mixer/MixerModel.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/ToolRow.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/DeviceTint.h"
#include "ui/devices/DeviceWindowContent.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/mixer/DevicesView.h"
#include "ui/shell/Panels.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

using phazite::ui::Panel;
using phazite::ui::View;
using phazite::ui::ViewArea;
using phazite::ui::ViewRow;

namespace
{
// The whole window in the app's look, a track named Bass selected, the lower panel on its Devices tab.
struct Screen
{
    Screen()
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        app.session.openAtStartup();
        phazite::test::dispatchPendingMessages();
        REQUIRE (app.registry.invoke ("track.add"));
        track = phazite::getAllPlaylistTracks (context()).back();
        phazite::renameTrack (context(), track, "Bass");
        context().getSongSelection().selectOnly (track);
        phazite::test::dispatchPendingMessages();
        lower().showTab (View::devices);
        phazite::test::dispatchPendingMessages();
    }

    ~Screen() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

    phazite::ProjectContext& context() { return app.session.getContext(); }
    ViewArea& lower() { return dynamic_cast<ViewRow&> (app.shell.getPanel (Panel::editor)).getArea (0); }

    phazite::ui::DevicesView& devices()
    {
        auto* view = phazite::test::findAll<phazite::ui::DevicesView> (app.shell).getFirst();
        REQUIRE (view != nullptr);
        return *view;
    }

    phazite::DeviceType findType (const char* id)
    {
        for (const auto& type : phazite::getDeviceTypes (context()))
            if (type.description.fileOrIdentifier == juce::String (id))
                return type;

        FAIL ("no " << id);
        return {};
    }

    phazite::DeviceID setInstrument (const char* id)
    {
        phazite::chooseInstrument (context(), track, findType (id));
        phazite::test::dispatchPendingMessages();
        const auto instrument = phazite::getInstrument (context(), track);
        REQUIRE (instrument.has_value());
        return instrument->id;
    }

    phazite::DeviceID addEffect (const char* id)
    {
        phazite::addEffect (context(), track, findType (id));
        phazite::test::dispatchPendingMessages();
        const auto effects = phazite::getEffects (context(), track);
        REQUIRE_FALSE (effects.empty());
        return effects.back().id;
    }

    // Each of Phazite's own instruments and effects on the track in turn (an instrument takes the place of the one before),
    // shown, with its header in the row.
    void forEachDevice (const std::function<void (const phazite::DeviceType&, phazite::DeviceID)>& check)
    {
        for (const auto& type : phazite::getDeviceTypes (context()))
        {
            if (! type.isBuiltIn)
                continue;

            const auto device = type.isInstrument ? setInstrument (type.description.fileOrIdentifier.toRawUTF8())
                                                  : addEffect (type.description.fileOrIdentifier.toRawUTF8());
            show (device);
            CAPTURE (type.name);
            check (type, device);
        }
    }

    void show (phazite::DeviceID device)
    {
        devices().showDevice (device);
        phazite::test::dispatchPendingMessages();
    }

    // The editor beside the column.
    phazite::ui::DeviceEditorBase* findEditor()
    {
        auto* body = devices().getShownBody();
        return body != nullptr ? phazite::test::findAll<phazite::ui::DeviceEditorBase> (*body).getFirst() : nullptr;
    }

    // Where the devices view is in the lower panel.
    juce::Rectangle<int> devicesBounds() { return lower().getLocalArea (&devices(), devices().getLocalBounds()); }

    phazite::ui::LookAndFeel lookAndFeel;
    phazite::test::AppScreen app;
    phazite::TrackID track;
};

// Each control of a header row other than its own More button.
std::vector<juce::Component*> getControls (phazite::ui::ToolRow& row)
{
    std::vector<juce::Component*> controls;

    for (auto* child : row.getChildren())
        if (child != &row.getMoreButton())
            controls.push_back (child);

    return controls;
}
} // namespace

TEST_CASE ("The Devices view's tab row holds the shown device's header right of the column's line, which runs up through it, "
           "with a mark beside the device shown and the track's name at the row's end")
{
    Screen screen;
    auto& lower = screen.lower();
    auto& devices = screen.devices();
    const auto synth = screen.setInstrument ("phaziteSynth");
    const auto delay = screen.addEffect ("phaziteDelay");
    const auto eq = screen.addEffect ("phaziteEq");
    screen.show (synth);
    const auto& p = phazite::ui::getPalette (lower);
    const auto depth = lower.getTabBarDepth();
    auto& bar = lower.getTabbedButtonBar();

    // The Synth's header in the row: the panel's area holds it where an editor's tools go, along the row, and the editor shows
    // none of its own.
    auto* editor = screen.findEditor();
    REQUIRE (editor != nullptr);
    const auto synthTitle = editor->getTitle();
    auto* row = devices.getHeaderRow();
    REQUIRE (row != nullptr);
    CHECK (editor->getHeaderRow() == row);
    CHECK (lower.getShownTools() == row);
    CHECK (row->getParentComponent() == &lower);
    CHECK (row->isVisible());
    CHECK (row->getY() == 0);
    CHECK (row->getHeight() == depth);
    CHECK (editor->getShownHeaderItems().empty());
    REQUIRE (editor->getHeader() != nullptr);
    CHECK_FALSE (editor->getHeader()->isVisible());
    CHECK (phazite::test::findComponentWithTitle (*row, "Synth's views") != nullptr);

    // The column's line from the top of the panel to its foot, at the column's right edge: the tabs left of it, no hairline
    // after them, the header right of it from the editor's content's left edge. Painted in the column's line's colour.
    const auto view = screen.devicesBounds();
    const auto line = lower.getColumnLine();
    REQUIRE_FALSE (line.isEmpty());
    CHECK (line.getY() == 0);
    CHECK (line.getBottom() == view.getY());
    CHECK (line.getX() == view.getX() + devices.getColumnLine().getX());
    CHECK (devices.getColumnLine().getRight() == devices.getColumnWidth());
    CHECK (devices.getColumnLine().getHeight() == devices.getHeight());
    CHECK (bar.getRight() <= line.getX());
    CHECK (lower.getToolsDivider().isEmpty());
    REQUIRE (devices.getHeaderLeft().has_value());
    CHECK (row->getX() == view.getX() + std::max (devices.getColumnWidth(), *devices.getHeaderLeft()));
    CHECK (row->getX() >= line.getRight());
    const auto image = lower.createComponentSnapshot (lower.getLocalBounds(), true, 1.0f);
    CHECK (image.getPixelAt (line.getX(), depth / 2) == p.border);

    // The mark: 2 pixels wide on the line's left, as tall as the Synth's line's card, in the text colour.
    const auto mark = devices.getShownMark();
    REQUIRE_FALSE (mark.isEmpty());
    CHECK (mark.getWidth() == juce::roundToInt (phazite::ui::TabTint::line));
    CHECK (mark.getRight() == devices.getColumnLine().getX());
    auto* synthSlot = devices.findPanel (synth);
    REQUIRE (synthSlot != nullptr);
    const auto synthLine = devices.getLocalArea (synthSlot, synthSlot->getLocalBounds());
    CHECK (mark.getY() >= synthLine.getY());
    CHECK (mark.getBottom() <= synthLine.getBottom());
    const auto viewImage = devices.createComponentSnapshot (devices.getLocalBounds(), true, 1.0f);
    CHECK (viewImage.getPixelAt (mark.getX(), mark.getCentreY()) == p.text);

    // The track's name at the row's right end, before the corner's buttons with a gap before them, the header ending before it.
    auto& tag = lower.getTrackTag();
    REQUIRE (tag.isVisible());
    CHECK (tag.getRight()
           == lower.getWidth() - phazite::ui::Shell::getPanelCornerWidth (phazite::ui::Shell::panelCornerButtons)
                  - phazite::ui::ToolRowTint::fromTabs);
    CHECK (row->getRight() <= tag.getX() - phazite::ui::ToolRowTint::fromTabs);

    // Another device shown: its header takes the row's place (the Synth's went with its editor), and the mark moves beside
    // its line.
    screen.show (delay);
    auto* delayRow = devices.getHeaderRow();
    REQUIRE (delayRow != nullptr);
    REQUIRE (screen.findEditor() != nullptr);
    CHECK (screen.findEditor()->getTitle() != synthTitle);
    CHECK (screen.findEditor()->getHeaderRow() == delayRow);
    CHECK (lower.getShownTools() == delayRow);
    CHECK (delayRow->getParentComponent() == &lower);
    CHECK (phazite::test::findComponentWithTitle (*delayRow, "Synth's views") == nullptr);
    auto* delaySlot = devices.findPanel (delay);
    REQUIRE (delaySlot != nullptr);
    const auto delayLine = devices.getLocalArea (delaySlot, delaySlot->getLocalBounds());
    CHECK (devices.getShownMark().getY() >= delayLine.getY());
    CHECK (devices.getShownMark().getBottom() <= delayLine.getBottom());
    CHECK (devices.getShownMark().getY() > mark.getY());

    // A device with no header (the EQ): nothing after the line, which stays, as does the mark.
    screen.show (eq);
    CHECK (devices.getHeaderRow() == nullptr);
    CHECK (lower.getShownTools() == nullptr);
    CHECK_FALSE (lower.getColumnLine().isEmpty());
    CHECK_FALSE (devices.getShownMark().isEmpty());
    CHECK (lower.getTrackTag().isVisible());

    // A track with no device: no header, no mark.
    REQUIRE (screen.app.registry.invoke ("track.add"));
    screen.context().getSongSelection().selectOnly (phazite::getAllPlaylistTracks (screen.context()).back());
    phazite::test::dispatchPendingMessages();
    CHECK (devices.getHeaderRow() == nullptr);
    CHECK (lower.getShownTools() == nullptr);
    CHECK (devices.getShownMark().isEmpty());

    // Another tab: its own tools after its tabs and a hairline, and no line through the row.
    lower.showTab (View::clipEditor);
    CHECK (lower.getColumnLine().isEmpty());
}

TEST_CASE ("Where the tab row narrows, the track's name goes first, then a device's views' tabs and its choices become their "
           "lists, then the least needed of its header go into the row's More menu, each still there and none cut short; the "
           "header never takes a second row")
{
    Screen screen;
    auto& lower = screen.lower();
    auto& devices = screen.devices();

    screen.forEachDevice (
        [&] (const phazite::DeviceType&, phazite::DeviceID)
        {
            for (auto width = 1280; width >= 560; width -= 40)
            {
                screen.app.window.setSize (width, 800);
                phazite::test::dispatchPendingMessages();
                auto* row = devices.getHeaderRow();

                if (row == nullptr)
                    return;

                auto* editor = screen.findEditor();
                REQUIRE (editor != nullptr);
                CAPTURE (width);
                CHECK (row->getHeight() == lower.getTabBarDepth());
                CHECK (row->getRight() <= lower.getWidth());
                CHECK (editor->getShownHeaderItems().empty());

                // Each control it wants is whole in the row, at least as wide as it narrows to and inside the row (before
                // the More button where that shows), or in the More menu, one item (or submenu) each.
                auto left = 0, inRow = 0;
                auto& more = row->getMoreButton();

                for (auto* control : getControls (*row))
                {
                    CAPTURE (control->getTitle());

                    if (row->isInMoreMenu (*control))
                    {
                        ++left;
                        CHECK_FALSE (control->isVisible());
                        continue;
                    }

                    if (! row->isInRow (*control))
                        continue; // not wanted in this mode

                    ++inRow;
                    CHECK_FALSE (row->isCutShort (*control));
                    CHECK (control->getWidth() > 0);
                    CHECK (control->getX() >= 0);
                    CHECK (control->getRight() <= (more.isVisible() ? more.getX() : row->getWidth()));
                }

                CHECK (row->getMoreMenu().getNumItems() == left);

                // The name goes before anything of the header narrows or leaves.
                auto* views = phazite::test::findComponentWithTitle (*row, editor->getTitle() + "'s views");
                const auto viewsNarrowed = views != nullptr && row->isInRow (*views)
                                           && std::count_if (views->getChildren().begin(), views->getChildren().end(),
                                                             [] (const juce::Component* child) { return child->isVisible(); })
                                                  == 1;

                if (lower.getTrackTag().isVisible())
                {
                    CHECK (left == 0);
                    CHECK_FALSE (viewsNarrowed);
                    CHECK (row->getIdealWidth() <= row->getWidth());
                }

                // The More button keeps its room wherever the row has a button's room at all (a narrower one, where the
                // panel is hardly wider than the column, shows nothing of the header).
                if (left > 0)
                {
                    if (row->getWidth() >= phazite::ui::ToolRowTint::button)
                        CHECK (more.isVisible());

                    CHECK_FALSE (lower.getTrackTag().isVisible());
                }

                // The views go into the menu only where nothing but the modes is left in the row.
                if (views != nullptr && row->isInMoreMenu (*views))
                    CHECK (inRow <= 1);
            }

            screen.app.window.setSize (1280, 800);
            phazite::test::dispatchPendingMessages();
        });
}

TEST_CASE ("At 1280 x 800 and 1920 x 1080, the window as it opens, every device's header is whole in the tab row, its More "
           "button not needed")
{
    Screen screen;
    auto& devices = screen.devices();

    screen.forEachDevice (
        [&] (const phazite::DeviceType&, phazite::DeviceID)
        {
            for (const auto size : { juce::Point<int> { 1280, 800 }, juce::Point<int> { 1920, 1080 } })
            {
                screen.app.window.setSize (size.x, size.y);
                phazite::test::dispatchPendingMessages();
                auto* row = devices.getHeaderRow();

                if (row == nullptr)
                    break;

                CAPTURE (size.x);
                CAPTURE (row->getWidth());
                CAPTURE (row->getIdealWidth());
                CHECK_FALSE (row->getMoreButton().isVisible());

                for (auto* control : getControls (*row))
                {
                    CAPTURE (control->getTitle());
                    CHECK_FALSE (row->isInMoreMenu (*control));
                    CHECK_FALSE (row->isCutShort (*control));
                }
            }

            screen.app.window.setSize (1280, 800);
            phazite::test::dispatchPendingMessages();
        });
}

TEST_CASE ("What a narrow tab row puts in its More menu does there what it does in the row: a switch ticked while on, a "
           "choice's options with the one chosen ticked")
{
    Screen screen;
    auto& devices = screen.devices();
    screen.show (screen.addEffect ("phaziteDelay"));
    auto* row = devices.getHeaderRow();
    REQUIRE (row != nullptr);
    auto* pingPong = phazite::test::findComponentWithTitle (*row, "Ping-Pong");
    auto* character = phazite::test::findComponentWithTitle (*row, "Character");
    REQUIRE (pingPong != nullptr);
    REQUIRE (character != nullptr);

    // The window narrowed until both are in the menu.
    for (auto width = 1280; width >= 600 && ! (row->isInMoreMenu (*pingPong) && row->isInMoreMenu (*character)); width -= 20)
    {
        screen.app.window.setSize (width, 800);
        phazite::test::dispatchPendingMessages();
    }

    REQUIRE (row->isInMoreMenu (*pingPong));
    REQUIRE (row->isInMoreMenu (*character));
    CHECK (row->getMoreButton().isVisible());

    const auto ticked = [row] (const std::vector<juce::String>& path)
    {
        const auto menu = row->getMoreMenu();
        const auto* item = phazite::test::findMenuItem (menu, path);
        REQUIRE (item != nullptr);
        return item->isTicked;
    };

    const auto run = [row] (const std::vector<juce::String>& path)
    {
        REQUIRE (phazite::test::runMenuItem (row->getMoreMenu(), path));
        phazite::test::dispatchPendingMessages();
    };

    const auto pingPongWas = ticked ({ "Ping-Pong" });
    run ({ "Ping-Pong" });
    CHECK (ticked ({ "Ping-Pong" }) != pingPongWas);

    const auto tapeWas = ticked ({ "Character", "Tape" });
    CHECK (ticked ({ "Character", "Clean" }) != tapeWas);
    run ({ "Character", tapeWas ? "Clean" : "Tape" });
    CHECK (ticked ({ "Character", "Tape" }) != tapeWas);
    CHECK (ticked ({ "Character", "Clean" }) == tapeWas);
}

TEST_CASE ("Tab goes to the shown device's header in the lower panel's tab row, then into its editor")
{
    Screen screen;
    auto& lower = screen.lower();
    screen.show (screen.addEffect ("phaziteCompressor"));
    auto* row = screen.devices().getHeaderRow();
    REQUIRE (row != nullptr);
    auto* editor = screen.findEditor();
    REQUIRE (editor != nullptr);

    const auto traverser = lower.createKeyboardFocusTraverser();
    REQUIRE (traverser != nullptr);
    const auto order = traverser->getAllComponents (&lower);
    const auto indexOf = [&order] (const std::function<bool (juce::Component*)>& matches)
    {
        const auto found = std::find_if (order.begin(), order.end(), matches);
        return found == order.end() ? -1 : (int) std::distance (order.begin(), found);
    };

    // The panel's tabs take no keyboard focus (JUCE's TabBarButton), so the header's controls come first, then the editor's.
    const auto firstHeader = indexOf ([row] (juce::Component* each) { return row->isParentOf (each); });
    const auto firstEditor = indexOf ([editor] (juce::Component* each) { return editor->isParentOf (each); });
    REQUIRE (firstHeader >= 0);
    REQUIRE (firstEditor >= 0);

    for (int i = 0; i < (int) order.size(); ++i)
        if (row->isParentOf (order[(size_t) i]))
            CHECK (i < firstEditor);
}

TEST_CASE ("The keys stay in the Devices view as another track's device shows there and the clip editor's tab goes or comes, never "
           "on to a control of the device's header")
{
    // JUCE gives the keys of what it hides to the first control it finds, which since the header moved into the tab row was the
    // header's first: with the keys in the Devices view (F6), a bus selected put them on its Reverb's Room, which Enter
    // would choose, and the master on its Multiband's Low Cut, which an arrow key would turn.
    Screen screen;
    auto& song = *phazite::findSong (screen.context());
    auto& selection = screen.context().getSongSelection();
    screen.setInstrument ("phaziteSynth");
    REQUIRE (screen.app.registry.invoke ("track.add"));
    const auto other = phazite::getAllPlaylistTracks (screen.context()).back();
    REQUIRE (other != screen.track);
    phazite::addEffect (screen.context(), other, screen.findType ("phaziteCompressor"));
    const auto bus = phazite::insertFolder (song, {}, nullptr);
    phazite::setTrackName (song, bus, "Space");
    phazite::addEffect (screen.context(), bus, screen.findType ("phaziteReverb"));
    auto& lower = screen.lower();
    const auto focused = [] { return juce::Component::getCurrentlyFocusedComponent(); };

    const auto select = [&] (phazite::TrackID which)
    {
        selection.selectOnly (which);
        phazite::test::dispatchPendingMessages();
    };

    select (screen.track);
    lower.showTab (View::clipEditor);
    REQUIRE (screen.app.registry.invoke ("view.devices")); // F6, from another tab: it hides the panel where they show already
    phazite::test::dispatchPendingMessages();
    REQUIRE (focused() == &screen.devices());

    // The bus holds no clips, so the clip editor's tab goes; the track's again, and it comes; and a track to a track.
    for (const auto which : { bus, screen.track, other, bus, other, screen.track })
    {
        select (which);
        REQUIRE (screen.devices().getHeaderRow() != nullptr);
        CHECK (lower.getTabNames().size() == (which == bus ? 1 : 2));
        CHECK (focused() == &screen.devices());
    }

    // A control of the device's editor or of its header had them, which goes with the device: the Devices view has them then.
    for (const auto inHeader : { false, true })
    {
        CAPTURE (inHeader);

        for (const auto to : { bus, other })
        {
            select (screen.track);
            auto* editor = screen.findEditor();
            REQUIRE (editor != nullptr);
            juce::Component& holder = inHeader ? static_cast<juce::Component&> (*screen.devices().getHeaderRow()) : *editor;
            const auto controls = holder.createKeyboardFocusTraverser()->getAllComponents (&holder);
            REQUIRE_FALSE (controls.empty());
            controls.front()->grabKeyboardFocus();
            REQUIRE (holder.isParentOf (focused()));
            select (to);
            REQUIRE (focused() != nullptr);
            CHECK_FALSE (screen.devices().getHeaderRow()->isParentOf (focused()));
            CHECK ((focused() == &screen.devices() || screen.devices().isParentOf (focused())));
        }
    }

    // The clip editor had them, whose tab goes: the view that shows in its place takes them, itself.
    select (screen.track);
    REQUIRE (screen.app.registry.invoke ("view.pianoRoll"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (lower.getShownTab() == View::clipEditor);
    REQUIRE (lower.isParentOf (focused()));
    select (bus);
    CHECK (lower.getShownTab() == View::devices);
    CHECK (focused() == &screen.devices());

    // A control of the header that leaves it, as the narrow row or another mode has it: the view, not the header's first.
    select (other);
    lower.showTab (View::devices);
    phazite::test::dispatchPendingMessages();
    {
        auto* row = screen.devices().getHeaderRow();
        REQUIRE (row != nullptr);
        const auto controls = row->createKeyboardFocusTraverser()->getAllComponents (row);
        REQUIRE (controls.size() > 1);
        controls.back()->grabKeyboardFocus();
        REQUIRE (row->isParentOf (focused()));
        auto* leaving = focused();

        while (leaving->getParentComponent() != row)
            leaving = leaving->getParentComponent();

        leaving->setVisible (false);
        CHECK (focused() == &screen.devices());
        row->update();
    }

    // The upper row hidden with the keys in the playlist (the lower panel's Maximize): the lower row's view.
    select (other);
    REQUIRE (lower.getShownTab() == View::devices);
    REQUIRE (screen.app.registry.invoke ("view.playlist"));
    phazite::test::dispatchPendingMessages();
    auto& upper = screen.app.shell.getPanel (Panel::song);
    REQUIRE (upper.isParentOf (focused()));
    upper.setVisible (false);
    CHECK (focused() == &screen.devices());
    upper.setVisible (true);

    // The clip editor beside the devices, with the keys, its tab the only one of its area: a bus leaves that area none.
    REQUIRE (lower.onMove != nullptr);
    lower.onMove (View::devices, { Panel::editor, 1 }, -1);
    select (screen.track);
    auto& row = dynamic_cast<ViewRow&> (screen.app.shell.getPanel (Panel::editor));
    REQUIRE (row.getArea (0).getTabNames() == juce::StringArray { "Piano roll" });
    REQUIRE (row.getArea (1).getTabNames() == juce::StringArray { "Devices" });
    auto* pianoRoll = phazite::test::findComponentWithTitle (row.getArea (0), "Piano roll");
    REQUIRE (pianoRoll != nullptr);
    pianoRoll->grabKeyboardFocus();
    REQUIRE (row.getArea (0).isParentOf (focused()));
    select (bus);
    CHECK (row.getArea (0).getTabNames().isEmpty());
    CHECK (focused() == &screen.devices());
    REQUIRE (screen.app.registry.invoke ("view.resetViewPlaces"));
}

TEST_CASE ("A choice of the header with the keys keeps them as its buttons become its list and its buttons again")
{
    Screen screen;
    screen.show (screen.addEffect ("phaziteCompressor"));
    auto* row = screen.devices().getHeaderRow();
    REQUIRE (row != nullptr);
    const auto focused = [] { return juce::Component::getCurrentlyFocusedComponent(); };

    // The modes, each a button in the row; what holds them is the row's own child, narrowed here as the row narrows it.
    const auto order = row->createKeyboardFocusTraverser()->getAllComponents (row);
    REQUIRE_FALSE (order.empty());
    auto* choice = order.front();
    choice->grabKeyboardFocus();
    REQUIRE (focused() == choice);

    while (choice->getParentComponent() != row)
        choice = choice->getParentComponent();

    const auto whole = choice->getWidth();
    choice->setSize (whole / 2, choice->getHeight());
    REQUIRE_FALSE (order.front()->isShowing()); // the list, in the buttons' place
    CHECK (choice->isParentOf (focused()));
    choice->setSize (whole, choice->getHeight());
    REQUIRE (order.front()->isShowing());
    REQUIRE (choice->isParentOf (focused()));
    const auto* option = dynamic_cast<juce::Button*> (focused()); // the mode in effect's
    REQUIRE (option != nullptr);
    CHECK (option->getToggleState());
}

TEST_CASE ("While two of a device's views show side by side, one line runs under both their tabs in the tab row, none on to the "
           "third's; a click that shows other views moves it")
{
    // A line under each read as two tabs chosen at once, beside the panel's own (the review of 2026-12-21).
    Screen screen;
    screen.app.window.setSize (1920, 1080);
    phazite::test::dispatchPendingMessages();
    screen.show (screen.setInstrument ("phaziteSynth"));
    auto* row = screen.devices().getHeaderRow();
    auto* editor = screen.findEditor();
    REQUIRE (row != nullptr);
    REQUIRE (editor != nullptr);
    REQUIRE (editor->getNumViews() == 3);

    // Midway between two views' tabs, at their foot: the line's colour, or not.
    const auto isJoined = [&] (int view)
    {
        auto* tab = editor->getViewTab (view);
        auto* next = editor->getViewTab (view + 1);
        REQUIRE (tab != nullptr);
        REQUIRE (next != nullptr);
        auto* bar = tab->getParentComponent();
        REQUIRE (bar == next->getParentComponent());
        const auto image = bar->createComponentSnapshot (bar->getLocalBounds(), true, 1.0f);
        const auto text = phazite::ui::getPalette (*bar).text;
        return image.getPixelAt ((tab->getRight() + next->getX()) / 2, tab->getBottom() - 1) == text;
    };

    REQUIRE (editor->isViewShown (0));
    REQUIRE (editor->isViewShown (1));
    REQUIRE_FALSE (editor->isViewShown (2));
    CHECK (isJoined (0));
    CHECK_FALSE (isJoined (1));

    phazite::test::Mouse (*editor->getViewTab (2)).click (editor->getViewTab (2)->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    REQUIRE (editor->isViewShown (2));

    for (int view = 0; view < 2; ++view)
        CHECK (isJoined (view) == (editor->isViewShown (view) && editor->isViewShown (view + 1)));
}

TEST_CASE ("A device's values in the tab row are in its colour, as its editor's are")
{
    // The Multiband's crossovers were in the accent there, as the row isn't inside the editor that gives them its colour.
    Screen screen;
    screen.show (screen.addEffect ("phaziteMultiband"));
    auto* row = screen.devices().getHeaderRow();
    auto* editor = screen.findEditor();
    REQUIRE (row != nullptr);
    REQUIRE (editor != nullptr);
    const auto tint = phazite::ui::getDeviceTint (*editor);
    CHECK (tint != phazite::ui::getPalette (*editor).accent);
    auto strips = 0;

    for (auto* strip : phazite::test::findAll<phazite::ui::ValueStrip> (*row))
    {
        CHECK (strip->findColour (juce::Slider::rotarySliderFillColourId, true) == tint);
        ++strips;
    }

    CHECK (strips == 3);
}

TEST_CASE ("A device's own window keeps its header at the editor's top, as it was")
{
    Screen screen;
    const auto compressor = screen.addEffect ("phaziteCompressor");
    phazite::ui::DeviceWindowContent content (screen.context(), compressor);
    REQUIRE (content.hasEditor());
    phazite::test::TestWindow window (content, content.getWidth(), content.getHeight());
    auto* editor = dynamic_cast<phazite::ui::DeviceEditorBase*> (content.getEditor());
    REQUIRE (editor != nullptr);
    CHECK (editor->getHeaderRow() == nullptr);
    REQUIRE (editor->getHeader() != nullptr);
    CHECK (editor->getHeader()->isVisible());
    CHECK (editor->getHeader()->getY() <= phazite::ui::DeviceEditorBase::margin);
    CHECK_FALSE (editor->getShownHeaderItems().empty());
}

TEST_CASE ("A device in a container has its header right of the container's macros, over its editor, and the mark beside the "
           "container's line")
{
    Screen screen;
    auto& lower = screen.lower();
    auto& devices = screen.devices();
    const auto compressor = screen.addEffect ("phaziteCompressor");
    const auto container = phazite::groupIntoContainer (screen.context(), { compressor });
    REQUIRE (container.isValid());
    phazite::test::dispatchPendingMessages();
    screen.show (compressor);

    auto* row = devices.getHeaderRow();
    auto* editor = screen.findEditor();
    REQUIRE (row != nullptr);
    REQUIRE (editor != nullptr);
    CHECK (lower.getShownTools() == row);

    // The editor sits right of the macros, which sit right of the column: the header starts at the editor's content.
    const auto editorInView = devices.getLocalArea (editor, editor->getLocalBounds());
    CHECK (editorInView.getX() > devices.getColumnWidth());
    REQUIRE (devices.getHeaderLeft().has_value());
    CHECK (*devices.getHeaderLeft() == editorInView.getX() + phazite::ui::DeviceEditorBase::margin);
    CHECK (row->getX() == screen.devicesBounds().getX() + *devices.getHeaderLeft());

    // The mark beside the container's line, the line the column lights.
    auto* slot = devices.findPanel (container);
    REQUIRE (slot != nullptr);
    const auto containerLine = devices.getLocalArea (slot, slot->getLocalBounds());
    const auto mark = devices.getShownMark();
    REQUIRE_FALSE (mark.isEmpty());
    CHECK (mark.getY() >= containerLine.getY());
    CHECK (mark.getBottom() <= containerLine.getBottom());
}

TEST_CASE ("The Drum Sampler's kit's name stands at its header's left in the tab row, over the pads it names, not beside the "
           "track's name at the row's end")
{
    Screen screen;
    auto& lower = screen.lower();
    screen.app.window.setSize (1920, 1080);
    phazite::test::dispatchPendingMessages();
    screen.show (screen.setInstrument ("phaziteDrums"));
    auto* row = screen.devices().getHeaderRow();
    auto* editor = dynamic_cast<phazite::ui::DrumSamplerEditor*> (screen.findEditor());
    REQUIRE (row != nullptr);
    REQUIRE (editor != nullptr);
    REQUIRE (lower.getTrackTag().isVisible());
    const auto name = editor->getShownKitName();
    auto* kit = phazite::test::findComponentWithTitle (*row, name);
    REQUIRE (kit != nullptr);
    REQUIRE (kit->isShowing());

    // Where its letters are: the columns its picture paints, on nothing (it paints no ground of its own).
    const auto image = kit->createComponentSnapshot (kit->getLocalBounds(), true, 1.0f);
    auto inkLeft = -1, inkRight = -1;

    for (int x = 0; x < image.getWidth(); ++x)
        for (int y = 0; y < image.getHeight(); ++y)
            if (image.getPixelAt (x, y).getAlpha() > 0)
            {
                inkLeft = inkLeft < 0 ? x : inkLeft;
                inkRight = x;
                break;
            }

    REQUIRE (inkLeft >= 0);
    const auto nameWidth =
        juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (phazite::ui::DeviceLayout::getTitleFont(), name)));
    CAPTURE (kit->getWidth());
    CAPTURE (nameWidth);
    CHECK (kit->getWidth() > 2 * nameWidth); // its item takes the room the header has spare
    CHECK (inkLeft <= 2);
    CHECK (inkRight <= nameWidth + 2);

    // So it stands in the row's first half, far from the track's name at the row's end.
    const auto inArea = lower.getLocalArea (kit, kit->getLocalBounds());
    CHECK (inArea.getX() + inkRight < row->getX() + row->getWidth() / 2);
}

TEST_CASE ("A frozen track's device has its header off and faint, as its editor is, until the track is unfrozen")
{
    Screen screen;
    auto& devices = screen.devices();
    screen.setInstrument ("phaziteSynth");
    const auto delay = screen.addEffect ("phaziteDelay");
    auto* song = phazite::findSong (screen.context());
    REQUIRE (song != nullptr);
    const auto clip = phazite::test::addMidiClip (*song, screen.track, { phazite::test::at (0.0), phazite::test::at (4.0) });
    phazite::test::addMidiNote (*song, clip, 60, phazite::test::at (0.0), phazite::test::lasting (1.0));
    phazite::test::dispatchPendingMessages();
    screen.show (delay);
    REQUIRE (devices.getHeaderRow() != nullptr);
    CHECK (devices.getHeaderRow()->isEnabled());

    // Frozen: its render waited for.
    REQUIRE (phazite::getWhyNotFreeze (screen.context(), screen.track).isEmpty());
    std::optional<juce::Result> result;
    const auto render = phazite::startFreeze (screen.context(), screen.track, [&result] (const juce::Result& r) { result = r; });
    REQUIRE (render != nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&result] { return result.has_value(); }));
    REQUIRE (result->wasOk());
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::isFrozenDevice (screen.context(), delay));

    auto* row = devices.getHeaderRow();
    REQUIRE (row != nullptr);
    CHECK_FALSE (row->isEnabled());
    CHECK (row->getAlpha() == doctest::Approx (phazite::ui::FrozenTint::frozenDevice).epsilon (0.01)); // kept as a byte

    phazite::unfreezeTrack (screen.context(), screen.track);
    phazite::test::dispatchPendingMessages();
    row = devices.getHeaderRow();
    REQUIRE (row != nullptr);
    CHECK (row->isEnabled());
    CHECK (row->getAlpha() == doctest::Approx (1.0f));
}

TEST_CASE ("The chain column widens to the lower panel's tabs where they are wider, so that its line stays right of them")
{
    Screen screen;
    auto& lower = screen.lower();
    auto& devices = screen.devices();
    screen.show (screen.addEffect ("phaziteDelay"));
    const auto ownWidth = devices.getColumnWidth();

    // The tabs' right end, in the devices view.
    const auto tabsRight = [&]
    {
        auto& bar = lower.getTabbedButtonBar();
        auto right = 0;

        for (int i = 0; i < bar.getNumTabs(); ++i)
            if (auto* tab = bar.getTabButton (i); tab != nullptr && tab->isVisible())
                right = std::max (right, devices.getLocalArea (tab, tab->getLocalBounds()).getRight());

        return right;
    };

    CHECK (devices.getColumnWidth() >= tabsRight());

    // Every view in the lower panel: its tabs reach past the column's own width, and the column follows them, with its line
    // and the header after it.
    REQUIRE (lower.onMove != nullptr);

    for (const auto view : { View::playlist, View::mixer })
        if (! lower.holds (view))
        {
            lower.onMove (view, lower.getPlace(), -1);
            phazite::test::dispatchPendingMessages();
        }

    lower.showTab (View::devices);
    phazite::test::dispatchPendingMessages();
    REQUIRE (lower.getShownTab() == View::devices);
    CHECK (tabsRight() > ownWidth);
    CHECK (devices.getColumnWidth() >= tabsRight());
    CHECK (lower.getColumnLine().getX() >= lower.getLocalArea (&devices, juce::Rectangle<int> (tabsRight(), 0, 0, 0)).getX());
    REQUIRE (devices.getHeaderRow() != nullptr);
    CHECK (devices.getHeaderRow()->getX() >= lower.getColumnLine().getRight());
}

TEST_CASE ("A device removed takes its header out of the tab row, and Undo brings both back")
{
    Screen screen;
    auto& lower = screen.lower();
    auto& devices = screen.devices();
    const auto delay = screen.addEffect ("phaziteDelay");
    screen.show (delay);
    REQUIRE (devices.getHeaderRow() != nullptr);
    CHECK (lower.getShownTools() == devices.getHeaderRow());

    phazite::removeDevice (screen.context(), delay);
    phazite::test::dispatchPendingMessages();
    CHECK (devices.getHeaderRow() == nullptr);
    CHECK (lower.getShownTools() == nullptr);

    REQUIRE (screen.app.registry.invoke ("edit.undo"));
    phazite::test::dispatchPendingMessages();
    screen.show (delay);
    REQUIRE (devices.getHeaderRow() != nullptr);
    CHECK (lower.getShownTools() == devices.getHeaderRow());
    CHECK (devices.getHeaderRow()->getParentComponent() == &lower);
}

TEST_CASE ("A device's header that widens as its mode changes takes the track's name's room before anything leaves for the "
           "More menu, and gives it back as it narrows")
{
    Screen screen;
    auto& lower = screen.lower();
    auto& devices = screen.devices();
    screen.show (screen.addEffect ("phaziteCompressor"));
    auto* editor = screen.findEditor();
    REQUIRE (editor != nullptr);
    auto* modes = editor->getModeTabs();
    REQUIRE (modes != nullptr);
    REQUIRE (modes->getNumTabs() > 1);

    const auto choose = [&] (int mode)
    {
        modes->getTab (mode).triggerClick();
        phazite::test::dispatchPendingMessages();
        REQUIRE (modes->getChosen() == mode);
    };

    // What the row shows keeps the order: the name only while the whole header fits beside it.
    const auto checkOrder = [&]
    {
        auto* row = devices.getHeaderRow();
        REQUIRE (row != nullptr);
        auto left = 0;

        for (auto* control : getControls (*row))
            left += row->isInMoreMenu (*control) ? 1 : 0;

        if (lower.getTrackTag().isVisible())
        {
            CHECK (left == 0);
            CHECK (row->getIdealWidth() <= row->getWidth());
            CHECK (row->getRight() <= lower.getTrackTag().getX());
        }
    };

    for (int mode = 0; mode < modes->getNumTabs(); ++mode)
    {
        CAPTURE (mode);
        choose (mode);

        // The narrowest window where the name shows beside this mode's header.
        auto width = 600;

        for (; width <= 2400; width += 8)
        {
            screen.app.window.setSize (width, 800);
            phazite::test::dispatchPendingMessages();

            if (lower.getTrackTag().isVisible())
                break;
        }

        REQUIRE (lower.getTrackTag().isVisible());
        CAPTURE (width);

        // Each other mode, as the window stays: the row and the name laid out again for it.
        for (int other = 0; other < modes->getNumTabs(); ++other)
        {
            CAPTURE (other);
            choose (other);
            checkOrder();
        }

        choose (mode);
        checkOrder();
        CHECK (lower.getTrackTag().isVisible());
    }
}

TEST_CASE ("A value of the header that leaves the narrow tab row is in its More menu by its name, which opens it beside the "
           "menu to drag as one undo step, until its device stops showing")
{
    Screen screen;
    auto& devices = screen.devices();
    const auto delay = screen.addEffect ("phaziteDelay");
    screen.show (screen.addEffect ("phaziteMultiband"));
    auto* row = devices.getHeaderRow();
    REQUIRE (row != nullptr);

    // The window narrowed until a crossover's strip leaves the row.
    const auto countLeft = [row]
    {
        auto left = 0;

        for (auto* control : getControls (*row))
            left += row->isInMoreMenu (*control) ? 1 : 0;

        return left;
    };

    for (auto width = 1280; width >= 400 && countLeft() == 0; width -= 20)
    {
        screen.app.window.setSize (width, 800);
        phazite::test::dispatchPendingMessages();
    }

    REQUIRE (countLeft() > 0);
    const auto menu = row->getMoreMenu();
    juce::StringArray values;

    for (juce::PopupMenu::MenuItemIterator items (menu); items.next();)
    {
        const auto& item = items.getItem();

        if (item.subMenu == nullptr && item.text.endsWith (juce::String::fromUTF8 ("\xe2\x80\xa6")))
        {
            CAPTURE (item.text);
            CHECK (item.isEnabled);
            CHECK (item.action != nullptr);
            values.add (item.text);
        }
    }

    REQUIRE_FALSE (values.isEmpty());

    // The box a value's item opens: over the window, as the window's other pop-ups are (Popups.h), not a window of its own,
    // which JUCE would place by the screen's display (a machine without a screen, as Linux CI's, has none).
    const auto open = [&]() -> juce::CallOutBox*
    {
        REQUIRE (phazite::test::runMenuItem (row->getMoreMenu(), { values[0] }));
        auto* window = row->getTopLevelComponent();
        REQUIRE (window != nullptr);

        for (auto* box : phazite::test::findAll<juce::CallOutBox> (*window))
            if (box->isVisible())
            {
                CHECK (box->getParentComponent() == window);
                CHECK_FALSE (box->isOnDesktop());
                return box;
            }

        return nullptr;
    };

    // Dragged, the value changes, as one undo step.
    {
        phazite::test::UndoCheck undo (screen.context());
        juce::Component::SafePointer<juce::CallOutBox> box (open());
        REQUIRE (box != nullptr);
        auto* strip = phazite::test::findAll<phazite::ui::ValueStrip> (*box).getFirst();
        REQUIRE (strip != nullptr);
        CHECK (strip->isShowing());
        undo.check ("Drag the value beside the menu",
                    [&]
                    {
                        const auto before = strip->getValue();
                        phazite::test::Mouse mouse (*strip);
                        const auto centre = strip->getLocalBounds().getCentre();
                        mouse.press (centre);
                        mouse.dragTo (centre + juce::Point<int> (60, -60));
                        mouse.release();
                        CHECK (strip->getValue() != doctest::Approx (before));
                    });
        CHECK (undo.getNumSteps() == 1);

        // Still open after the step, its Undo and its Redo, as nothing turned the message loop: JUCE's call-out closes itself
        // at its timer's tick, 200 ms after it opens, where the program isn't the foreground one, which a test never is.
        REQUIRE (box != nullptr);
        CHECK (box->isVisible());
        box->dismiss();
        CHECK (phazite::test::dispatchMessagesUntil ([&box] { return box == nullptr; }));
    }

    // Open, and another device shown without a click in it: the box closes at once with the editor whose value it is.
    {
        juce::Component::SafePointer<juce::CallOutBox> box (open());
        REQUIRE (box != nullptr);
        devices.showDevice (delay);
        CHECK ((box == nullptr || ! box->isVisible()));
        CHECK (phazite::test::dispatchMessagesUntil ([&box] { return box == nullptr; }));
    }
}
