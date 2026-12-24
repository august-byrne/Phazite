// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's areas of views (src/ui/shell/Panels.h; the owner, 2026-11-01: "the user should be able to drag the mixer
// tab down into the bottom panel, or the piano roll up"): where each view is, a tab dragged to the other area, the keys that
// show a view wherever it is, an area left without views, and Reset View Places.
#include "AppScreen.h"
#include "TestClips.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/ProjectContext.h"
#include "services/Settings.h"
#include "ui/components/Controls.h"
#include "ui/components/ToolRow.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/MixerView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/ClipComponent.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/shell/ActivityBar.h"
#include "ui/shell/PanelLayout.h"
#include "ui/shell/Panels.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

using phazite::ui::Panel;
using phazite::ui::View;
using phazite::ui::ViewArea;
using phazite::ui::ViewPlaces;
using phazite::ui::ViewRow;

TEST_CASE ("View places: each view in one area, moved before another or after them, and kept as text")
{
    ViewPlaces places;
    CHECK (places.getPlace (View::mixer) == phazite::ui::ViewPlace { Panel::song, 0 });
    CHECK (places.getPlace (View::devices) == phazite::ui::ViewPlace { Panel::editor, 0 });

    // The mixer down, after the lower area's views; the piano roll up, before the playlist.
    places.move (View::mixer, { Panel::editor, 0 });
    CHECK (places.upper[0] == std::vector { View::playlist });
    CHECK (places.lower[0] == std::vector { View::clipEditor, View::devices, View::mixer });
    places.move (View::clipEditor, { Panel::song, 0 }, 0);
    CHECK (places.upper[0] == std::vector { View::clipEditor, View::playlist });
    CHECK (places.lower[0] == std::vector { View::devices, View::mixer });

    // Along its own area: the devices after the mixer.
    places.move (View::devices, { Panel::editor, 0 }, 2);
    CHECK (places.lower[0] == std::vector { View::mixer, View::devices });

    // As the settings keep them, and back; anything that isn't every view once is where they start.
    CHECK (places.toString() == juce::String ("clipEditor,playlist;mixer,devices"));
    CHECK (ViewPlaces::fromString (places.toString()) == places);
    CHECK (ViewPlaces::fromString ({}) == ViewPlaces());
    CHECK (ViewPlaces::fromString ("playlist,mixer;clipEditor") == ViewPlaces());
    CHECK (ViewPlaces::fromString ("playlist,mixer,mixer;clipEditor,devices") == ViewPlaces());
    CHECK (ViewPlaces::fromString ("playlist,piano;clipEditor,devices,mixer") == ViewPlaces());
    CHECK (ViewPlaces::fromString (";playlist,mixer,clipEditor,devices").isEmpty (Panel::song));
}

TEST_CASE ("A view's tab dragged to the other area goes there and shows, the settings keep it, and its key shows it there")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto* upperRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::song));
    auto* lowerRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::editor));
    REQUIRE (upperRow != nullptr);
    REQUIRE (lowerRow != nullptr);
    auto* upper = &upperRow->getArea (0);
    auto* lower = &lowerRow->getArea (0);
    CHECK (upper->getTabNames() == juce::StringArray { "Playlist", "Mixer" });

    // The mixer's tab, pressed and moved, starts a drag that carries the mixer.
    auto* mixerTab = upper->getTabbedButtonBar().getTabButton (1);
    REQUIRE (mixerTab != nullptr);
    phazite::test::Mouse mouse (*mixerTab);
    mouse.press (mixerTab->getLocalBounds().getCentre());
    mouse.dragTo (mixerTab->getLocalBounds().getCentre() + juce::Point<int> (12, 0));
    CHECK (screen.shell.isDragAndDropActive());
    CHECK (phazite::ui::readViewDrag (screen.shell.getCurrentDragDescription()) == View::mixer);
    mouse.release();
    phazite::test::dispatchPendingMessages();

    // Over the lower area's views, a tint and where it would go; dropped, it is there, after them, and shows.
    const juce::DragAndDropTarget::SourceDetails mixerDrag (phazite::ui::makeViewDrag (View::mixer), nullptr,
                                                            lower->getLocalBounds().getCentre());
    REQUIRE (lower->isInterestedInDragSource (mixerDrag));
    lower->itemDragEnter (mixerDrag);
    CHECK (lower->getDropIndex() == -1);
    CHECK (lower->isShowing());
    lower->itemDropped (mixerDrag);
    CHECK_FALSE (lower->getDropIndex().has_value());
    CHECK (upper->getTabNames() == juce::StringArray { "Playlist" });
    CHECK (lower->getTabNames() == juce::StringArray { "Piano roll", "Devices", "Mixer" });
    CHECK (lower->getShownTab() == View::mixer);
    CHECK (screen.services.settings.get (phazite::Settings::viewPlaces) == juce::String ("playlist;clipEditor,devices,mixer"));

    // In the lower panel, F9 shows it, or hides the panel while it shows it, as F7 does the piano roll.
    lower->showTab (View::clipEditor);
    REQUIRE (screen.registry.invoke ("view.mixer"));
    CHECK (lower->getShownTab() == View::mixer);
    REQUIRE (screen.registry.invoke ("view.mixer"));
    CHECK_FALSE (lower->isShowing());
    REQUIRE (screen.registry.invoke ("view.mixer"));
    CHECK (lower->isShowing());
    CHECK (lower->getShownTab() == View::mixer);

    // The devices up, dropped on the upper area's first tab: before the playlist, and F6 shows them there.
    const juce::DragAndDropTarget::SourceDetails devicesDrag (phazite::ui::makeViewDrag (View::devices), nullptr, { 1, 1 });
    upper->itemDropped (devicesDrag);
    CHECK (upper->getTabNames() == juce::StringArray { "Devices", "Playlist" });
    CHECK (lower->getTabNames() == juce::StringArray { "Piano roll", "Mixer" });
    REQUIRE (screen.registry.invoke ("view.devices"));
    CHECK (upper->getShownTab() == View::devices);
}

TEST_CASE ("An area left without views hides, and Reset View Places puts every view back where it starts")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto* upperRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::song));
    auto* lowerRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::editor));
    REQUIRE (upperRow != nullptr);
    REQUIRE (lowerRow != nullptr);
    auto* upper = &upperRow->getArea (0);
    auto* lower = &lowerRow->getArea (0);
    const auto* reset = screen.registry.find ("view.resetViewPlaces");
    REQUIRE (reset != nullptr);
    CHECK_FALSE (reset->isEnabled());

    // Both of the upper area's views down: it hides, and the lower one fills the centre.
    for (const auto view : { View::playlist, View::mixer })
        lower->itemDropped ({ phazite::ui::makeViewDrag (view), nullptr, lower->getLocalBounds().getCentre() });

    CHECK (upper->isEmpty());
    CHECK_FALSE (upper->isShowing());
    CHECK (lower->isShowing());
    CHECK (lowerRow->getY() == 0);
    CHECK (reset->isEnabled());

    REQUIRE (screen.registry.invoke ("view.resetViewPlaces"));
    CHECK (upper->getTabNames() == juce::StringArray { "Playlist", "Mixer" });
    CHECK (lower->getTabNames() == juce::StringArray { "Piano roll", "Devices" });
    CHECK (upper->isShowing());
    CHECK (lower->isShowing());
    CHECK_FALSE (reset->isEnabled());
}

TEST_CASE ("View places: a view beside a row's area, at most two areas a row, a lone area on the left, and kept as text")
{
    ViewPlaces places;
    CHECK (places.hasRoomBeside (Panel::song));

    // The mixer to the right of the playlist: the upper row has two areas, and room for no more.
    places.placeBeside (View::mixer, Panel::song, false);
    CHECK (places.upper[0] == std::vector { View::playlist });
    CHECK (places.upper[1] == std::vector { View::mixer });
    CHECK (places.getPlace (View::mixer) == phazite::ui::ViewPlace { Panel::song, 1 });
    CHECK_FALSE (places.hasRoomBeside (Panel::song));
    CHECK (places.toString() == juce::String ("playlist|mixer;clipEditor,devices"));
    CHECK (ViewPlaces::fromString (places.toString()) == places);

    // The piano roll to the left of the devices, in the lower row; then beside a full row, it joins the area on that side.
    places.placeBeside (View::clipEditor, Panel::editor, true);
    CHECK (places.lower[0] == std::vector { View::clipEditor });
    CHECK (places.lower[1] == std::vector { View::devices });
    places.placeBeside (View::clipEditor, Panel::song, true);
    CHECK (places.upper[0] == std::vector { View::playlist, View::clipEditor });
    CHECK (places.lower[0] == std::vector { View::devices }); // the lone area went left
    CHECK (places.lower[1].empty());

    // The last views out of a row leave it empty; a view placed beside an empty row goes into it.
    places.move (View::devices, { Panel::song, 1 });
    CHECK (places.isEmpty (Panel::editor));
    places.placeBeside (View::mixer, Panel::editor, false);
    CHECK (places.lower[0] == std::vector { View::mixer });
    CHECK (ViewPlaces::fromString ("playlist|mixer|clipEditor;devices") == ViewPlaces()); // three areas in a row
}

TEST_CASE (
    "A tab dropped on an area's side tiles it beside, on its edge toward an empty row brings that row back, and the line between two areas resizes them")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto* upperRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::song));
    auto* lowerRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::editor));
    REQUIRE (upperRow != nullptr);
    REQUIRE (lowerRow != nullptr);
    auto& playlistArea = upperRow->getArea (0);
    auto& pianoArea = lowerRow->getArea (0);

    // The piano roll over the playlist's right edge: the side tinted, and dropped, it shows beside the playlist.
    const auto rightEdge = playlistArea.getLocalBounds().withTrimmedTop (60).getCentre().withX (playlistArea.getWidth() - 10);
    const juce::DragAndDropTarget::SourceDetails toRight (phazite::ui::makeViewDrag (View::clipEditor), nullptr, rightEdge);
    playlistArea.itemDragEnter (toRight);
    CHECK (playlistArea.getDrop() == ViewArea::Drop::right);
    playlistArea.itemDropped (toRight);
    auto& beside = upperRow->getArea (1);
    CHECK (beside.isShowing());
    CHECK (beside.getTabNames() == juce::StringArray { "Piano roll" });
    CHECK (beside.getX() > playlistArea.getRight());
    CHECK (std::abs (beside.getWidth() - playlistArea.getWidth()) <= phazite::ui::Shell::dividerSize + 1); // half each
    CHECK (screen.services.settings.get (phazite::Settings::viewPlaces) == juce::String ("playlist,mixer|clipEditor;devices"));

    // A full row's areas take no more beside them: the side of either is their tabs.
    const juce::DragAndDropTarget::SourceDetails devicesAtSide (phazite::ui::makeViewDrag (View::devices), nullptr, rightEdge);
    playlistArea.itemDragEnter (devicesAtSide);
    CHECK (playlistArea.getDrop() == ViewArea::Drop::tabs);
    playlistArea.itemDragExit (devicesAtSide);

    // The line between them, dragged right, gives the left more of the row.
    const auto leftBefore = playlistArea.getWidth();
    phazite::ui::PanelDivider* line = nullptr;

    for (auto* divider : phazite::test::findAll<phazite::ui::PanelDivider> (*upperRow))
        if (divider->isShowing())
            line = divider;

    REQUIRE (line != nullptr);
    phazite::test::Mouse mouse (*line);
    mouse.press (line->getLocalBounds().getCentre());
    mouse.dragTo (line->getLocalBounds().getCentre() + juce::Point<int> (60, 0));
    mouse.release();
    CHECK (playlistArea.getWidth() == leftBefore + 60);

    // Every view out of the lower row: it hides, and has nothing to drop on. The playlist's lower edge brings it back.
    playlistArea.itemDropped ({ phazite::ui::makeViewDrag (View::devices), nullptr, playlistArea.getLocalBounds().getCentre() });
    CHECK (lowerRow->isEmpty());
    CHECK_FALSE (lowerRow->isShowing());
    const auto lowerEdge = playlistArea.getLocalBounds().getCentre().withY (playlistArea.getHeight() - 10);
    const juce::DragAndDropTarget::SourceDetails toLower (phazite::ui::makeViewDrag (View::mixer), nullptr, lowerEdge);
    playlistArea.itemDragEnter (toLower);
    CHECK (playlistArea.getDrop() == ViewArea::Drop::otherRow);
    playlistArea.itemDropped (toLower);
    CHECK (lowerRow->isShowing());
    CHECK (pianoArea.getTabNames() == juce::StringArray { "Mixer" });
}

TEST_CASE ("Showing a row left without views brings its views back to it, as its toggle and its views' keys do")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto* upperRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::song));
    auto* lowerRow = dynamic_cast<ViewRow*> (&screen.shell.getPanel (Panel::editor));
    REQUIRE (upperRow != nullptr);
    REQUIRE (lowerRow != nullptr);

    // The lower row's views up: it hides, and its toggle brings the piano roll and the devices back to it.
    for (const auto view : { View::clipEditor, View::devices })
        upperRow->getArea (0).itemDropped (
            { phazite::ui::makeViewDrag (view), nullptr, upperRow->getArea (0).getLocalBounds().getCentre() });

    REQUIRE (lowerRow->isEmpty());
    REQUIRE (screen.registry.invoke (phazite::ui::getPanelCommandID ("toggle", Panel::editor)));
    CHECK (lowerRow->isShowing());
    CHECK (lowerRow->getArea (0).getTabNames() == juce::StringArray { "Piano roll", "Devices" });
    CHECK (upperRow->getArea (0).getTabNames() == juce::StringArray { "Playlist", "Mixer" });
}

TEST_CASE ("Each editor's tools are in its area's tab row: all that fit at the default window size, the editor in use's tab marked, "
           "and they go with their view")
{
    // The owner's UX audit, 2026-11-12: not in the transport bar, where they would serve two editors at once and had no room,
    // but beside each editor's tabs, as Bitwig 6 puts each panel's tools along its top, winning back the row they took.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& upper = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::song)).getArea (0);
    auto& lower = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0);
    REQUIRE (upper.getShownTab() == View::playlist);
    REQUIRE (lower.getShownTab() == View::clipEditor);

    // The window at its first size, every panel showing: each row whole, right of its tabs and clear of the corner's buttons.
    for (auto* area : { &upper, &lower })
    {
        auto* tools = dynamic_cast<phazite::ui::ToolRow*> (area->getShownTools());
        REQUIRE (tools != nullptr);
        CHECK (tools->getParentComponent() == area);
        CHECK (tools->getY() == 0);
        CHECK (tools->getHeight() == area->getTabBarDepth());
        CHECK (tools->getX() >= area->getTabbedButtonBar().getRight());

        // The playlist's row whole. The piano roll's has its settings after its tools since 2026-12-04 (the key, the chord
        // stamp, ghost notes): at this size its More menu takes the tool with another way to it, needed least (Select:
        // Ctrl+drag), and nothing else. The Zoom tool has a button only while it is in use.
        if (area == &upper)
        {
            CHECK (tools->getIdealWidth() <= tools->getWidth());
        }
        else
        {
            for (const auto* title : { "Snap to grid", "Grid", "Smart Tool", "Paint tool", "Slice tool", "Mute tool", "Delete tool",
                                       "Follow playback", "Key", "Chord stamp", "Ghost notes" })
            {
                CAPTURE (title);
                auto* control = phazite::test::findComponentWithTitle (*tools, title);
                REQUIRE (control != nullptr);
                CHECK (tools->isInRow (*control));
            }

            for (const auto& [title, isInMenu] : { std::pair { "Select tool", true }, std::pair { "Zoom tool", false } })
            {
                CAPTURE (title);
                auto* control = phazite::test::findComponentWithTitle (*tools, title);
                REQUIRE (control != nullptr);
                CHECK_FALSE (tools->isInRow (*control));
                CHECK (tools->isInMoreMenu (*control) == isInMenu);
            }
        }

        // The tabs as wide as they are at their best, none squeezed by the tools (JUCE workaround W29).
        auto& bar = area->getTabbedButtonBar();

        for (int i = 0; i < bar.getNumTabs(); ++i)
            if (auto* tab = bar.getTabButton (i); tab != nullptr && tab->isVisible())
                CHECK (tab->getWidth() == tab->getBestTabLength (bar.getHeight()));

        for (auto* child : tools->getChildren())
            if (child->isVisible())
                CHECK (area->getLocalArea (child, child->getLocalBounds()).getRight() <= tools->getRight());
    }

    CHECK (lower.getShownTools()->getRight()
           <= lower.getWidth() - phazite::ui::Shell::getPanelCornerWidth (phazite::ui::Shell::panelCornerButtons));

    // The playlist is the editor in use at first: its tab marked, the piano roll's not. A press in the piano roll's notes makes
    // it the one.
    const auto inUse = [] (ViewArea& area)
    { return phazite::ui::isTabInUse (*area.getTabbedButtonBar().getTabButton (area.getCurrentTabIndex())); };
    CHECK (inUse (upper));
    CHECK_FALSE (inUse (lower));

    auto* notes = phazite::test::findComponentWithTitle (lower, "Notes");
    REQUIRE (notes != nullptr);
    phazite::test::Mouse mouse (*notes);
    mouse.click ({ 4, 4 }, juce::ModifierKeys::rightButtonModifier); // a right-click on empty grid deletes nothing
    CHECK_FALSE (inUse (upper));
    CHECK (inUse (lower));

    // A tab that shows no editor (the mixer) has no tools beside it, and its area shows the playlist's again with it.
    upper.showTab (View::mixer);
    CHECK (upper.getShownTools() == nullptr);
    upper.showTab (View::playlist);
    REQUIRE (upper.getShownTools() != nullptr);

    // The piano roll moved up beside the playlist takes its tools with it.
    auto* pianoTools = lower.getShownTools();
    upper.itemDropped ({ phazite::ui::makeViewDrag (View::clipEditor), nullptr, { 1, 1 } });
    upper.showTab (View::clipEditor);
    CHECK (upper.getShownTools() == pianoTools);
    CHECK (pianoTools->getParentComponent() == &upper);
    CHECK (lower.getShownTools() == nullptr);
}

TEST_CASE ("A view area's tabs look like tabs and its tools like tools: a hairline stands between them, where there are tools")
{
    // The owner, 2026-11-19: "there is no visual separation or indication that the tabs in a panel (playlist, mixer) are
    // different from the actionable buttons that show up in certain views like the playlist (draw, cut, etc)". As VS Code's
    // editor group: tabs at the left, the shown one joined to its view; after a gap and a line, the actions.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& upper = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::song)).getArea (0);
    REQUIRE (upper.getShownTab() == View::playlist);
    const auto& p = phazite::ui::getPalette (upper);

    // With tools: the line, in the border colour, as tall as the row less an inset at each end, right of the last tab; the first
    // tool right of it.
    auto* tools = upper.getShownTools();
    REQUIRE (tools != nullptr);
    const auto divider = upper.getToolsDivider();
    REQUIRE (! divider.isEmpty());
    auto& bar = upper.getTabbedButtonBar();
    CHECK (divider.getX() > bar.getTabButton (bar.getNumTabs() - 1)->getScreenBounds().getRight() - upper.getScreenX());
    CHECK (divider.getWidth() == phazite::ui::ToolRowTint::divider);
    CHECK (divider.getY() == phazite::ui::ToolRowTint::dividerInset);
    CHECK (divider.getBottom() == upper.getTabBarDepth() - phazite::ui::ToolRowTint::dividerInset);
    CHECK (tools->getX() > divider.getRight());

    for (auto* tool : tools->getChildren())
        if (tool->isVisible())
            CHECK (upper.getLocalArea (tool, tool->getLocalBounds()).getX() > divider.getRight());

    const auto row = upper.createComponentSnapshot ({ 0, 0, upper.getWidth(), upper.getTabBarDepth() });
    CHECK (row.getPixelAt (divider.getX(), divider.getCentreY()) == p.border);

    // The shown tab bare, its line along its foot under its name (in the accent while its editor has the time line's
    // commands, in the text colour otherwise); another bare, with no line.
    auto* shown = bar.getTabButton (upper.getCurrentTabIndex());
    auto* other = bar.getTabButton (upper.getCurrentTabIndex() == 0 ? 1 : 0);
    REQUIRE (shown != nullptr);
    REQUIRE (other != nullptr);
    const auto tabImage = [] (juce::Component& tab) { return tab.createComponentSnapshot (tab.getLocalBounds()); };
    const auto shownTab = shown->getActiveArea();
    CHECK (tabImage (*shown).getPixelAt (shownTab.getX() + 2, shownTab.getBottom() - 6).getAlpha() == 0);
    CHECK (tabImage (*shown).getPixelAt (shownTab.getCentreX(), shownTab.getBottom() - 1)
           == (phazite::ui::isTabInUse (*shown) ? p.accent : p.text));
    CHECK (tabImage (*other).getPixelAt (other->getActiveArea().getX() + 2, other->getActiveArea().getBottom() - 6).getAlpha() == 0);
    CHECK (tabImage (*other).getPixelAt (other->getActiveArea().getCentreX(), other->getActiveArea().getBottom() - 1).getAlpha() == 0);

    // Without tools (the mixer), no line.
    upper.showTab (View::mixer);
    CHECK (upper.getShownTools() == nullptr);
    CHECK (upper.getToolsDivider().isEmpty());
}

TEST_CASE ("The lower panel's tab row names the track whose devices or clip it shows, at its right end, with its mark; nothing "
           "where no track's content shows")
{
    // The owner, 2026-12-17: where a bar of the colour down the Devices view's column was the only sign of whose devices
    // showed, the tab row says it by name, as a header has it: the track's mark, then its name in the muted text. At the
    // row's right end, before the corner's buttons (the owner, 2026-12-21: right after the tabs it seemed to own the tools
    // after it).
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& selection = context.getSongSelection();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    phazite::renameTrack (context, track, "Bass line");
    phazite::setTrackColours (context, { track }, phazite::TrackColourKey::vermilion);
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    auto& upper = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::song)).getArea (0);
    auto& lower = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0);

    // The Devices tab: the track's name and colour at the row's right end, a gap before the corner's buttons.
    lower.showTab (View::devices);
    auto& tag = lower.getTrackTag();
    REQUIRE (tag.getShown().has_value());
    CHECK (tag.getShown()->name == juce::String ("Bass line"));
    CHECK (tag.getShown()->colour == std::optional (phazite::TrackColourKey::vermilion));
    CHECK (tag.isVisible());
    CHECK (tag.getX() >= lower.getTabbedButtonBar().getRight() + phazite::ui::ToolRowTint::fromTabs);
    CHECK (tag.getRight()
           == lower.getWidth() - phazite::ui::Shell::getPanelCornerWidth (phazite::ui::Shell::panelCornerButtons)
                  - phazite::ui::ToolRowTint::fromTabs);
    CHECK (tag.getTitle().contains ("Bass line"));

    // It paints its mark in the track's colour and its name.
    const auto image = tag.createComponentSnapshot (tag.getLocalBounds(), true, 1.0f);
    CHECK (image.getPixelAt (phazite::ui::TrackStrip::width / 2, tag.getHeight() / 2)
           == phazite::ui::getTrackHue (phazite::TrackColourKey::vermilion, tag));

    // Renamed: it follows, a turn later.
    phazite::renameTrack (context, track, "Low end");
    phazite::test::dispatchPendingMessages();
    CHECK (tag.getShown()->name == juce::String ("Low end"));

    // Another track selected: that one.
    const auto first = phazite::getAllPlaylistTracks (context).front();
    selection.selectOnly (first);
    phazite::test::dispatchPendingMessages();
    CHECK (tag.getShown()->name == phazite::getTrackRow (context, first)->name);

    // The clip editor's tab names its track too, but never at the cost of a tool: where the row has no room for both, the
    // name goes first.
    lower.showTab (View::clipEditor);
    REQUIRE (lower.getShownTab() == View::clipEditor);
    CHECK (tag.getShown().has_value());
    auto* tools = dynamic_cast<phazite::ui::ToolRow*> (lower.getShownTools());
    REQUIRE (tools != nullptr);

    if (tag.isVisible())
    {
        CHECK (tools->getIdealWidth() <= tools->getWidth());
        CHECK (tools->getX() >= lower.getTabbedButtonBar().getRight() + phazite::ui::ToolRowTint::fromTabs);
        CHECK (tools->getRight() <= tag.getX() - phazite::ui::ToolRowTint::fromTabs);
    }
    else
        CHECK (tools->getIdealWidth() > tools->getWidth() - phazite::ui::ToolRowTint::nameLeast - phazite::ui::ToolRowTint::fromTabs);

    // The playlist shows the whole song: nothing.
    REQUIRE (upper.getShownTab() == View::playlist);
    CHECK_FALSE (upper.getTrackTag().getShown().has_value());
    CHECK_FALSE (upper.getTrackTag().isVisible());
}

TEST_CASE ("The lower panel shows one track: the clip editor's is the Devices view's, which the tab row names once, whatever "
           "selects it")
{
    // The owner, 2026-12-17: "I can end up in a situation where the piano roll is for one track, but the Devices tab is for an
    // effect on another track." A device selected on another track moved the Devices view there and left the clip editor on
    // the clip it showed, so the tab row named one track under one tab and another under the other. The window tall enough
    // for the mixer's strips to show their devices' names over the lower panel.
    phazite::test::AppScreen screen;
    screen.window.setSize (1280, 1400);
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    auto& selection = context.getSongSelection();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto tracks = phazite::getAllPlaylistTracks (context);
    REQUIRE (tracks.size() == 2);
    const auto a = tracks[0], b = tracks[1];
    phazite::renameTrack (context, a, "Bass");
    phazite::renameTrack (context, b, "Keys");
    const auto clipA = phazite::test::addMidiClip (song, a, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto clipB = phazite::test::addMidiClip (song, b, { phazite::test::at (8.0), phazite::test::at (12.0) });

    const auto addEffect = [&context] (phazite::TrackID channel, const char* type)
    {
        for (const auto& each : phazite::getDeviceTypes (context))
            if (each.description.fileOrIdentifier == juce::String (type))
                phazite::addEffect (context, channel, each);

        const auto effects = phazite::getEffects (context, channel);
        REQUIRE_FALSE (effects.empty());
        return effects.back().id;
    };

    const auto effectA = addEffect (a, "phaziteReverb");
    const auto effectB = addEffect (b, "phaziteReverb");
    const auto limiter = addEffect ({}, "phaziteLimiter");
    selection.clear();
    phazite::test::dispatchPendingMessages();

    // The views, each found while its tab shows (a view out of sight is in no area).
    auto& lower = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0);
    lower.showTab (View::clipEditor);
    auto* pianoRoll = phazite::test::findAll<phazite::ui::PianoRoll> (screen.shell).getFirst();
    lower.showTab (View::devices);
    auto* devices = phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst();
    REQUIRE (pianoRoll != nullptr);
    REQUIRE (devices != nullptr);

    // What the tab row names after the tabs under a tab, which shows.
    const auto namedUnder = [&lower] (View tab)
    {
        lower.showTab (tab);
        const auto shown = lower.getTrackTag().getShown();
        return shown.has_value() ? shown->name : juce::String();
    };

    // Whether a track's header in the playlist is lit as the one the lower panel shows; nothing while no header of it shows.
    const auto headerLit = [&screen] (phazite::TrackID track) -> std::optional<bool>
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.shell))
            if (each->getTrack() == track && each->isShowing())
                return each->isLitAsShown();

        return std::nullopt;
    };

    // The piano roll's track, the Devices view's channel, the header lit in the playlist as shown while no track is selected,
    // and what the tab row names under either tab: one track.
    const auto showsBelow = [&] (phazite::TrackID track, const juce::String& name)
    {
        phazite::test::dispatchPendingMessages();
        CHECK (pianoRoll->getTrack() == track);
        CHECK (devices->getChannel() == std::optional (track));
        CHECK (phazite::getShownChannel (context) == std::optional (track));

        if (selection.getTracks().empty())
            for (const auto each : phazite::getAllPlaylistTracks (context))
                if (const auto lit = headerLit (each))
                    CHECK (*lit == (each == track));

        REQUIRE (lower.getTabNames() == juce::StringArray { "Piano roll", "Devices" });
        CHECK (namedUnder (View::clipEditor) == name);
        CHECK (namedUnder (View::devices) == name);
    };

    // A clip of the bass selected: the bass's, in both.
    selection.selectOnly (clipA);
    showsBelow (a, "Bass");

    // A click on the keys' reverb in the mixer: the keys', the piano roll on their clip.
    {
        screen.showView<phazite::ui::MixerView> ("view.mixer");
        phazite::ui::ChannelStrip* strip = nullptr;

        for (auto* each : phazite::test::findAll<phazite::ui::ChannelStrip> (screen.shell))
            if (each->getTrack() == b && each->isShowing())
                strip = each;

        REQUIRE (strip != nullptr);
        auto* effects = phazite::test::findComponentWithTitle (*strip, "Effects");
        REQUIRE (effects != nullptr);
        juce::Button* name = nullptr;

        for (auto* button : phazite::test::findAll<juce::TextButton> (*effects))
            if (button->getButtonText() == juce::String ("Reverb"))
                name = button;

        REQUIRE (name != nullptr);
        auto& top = name->getPeer()->getComponent();
        REQUIRE (top.getComponentAt (top.getLocalPoint (name, name->getLocalBounds().getCentre())) == name); // in view
        phazite::test::Mouse mouse (*name);
        mouse.pause();
        mouse.click (name->getLocalBounds().getCentre());
        REQUIRE (selection.getDevices() == std::vector { effectB });
        showsBelow (b, "Keys");
        CHECK (pianoRoll->getClips() == std::vector { clipB });

        // The strip of the bass clicked, which selects the track: the bass's.
        for (auto* each : phazite::test::findAll<phazite::ui::ChannelStrip> (screen.shell))
            if (each->getTrack() == a && each->isShowing())
                strip = each;

        REQUIRE (strip->getTrack() == a);
        phazite::test::Mouse stripMouse (*strip);
        stripMouse.pause();
        stripMouse.click ({ strip->getWidth() / 2, phazite::ui::Space::xs + 1 });
        REQUIRE (selection.getTracks() == std::vector { a });
        showsBelow (a, "Bass");
        CHECK (pianoRoll->getClips() == std::vector { clipA });
        REQUIRE (screen.registry.invoke ("view.playlist"));
    }

    // A device selected in the Devices view, as a click on its name there selects it, and shown, as the inspector's Effects
    // button shows a track's first effect: its track.
    selection.selectOnly (effectB);
    REQUIRE (screen.registry.invoke ("device.show"));
    showsBelow (b, "Keys");

    // A track's header selected: that track.
    selection.selectOnly (a);
    showsBelow (a, "Bass");

    // A clip opened by a double-click in the playlist: its track.
    {
        auto* lanes = phazite::test::findComponentWithTitle (screen.shell, "Tracks");
        REQUIRE (lanes != nullptr);
        juce::Rectangle<int> bounds;

        for (auto* each : phazite::test::findAll<phazite::ui::ClipComponent> (screen.shell))
            if (each->getClip() == clipB)
                bounds = lanes->getLocalArea (each, each->getLocalBounds());

        REQUIRE_FALSE (bounds.isEmpty());
        phazite::test::Mouse mouse (*lanes);
        mouse.pause();
        mouse.doubleClick ({ bounds.getCentreX(), bounds.getBottom() - 4 });
        showsBelow (b, "Keys");
        CHECK (pianoRoll->getClips() == std::vector { clipB });
    }

    // Notes selected, then nothing: both stay.
    const auto note = phazite::test::addMidiNote (song, clipB, 60, phazite::test::at (0.0), phazite::BeatDuration::fromBeats (1.0));
    selection.selectNotes ({ note });
    showsBelow (b, "Keys");
    selection.clear();
    showsBelow (b, "Keys");

    // The master's limiter selected: the master's devices, and no clip editor, whose tab goes; nothing selected keeps it so,
    // as nothing selected keeps a track.
    selection.selectOnly (limiter);
    phazite::test::dispatchPendingMessages();
    CHECK (devices->getChannel() == std::optional (phazite::TrackID()));
    CHECK (lower.getTabNames() == juce::StringArray { "Devices" });
    CHECK (namedUnder (View::devices) == juce::String ("Master"));
    selection.clear();
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == juce::StringArray { "Devices" });
    CHECK (devices->getChannel() == std::optional (phazite::TrackID()));

    // The bass's reverb: the bass's again, its clip editor's tab back.
    selection.selectOnly (effectA);
    showsBelow (a, "Bass");

    // Clips of both tracks: the piano roll shows both, and edits the first's track, the bass.
    const auto noteA = phazite::test::addMidiNote (song, clipA, 60, phazite::test::at (1.0), phazite::BeatDuration::fromBeats (1.0));
    REQUIRE (noteA.isValid());
    selection.selectOnly (clipA);
    selection.add (clipB);
    showsBelow (a, "Bass");
    REQUIRE (pianoRoll->getClips() == (std::vector { clipA, clipB }));
    lower.showTab (View::clipEditor);
    phazite::test::dispatchPendingMessages();

    // Where a note is in the piano roll's notes, as the mouse finds it (at a beat of its own), by its rows' height (the rows'
    // scroll bar spans the 128 of them).
    auto* notes = phazite::test::findComponentWithTitle (*pianoRoll, "Notes");
    REQUIRE (notes != nullptr);
    const auto pointAt = [pianoRoll, notes] (double beat, int pitch)
    {
        auto rowHeight = 0;

        for (auto* bar : phazite::test::findAll<juce::ScrollBar> (*pianoRoll))
            if (bar->isVertical() && bar->findParentComponentOfClass<juce::Viewport>() == nullptr)
                rowHeight = juce::roundToInt (bar->getMaximumRangeLimit() / 128.0);

        const juce::Point<int> point { juce::roundToInt (pianoRoll->getView().beatToX (phazite::BeatPosition::fromBeats (beat))),
                                       (127 - pitch) * rowHeight - pianoRoll->getScrollY() + rowHeight / 2 };
        REQUIRE (notes->getLocalBounds().contains (point));
        return point;
    };

    // A note of the keys' clip pressed and held: the keys' track (new notes go into their clip), while the note is selected;
    // Escape puts the clips back as they were selected, and the keys' it stays, the clip pressed being one of them: in the
    // piano roll, the Devices view, the headers, the strips and the tab row, never the bass under one tab and the keys under
    // the other.
    {
        phazite::test::Mouse mouse (*notes);
        mouse.pause();
        mouse.press (pointAt (8.5, 60));
        phazite::test::dispatchPendingMessages();
        REQUIRE (selection.getNotes() == std::vector { note });
        CHECK (pianoRoll->getTrack() == b);
        CHECK (devices->getChannel() == std::optional (b));
        CHECK (phazite::getShownChannel (context) == std::optional (b));
        CHECK (lower.getTrackTag().getShown()->name == juce::String ("Keys"));
        CHECK (pianoRoll->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        mouse.release();
        mouse.pause();
    }

    REQUIRE (selection.getClips() == (std::vector { clipA, clipB }));
    showsBelow (b, "Keys");
    CHECK (pianoRoll->getClips() == (std::vector { clipA, clipB }));

    {
        auto& mixer = screen.showView<phazite::ui::MixerView> ("view.mixer");

        for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (mixer))
            if (strip->getTrack() == a || strip->getTrack() == b)
                CHECK (strip->isLitAsShown() == (strip->getTrack() == b));

        REQUIRE (screen.registry.invoke ("view.playlist"));
        phazite::test::dispatchPendingMessages();
    }

    // Select All, naming the same clips again after a press in the keys' clip: the keys' still. (First the bass's clip alone,
    // then both again, each told: the piano roll shows the clips anew, and edits the first's.)
    lower.showTab (View::clipEditor);
    selection.selectOnly (clipA);
    phazite::test::dispatchPendingMessages();
    selection.add (clipB);
    showsBelow (a, "Bass");
    lower.showTab (View::clipEditor);
    {
        phazite::test::Mouse mouse (*notes);
        mouse.pause();
        mouse.click (pointAt (8.5, 60));
    }

    REQUIRE (selection.getNotes() == std::vector { note });
    REQUIRE (screen.registry.invoke ("edit.selectAll"));
    REQUIRE (selection.getClips() == (std::vector { clipA, clipB }));
    showsBelow (b, "Keys");

    // With both clips selected and the selection left as it is, the clip new notes go into moved by a click of the Slice tool
    // that splits nothing (at a note's start), or of the Zoom tool, on a note of the other clip: every view follows at once.
    lower.showTab (View::clipEditor);
    pianoRoll->setTool (phazite::ui::Tool::slice);
    {
        phazite::test::Mouse mouse (*notes);
        mouse.pause();
        mouse.click (pointAt (1.02, 60));
    }

    REQUIRE (selection.getClips() == (std::vector { clipA, clipB }));
    REQUIRE (phazite::getNotes (context, { clipA }).size() == 1); // nothing split
    showsBelow (a, "Bass");

    lower.showTab (View::clipEditor);
    pianoRoll->setTool (phazite::ui::Tool::zoom);
    {
        phazite::test::Mouse mouse (*notes);
        mouse.pause();
        mouse.click (pointAt (8.5, 60));
    }

    REQUIRE (selection.getClips() == (std::vector { clipA, clipB }));
    showsBelow (b, "Keys");
    pianoRoll->setTool (phazite::ui::Tool::smart);

    // A clip opened while the selection names others too: its track, and it alone shows.
    selection.selectOnly (clipA);
    phazite::test::dispatchPendingMessages();
    selection.add (clipB);
    showsBelow (a, "Bass");
    lower.showTab (View::clipEditor);
    auto* clipEditor = phazite::test::findAll<phazite::ui::ClipEditorView> (screen.shell).getFirst();
    REQUIRE (clipEditor != nullptr);
    clipEditor->openClip (clipB);
    showsBelow (b, "Keys");
    CHECK (pianoRoll->getClips() == std::vector { clipB });

    // The clip the clip editor shows deleted: what its track holds (here, nothing yet: where a note drawn starts a clip), as
    // for a track selected, so that the tab row still names it under both tabs.
    selection.selectOnly (clipB);
    showsBelow (b, "Keys");
    REQUIRE (screen.registry.invoke ("edit.delete"));
    REQUIRE (phazite::getClips (context, b).empty());
    showsBelow (b, "Keys");
    CHECK (pianoRoll->getClips().empty());
    REQUIRE (screen.registry.invoke ("edit.undo"));
    phazite::test::dispatchPendingMessages();

    // A track made and selected by Add Track or Duplicate, then Undo: one that is there, in both; Redo: it again, still
    // selected, in both. (Tracks aren't copied to the clipboard: Copy takes clips, notes and time ranges.)
    const auto newTrackAfter = [&context] (const std::vector<phazite::TrackID>& before)
    {
        for (const auto each : phazite::getAllPlaylistTracks (context))
            if (std::find (before.begin(), before.end(), each) == before.end())
                return each;

        return phazite::TrackID();
    };

    const auto undoAndRedo = [&] (const char* command, phazite::TrackID from)
    {
        INFO (command);
        selection.selectOnly (from);
        phazite::test::dispatchPendingMessages();
        const auto before = phazite::getAllPlaylistTracks (context);
        REQUIRE (screen.registry.invoke (command));
        phazite::test::dispatchPendingMessages();
        const auto made = newTrackAfter (before);
        REQUIRE (made.isValid());
        REQUIRE (selection.getTracks() == std::vector { made });
        const auto name = phazite::getTrackRow (context, made)->name;
        showsBelow (made, name);

        REQUIRE (screen.registry.invoke ("edit.undo"));
        phazite::test::dispatchPendingMessages();
        REQUIRE_FALSE (phazite::getTrackRow (context, made).has_value());
        const auto there = phazite::getShownChannel (context);
        REQUIRE (there.has_value());
        REQUIRE (phazite::getTrackRow (context, *there).has_value());
        showsBelow (*there, phazite::getTrackRow (context, *there)->name);

        REQUIRE (screen.registry.invoke ("edit.redo"));
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::getTrackRow (context, made).has_value());
        CHECK (selection.getTracks() == std::vector { made });
        showsBelow (made, name);
    };

    undoAndRedo ("track.add", a);
    undoAndRedo ("edit.duplicate", b);
}

namespace
{
// The whole window with a track for each name, as Add Track makes them, in their order, and the lower panel's views and what
// it names, as the lower panel's track tests read them.
struct LowerPanelScreen
{
    explicit LowerPanelScreen (std::initializer_list<const char*> names)
    {
        screen.window.setSize (1280, 1400);
        screen.session.openAtStartup();
        phazite::test::dispatchPendingMessages();

        for (const auto* name : names)
        {
            REQUIRE (screen.registry.invoke ("track.add"));
            phazite::renameTrack (context(), phazite::getAllPlaylistTracks (context()).back(), name);
        }

        tracks = phazite::getAllPlaylistTracks (context());
        REQUIRE (tracks.size() == names.size());
        lower().showTab (View::clipEditor);
        clipEditor = phazite::test::findAll<phazite::ui::ClipEditorView> (screen.shell).getFirst();
        pianoRoll = phazite::test::findAll<phazite::ui::PianoRoll> (screen.shell).getFirst();
        lower().showTab (View::devices);
        devices = phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst();
        REQUIRE (clipEditor != nullptr);
        REQUIRE (pianoRoll != nullptr);
        REQUIRE (devices != nullptr);
    }

    phazite::ProjectContext& context() { return screen.session.getContext(); }
    phazite::Song& song() { return *phazite::findSong (context()); }
    ViewArea& lower() { return dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0); }

    // A click on a clip in the playlist, where the Smart Tool takes it, with keys held, or two.
    void clickClip (phazite::ClipID clip, juce::ModifierKeys mods = {}, bool twice = false)
    {
        auto* lanes = phazite::test::findComponentWithTitle (screen.shell, "Tracks");
        REQUIRE (lanes != nullptr);
        juce::Rectangle<int> bounds;

        for (auto* each : phazite::test::findAll<phazite::ui::ClipComponent> (screen.shell))
            if (each->getClip() == clip && each->isShowing())
                bounds = lanes->getLocalArea (each, each->getLocalBounds());

        REQUIRE_FALSE (bounds.isEmpty());
        phazite::test::Mouse mouse (*lanes);
        mouse.pause();

        if (twice)
            mouse.doubleClick ({ bounds.getCentreX(), bounds.getBottom() - 4 }, mods);
        else
            mouse.click ({ bounds.getCentreX(), bounds.getBottom() - 4 }, mods);

        phazite::test::dispatchPendingMessages();
    }

    // What the tab row names under a tab, which shows.
    juce::String namedUnder (View tab)
    {
        lower().showTab (tab);
        const auto shown = lower().getTrackTag().getShown();
        return shown.has_value() ? shown->name : juce::String();
    }

    // One track in every view of the lower panel and in what its tab row names under either tab.
    void checkShows (phazite::TrackID track)
    {
        phazite::test::dispatchPendingMessages();
        const auto name = phazite::getTrackRow (context(), track)->name;
        INFO ("the lower panel shows " << name);
        CHECK (clipEditor->getShownTrack() == std::optional (track));
        CHECK (devices->getChannel() == std::optional (track));
        CHECK (phazite::getShownChannel (context()) == std::optional (track));
        CHECK (namedUnder (View::clipEditor) == name);
        CHECK (namedUnder (View::devices) == name);
    }

    phazite::test::TemporaryFolder temp; // the sound files', which outlives the window
    phazite::test::AppScreen screen;
    std::vector<phazite::TrackID> tracks;
    phazite::ui::ClipEditorView* clipEditor = nullptr;
    phazite::ui::PianoRoll* pianoRoll = nullptr;
    phazite::ui::DevicesView* devices = nullptr;
};
} // namespace

TEST_CASE ("The lower panel shows one track as the clip editor shows its other editor: an audio clip opened, then a MIDI clip "
           "added to the selection")
{
    // The editor that shows within the selection's change hears of it before the clip editor shows it: it tells the panel its
    // clip as it shows, and an audio clip the clip editor edited counts no more once a MIDI clip is selected with it.
    LowerPanelScreen s ({ "Bass", "Loop" });
    const auto bass = s.tracks[0], loop = s.tracks[1];
    const auto file = phazite::test::writeSound (s.temp.folder.getChildFile ("Loop.wav"), 4.0);
    const auto audio = phazite::test::addAudioClip (s.song(), loop, "Loop", file, 0.0, 2.0);
    const auto midi = phazite::test::addMidiClip (s.song(), bass, { phazite::test::at (8.0), phazite::test::at (12.0) });
    phazite::test::dispatchPendingMessages();

    // The audio clip opened by a double-click: the loop's, in the audio clip editor.
    s.lower().showTab (View::clipEditor);
    s.clickClip (audio, {}, true);
    REQUIRE (s.clipEditor->showsAudioClip());
    s.checkShows (loop);

    // The MIDI clip added to the selection: the piano roll shows it, and the bass's in every view.
    s.clickClip (midi, juce::ModifierKeys::commandModifier);
    REQUIRE (s.screen.session.getContext().getSongSelection().getClips().size() == 2);
    CHECK_FALSE (s.clipEditor->showsAudioClip());
    CHECK (s.pianoRoll->getClips() == std::vector { midi });
    s.checkShows (bass);
}

TEST_CASE ("The lower panel shows one track after a press in one clip, an audio clip, and Select All")
{
    LowerPanelScreen s ({ "A", "B", "C", "D" });
    auto& selection = s.context().getSongSelection();
    const auto a = s.tracks[0], b = s.tracks[1], c = s.tracks[2], d = s.tracks[3];
    const auto clipA = phazite::test::addMidiClip (s.song(), a, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto clipB = phazite::test::addMidiClip (s.song(), b, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto clipD = phazite::test::addMidiClip (s.song(), d, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto file = phazite::test::writeSound (s.temp.folder.getChildFile ("Loop.wav"), 4.0);
    const auto audio = phazite::test::addAudioClip (s.song(), c, "Loop", file, 0.0, 2.0);
    const auto noteB = phazite::test::addMidiNote (s.song(), clipB, 72, phazite::test::at (1.0), phazite::BeatDuration::fromBeats (1.0));
    REQUIRE (noteB.isValid());
    phazite::test::dispatchPendingMessages();

    // The clips of A and B in the piano roll, and a press on B's note: B's.
    selection.selectOnly (clipA);
    phazite::test::dispatchPendingMessages();
    selection.add (clipB);
    s.lower().showTab (View::clipEditor);
    phazite::test::dispatchPendingMessages();
    REQUIRE (s.pianoRoll->getClips() == (std::vector { clipA, clipB }));
    {
        auto* notes = phazite::test::findComponentWithTitle (*s.pianoRoll, "Notes");
        REQUIRE (notes != nullptr);
        auto rowHeight = 0;

        for (auto* bar : phazite::test::findAll<juce::ScrollBar> (*s.pianoRoll))
            if (bar->isVertical() && bar->findParentComponentOfClass<juce::Viewport>() == nullptr)
                rowHeight = juce::roundToInt (bar->getMaximumRangeLimit() / 128.0);

        const juce::Point<int> point { juce::roundToInt (s.pianoRoll->getView().beatToX (phazite::BeatPosition::fromBeats (1.5))),
                                       (127 - 72) * rowHeight - s.pianoRoll->getScrollY() + rowHeight / 2 };
        REQUIRE (notes->getLocalBounds().contains (point));
        phazite::test::Mouse mouse (*notes);
        mouse.pause();
        mouse.click (point);
    }

    REQUIRE (selection.getNotes() == std::vector { noteB });
    s.checkShows (b);

    // The audio clip clicked: C's, in the audio clip editor.
    s.clickClip (audio);
    REQUIRE (selection.getClips() == std::vector { audio });
    REQUIRE (s.clipEditor->showsAudioClip());
    s.checkShows (c);

    // Select All: the piano roll shows the MIDI clips, A's first, and A's it is in every view.
    REQUIRE (s.screen.registry.invoke ("edit.selectAll"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (selection.getClips().size() == 4);
    CHECK_FALSE (s.clipEditor->showsAudioClip());
    CHECK (s.pianoRoll->getClips() == (std::vector { clipA, clipB, clipD }));
    s.checkShows (a);
}

TEST_CASE ("The lower panel stays on its track as the clip editor shows its other editor for a song change: the audio clip it "
           "showed deleted")
{
    // The editor that shows for a change of the song, not of the selection, shows the panel's track: the piano roll, left behind
    // on a MIDI clip of another track while the audio clip editor showed, doesn't take the panel back there.
    LowerPanelScreen s ({ "U", "K" });
    auto& selection = s.context().getSongSelection();
    const auto u = s.tracks[0], k = s.tracks[1];
    const auto clipU = phazite::test::addMidiClip (s.song(), u, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto file = phazite::test::writeSound (s.temp.folder.getChildFile ("Loop.wav"), 4.0);
    const auto audio = phazite::test::addAudioClip (s.song(), k, "Loop", file, 0.0, 2.0);
    phazite::test::dispatchPendingMessages();

    // U's MIDI clip in the piano roll, then K's audio clip, its only clip, in the audio clip editor.
    s.lower().showTab (View::clipEditor);
    s.clickClip (clipU);
    REQUIRE_FALSE (s.clipEditor->showsAudioClip());
    REQUIRE (s.pianoRoll->getClips() == std::vector { clipU });
    s.checkShows (u);
    s.clickClip (audio);
    REQUIRE (selection.getClips() == std::vector { audio });
    REQUIRE (s.clipEditor->showsAudioClip());
    s.checkShows (k);

    // Deleted: K holds nothing, so the clip editor shows the piano roll, which shows K, empty, in every view.
    REQUIRE (s.screen.registry.invoke ("edit.delete"));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (phazite::getClip (s.context(), audio).has_value());
    CHECK_FALSE (s.clipEditor->showsAudioClip());
    CHECK (s.pianoRoll->getClips().empty());
    s.checkShows (k);
}

TEST_CASE ("As a project opens, with nothing chosen yet, the lower panel shows one track in both its tabs, and what it holds")
{
    // The owner, 2026-12-17: no exception to the lower panel's one track. As a project opens, the Devices view shows the
    // track the computer keyboard plays, or the first that holds clips, and the clip editor shows the same.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto* song = phazite::findSong (context);
    REQUIRE (song != nullptr);
    const auto tracks = phazite::ensureTracks (*song, 2);
    phazite::setTrackName (*song, tracks[0], "Bass");
    phazite::setTrackName (*song, tracks[1], "Keys");
    const auto clip = phazite::test::addMidiClip (*song, tracks[0], { phazite::test::at (4.0), phazite::test::at (8.0) });

    // Opened again, as another project opens: nothing selected, nothing chosen but by the clip editor, which shows the track
    // the panel shows for want of one, the first that holds clips.
    setSong (context, nullptr);
    phazite::test::dispatchPendingMessages();
    setSong (context, song);
    phazite::test::dispatchPendingMessages();
    REQUIRE (context.getSongSelection().getTracks().empty());
    REQUIRE (phazite::getShownChannel (context) == std::optional (tracks[0]));

    auto& lower = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0);
    REQUIRE (lower.getTabNames() == juce::StringArray { "Piano roll", "Devices" });
    lower.showTab (View::clipEditor);
    auto* pianoRoll = phazite::test::findAll<phazite::ui::PianoRoll> (screen.shell).getFirst();
    REQUIRE (pianoRoll != nullptr);
    CHECK (pianoRoll->getTrack() == tracks[0]);
    CHECK (pianoRoll->getClips() == std::vector { clip });
    REQUIRE (lower.getTrackTag().getShown().has_value());
    CHECK (lower.getTrackTag().getShown()->name == juce::String ("Bass"));
    lower.showTab (View::devices);
    auto* devices = phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst();
    REQUIRE (devices != nullptr);
    CHECK (devices->getChannel() == std::optional (tracks[0]));
    REQUIRE (lower.getTrackTag().getShown().has_value());
    CHECK (lower.getTrackTag().getShown()->name == juce::String ("Bass"));
}

namespace
{
// The view the keys are in: the focused component, or the view it is in, by its title.
juce::String findFocusedView()
{
    for (auto* c = juce::Component::getCurrentlyFocusedComponent(); c != nullptr; c = c->getParentComponent())
        for (const auto* title : { "Playlist", "Mixer", "Piano roll", "Audio clip editor", "Devices" })
            if (c->getTitle() == juce::String (title))
                return juce::String (title);

    return {};
}
} // namespace

TEST_CASE ("The clip editor's tab shows only while the selection could have clips, and comes back as the tab that showed before it went")
{
    // The owner, 2026-12-04: the lower panel's tabs "could show up when you click on something that uses them, vs not show
    // up when you have something that doesn't have a piano roll for example available, like a bus".
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    auto& selection = context.getSongSelection();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto folder = phazite::insertFolder (song, {}, nullptr);
    auto& lower = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0);
    const juce::StringArray both { "Piano roll", "Devices" };

    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    lower.showTab (View::clipEditor);
    REQUIRE (lower.getTabNames() == both);
    REQUIRE (lower.getShownTab() == View::clipEditor);

    // The keys in the playlist, as while the arrow keys go through its tracks.
    REQUIRE (screen.registry.invoke ("view.playlist"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (findFocusedView() == "Playlist");

    // A folder selected: it holds no clips, so its devices' tab alone, which shows. The clip editor's key does nothing. The
    // keys stay in the playlist: JUCE gives a tab that shows the keys, which a tab nobody asked for hands back (JUCE
    // workaround W69), or the next arrow key would go to the Devices view.
    selection.selectOnly (folder);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == juce::StringArray { "Devices" });
    CHECK (lower.getShownTab() == View::devices);
    CHECK_FALSE (screen.registry.invoke ("view.pianoRoll"));
    CHECK (lower.isShowing());
    CHECK (findFocusedView() == "Playlist");

    // A track again: the tab is back and shows, as it did before it went, and the keys are still the playlist's.
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == both);
    CHECK (lower.getShownTab() == View::clipEditor);
    CHECK (findFocusedView() == "Playlist");

    // The devices chosen by their tab, which gives them the keys, stay as the clip editor's tab goes and comes back.
    lower.setCurrentTabIndex (1); // as a click on the tab
    CHECK (findFocusedView() == "Devices");
    selection.selectOnly (folder);
    phazite::test::dispatchPendingMessages();
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == both);
    CHECK (lower.getShownTab() == View::devices);

    // And chosen by a click on their tab while it shows already, as the only one: the click changes no tab, and is still
    // the choice, so the clip editor's tab doesn't take the devices' place as it comes back.
    lower.showTab (View::clipEditor);
    selection.selectOnly (folder);
    phazite::test::dispatchPendingMessages();
    REQUIRE (lower.getTabNames() == juce::StringArray { "Devices" });
    auto* devicesTab = lower.getTabbedButtonBar().getTabButton (0);
    REQUIRE (devicesTab != nullptr);
    phazite::test::Mouse tabMouse (*devicesTab);
    tabMouse.click (devicesTab->getLocalBounds().getCentre());
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == both);
    CHECK (lower.getShownTab() == View::devices);

    // A device of the master selected, as a click on its name in the mixer selects it: the master holds no clips either.
    for (const auto& type : phazite::getDeviceTypes (context))
        if (type.description.fileOrIdentifier == juce::String ("phaziteLimiter"))
            phazite::addEffect (context, {}, type);

    REQUIRE_FALSE (phazite::getEffects (context, {}).empty());
    selection.selectOnly (phazite::getEffects (context, {}).back().id);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == juce::StringArray { "Devices" });

    // Nothing selected: the lower panel keeps the track it showed, the master, so the clip editor's tab stays away (the owner,
    // 2026-12-17: the lower panel shows one track); a track brings it back.
    selection.clear();
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == juce::StringArray { "Devices" });
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == both);

    // The clip editor alone in the lower area, the devices beside the playlist: with a folder selected the area stays where
    // it is, without tabs, so that the window isn't laid out again at each selection.
    REQUIRE (lower.onMove != nullptr);
    lower.onMove (View::devices, { Panel::song, 0 }, -1);
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    REQUIRE (lower.getTabNames() == juce::StringArray { "Piano roll" });
    const auto bounds = lower.getBounds();
    selection.selectOnly (folder);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames().isEmpty());
    CHECK_FALSE (lower.isEmpty());
    CHECK (lower.isShowing());
    CHECK (lower.getBounds() == bounds);
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getTabNames() == juce::StringArray { "Piano roll" });
    REQUIRE (screen.registry.invoke ("view.resetViewPlaces"));
}

TEST_CASE ("A plain click on a track's header shows its devices and one on a clip its editor, where the lower panel shows already")
{
    // The owner, 2026-12-04: "clicks on the header could open the instrument, whereas clicks to a pattern could open the
    // piano roll", as Ableton Live shows a track's devices or a clip's view by what is clicked.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    auto& selection = context.getSongSelection();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto clip = phazite::test::addMidiClip (song, track, { phazite::test::at (0.0), phazite::test::at (4.0) });
    selection.clear();
    phazite::test::dispatchPendingMessages();
    auto& upper = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::song)).getArea (0);
    auto& lower = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::editor)).getArea (0);

    const auto findHeader = [&screen, track]() -> phazite::ui::TrackHeader*
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.shell))
            if (each->getTrack() == track && each->isShowing())
                return each;

        return nullptr;
    };

    const auto clickHeader = [&findHeader] (juce::ModifierKeys mods = {})
    {
        auto* header = findHeader();
        REQUIRE (header != nullptr);
        phazite::test::Mouse mouse (*header);
        mouse.pause(); // a click of its own, not the second of a double-click
        mouse.click (header->getLocalBounds().getCentre(), mods);
        phazite::test::dispatchPendingMessages();
    };

    const auto clickClip = [&screen, clip]
    {
        auto* lanes = phazite::test::findComponentWithTitle (screen.shell, "Tracks");
        REQUIRE (lanes != nullptr);
        juce::Rectangle<int> bounds;

        for (auto* each : phazite::test::findAll<phazite::ui::ClipComponent> (screen.shell))
            if (each->getClip() == clip)
                bounds = lanes->getLocalArea (each, each->getLocalBounds());

        REQUIRE_FALSE (bounds.isEmpty());
        phazite::test::Mouse mouse (*lanes);
        mouse.pause();
        mouse.click ({ bounds.getCentreX(), bounds.getBottom() - 4 }); // its lower half, where the Smart Tool takes the clip
        phazite::test::dispatchPendingMessages();
    };

    lower.showTab (View::clipEditor);
    REQUIRE (lower.getShownTab() == View::clipEditor);

    // The header: the track is selected, and its devices show. The keys are the playlist's, where the click was.
    clickHeader();
    CHECK (selection.getTracks() == std::vector { track });
    CHECK (lower.getShownTab() == View::devices);
    CHECK (findFocusedView() == "Playlist");

    // The clip: selected, and its editor shows; the keys stay in the playlist, so that Delete deletes the clip.
    clickClip();
    CHECK (selection.getClips() == std::vector { clip });
    CHECK (lower.getShownTab() == View::clipEditor);
    CHECK (findFocusedView() == "Playlist");

    // A press on the clip that becomes a drag moves the clip and shows nothing else.
    {
        lower.showTab (View::devices);
        auto* lanes = phazite::test::findComponentWithTitle (screen.shell, "Tracks");
        REQUIRE (lanes != nullptr);
        juce::Rectangle<int> bounds;

        for (auto* each : phazite::test::findAll<phazite::ui::ClipComponent> (screen.shell))
            if (each->getClip() == clip)
                bounds = lanes->getLocalArea (each, each->getLocalBounds());

        REQUIRE_FALSE (bounds.isEmpty());
        phazite::test::Mouse mouse (*lanes);
        mouse.pause();
        mouse.press ({ bounds.getCentreX(), bounds.getBottom() - 4 });
        mouse.dragTo ({ bounds.getCentreX() + 40, bounds.getBottom() - 4 });
        mouse.release();
        phazite::test::dispatchPendingMessages();
        CHECK (lower.getShownTab() == View::devices);
        lower.showTab (View::clipEditor);
    }

    // Ctrl+click on the header adds the track to the selection, and shows nothing else.
    clickHeader (juce::ModifierKeys::commandModifier);
    CHECK (selection.isSelected (track));
    CHECK (lower.getShownTab() == View::clipEditor);

    // A track selected by a key or a command leaves the tab that shows.
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (lower.getShownTab() == View::clipEditor);

    // The lower panel hidden: a click opens no panel, and shows nothing in it.
    REQUIRE (screen.registry.invoke ("view.toggleEditor"));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (lower.isShowing());
    clickHeader();
    CHECK_FALSE (lower.isShowing());
    REQUIRE (screen.registry.invoke ("view.toggleEditor"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (lower.isShowing());
    CHECK (lower.getShownTab() == View::clipEditor);

    // The devices in the playlist's own area: a click on a header there doesn't put the playlist out of sight.
    REQUIRE (upper.onMove != nullptr);
    upper.onMove (View::devices, { Panel::song, 0 }, -1);
    REQUIRE (screen.registry.invoke ("view.playlist"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (upper.getShownTab() == View::playlist);
    clickHeader();
    CHECK (upper.getShownTab() == View::playlist);
    REQUIRE (screen.registry.invoke ("view.resetViewPlaces"));
}

TEST_CASE ("A tab's wash and focus ring, and a key's, in a corner of the panel's card are concentric with the card's corner: its "
           "corner less their gap from its edges, never less than their own")
{
    // The owner, 2026-12-17, in Porcelain's dark mode with the pointer over the lower panel's first tab: "the highlight's corner
    // radius clashes with the corner radius of the panel". The wash had a control's corners (4 pixels) a few pixels inside the
    // card's 12-pixel corner, so the two curves didn't run parallel.
    using phazite::ui::getConcentricCorner;
    using phazite::ui::getCornerInCard;
    using phazite::ui::Look;
    namespace tokens = phazite::ui;

    // The card's corner less the larger of the two gaps, so that the curve keeps at least the smaller one all round; never less
    // than the least given (a control's corner, where none is).
    CHECK (getConcentricCorner (Look::porcelain, 2.0f, 4.0f) == doctest::Approx (tokens::Porcelain::plateRadius - 4.0f));
    CHECK (getConcentricCorner (Look::porcelain, 4.0f, 2.0f) == doctest::Approx (tokens::Porcelain::plateRadius - 4.0f));
    CHECK (getConcentricCorner (Look::porcelain, 2.0f, 4.0f, 10.0f) == doctest::Approx (10.0f));
    CHECK (getConcentricCorner (Look::classic, 2.0f, 4.0f) == doctest::Approx (tokens::cornerRadius));
    CHECK (getConcentricCorner (Look::classic, 1.0f, 1.0f) == doctest::Approx (tokens::cardCornerRadius - 1.0f));
    CHECK (getConcentricCorner (Look::slate, 2.0f, 4.0f) == doctest::Approx (tokens::cornerRadius));

    for (const auto theme : tokens::everyTheme)
    {
        CAPTURE (static_cast<int> (theme));
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
        phazite::test::AppScreen screen;
        screen.session.openAtStartup();
        phazite::test::dispatchPendingMessages();
        const auto look = tokens::getLook (theme);

        // A view area's tabs: their pill as far in from the card's top left corner as the bar's depth and a view tab's pill
        // leave it, every tab of the row with the first one's corner. Porcelain's 12 less 4: 8; Classic's 8 less 4 and Slate's
        // 4 less 4 come to no more than a control's, which they keep.
        for (const auto row : { Panel::song, Panel::editor })
        {
            CAPTURE (static_cast<int> (row));
            auto& area = dynamic_cast<ViewRow&> (screen.shell.getPanel (row)).getArea (0);
            auto& bar = area.getTabbedButtonBar();
            REQUIRE (bar.getNumTabs() > 1);
            REQUIRE (bar.getPosition() == juce::Point<int>());
            REQUIRE (bar.getTabButton (0)->getPosition() == juce::Point<int>());
            area.setCurrentTabIndex (1); // the first behind, which a click would change: it shows its wash
            phazite::test::dispatchPendingMessages();

            const auto gapDown = ((float) area.getTabBarDepth() - tokens::TabTint::pillHeight) / 2.0f;
            const auto corner = getConcentricCorner (look, tokens::TabTint::pillInset, gapDown);
            CHECK (corner == doctest::Approx (look == Look::porcelain ? tokens::Porcelain::plateRadius - gapDown : tokens::cornerRadius));

            for (int i = 0; i < bar.getNumTabs(); ++i)
                CHECK (getCornerInCard (*bar.getTabButton (i), tokens::cornerRadius) == doctest::Approx (corner));

            // Under the pointer: the pixel just inside the pill's top left, which a control's corner washes, clear in Porcelain,
            // whose curve begins as far from the corner as the card's; further along its top, past the corner, washed.
            auto& first = *bar.getTabButton (0);
            first.setState (juce::Button::buttonOver);
            const auto image = first.createComponentSnapshot (first.getLocalBounds());
            first.setState (juce::Button::buttonNormal);
            const auto x = (int) tokens::TabTint::pillInset + 1, y = (int) gapDown + 1;

            if (look == Look::porcelain)
                CHECK (image.getPixelAt (x, y).getAlpha() == 0);
            else
                CHECK (image.getPixelAt (x, y).getAlpha() > 0);

            CHECK (image.getPixelAt ((int) (tokens::TabTint::pillInset + corner) + 1, y).getAlpha() > 0);
        }

        // The activity bar's icons, whose first box sits in its card's top left corner; the lower panel's corner buttons in its
        // top right one, and the inspector's X; each row with its corner, Porcelain's larger than its keys' own.
        auto& activity = screen.shell.getActivityBar();
        auto& browser = activity.getButton (phazite::ui::LeftView::browser);
        const auto activityCorner =
            getConcentricCorner (look, ((float) browser.getWidth() - tokens::Shell::activityBoxSize) / 2.0f,
                                 (float) browser.getY() + ((float) browser.getHeight() - tokens::Shell::activityBoxSize) / 2.0f);

        for (const auto view : { phazite::ui::LeftView::browser, phazite::ui::LeftView::project, phazite::ui::LeftView::versions })
            CHECK (getCornerInCard (activity.getButton (view), tokens::cornerRadius) == doctest::Approx (activityCorner));

        CHECK (getCornerInCard (activity.getSettingsButton(), tokens::cornerRadius) == doctest::Approx (activityCorner));
        auto buttons = phazite::test::findAll<phazite::ui::PanelButtons> (screen.shell);
        REQUIRE (buttons.size() == 2);

        for (auto* each : buttons)
        {
            REQUIRE (each->getNumChildComponents() > 0);
            const auto down = each->getNumChildComponents() == 3
                                  ? (float) (tokens::Space::xs / 2)
                                  : (float) ((tokens::SideBar::titleHeight - tokens::SideBar::actionSize) / 2);
            const auto across = each->getNumChildComponents() == 3 ? (float) tokens::Space::xs : (float) tokens::SideBar::titlePadding;

            for (auto* button : each->getChildren())
                CHECK (getCornerInCard (*button, tokens::cornerRadius) == doctest::Approx (getConcentricCorner (look, across, down)));
        }

        if (look == Look::porcelain)
        {
            CHECK (activityCorner > tokens::cornerRadius);
            CHECK (getConcentricCorner (look, (float) tokens::Space::xs, (float) (tokens::Space::xs / 2)) > tokens::Porcelain::tileCorner);
        }
        else
        {
            CHECK (activityCorner == doctest::Approx (tokens::cornerRadius));
        }
    }
}

TEST_CASE ("The control at the end of a view area's tools, where a narrow window brings it to the card's top right corner, takes a "
           "corner concentric with the card's; the others keep their own, and so does it short of the corner")
{
    using phazite::ui::getConcentricCorner;
    using phazite::ui::getCornerInCard;
    namespace tokens = phazite::ui;

    for (const auto theme : tokens::everyTheme)
    {
        CAPTURE (static_cast<int> (theme));
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
        phazite::test::AppScreen screen;
        screen.session.openAtStartup();
        phazite::test::dispatchPendingMessages();
        const auto look = tokens::getLook (theme);

        // The playlist in the upper area, whose tab row has no buttons after its tools: they run on to the card's corner.
        auto& upper = dynamic_cast<ViewRow&> (screen.shell.getPanel (Panel::song)).getArea (0);
        REQUIRE (upper.getShownTab() == View::playlist);
        auto* tools = upper.getShownTools();
        REQUIRE (tools != nullptr);

        const auto atEnd = [tools]
        {
            juce::Component* end = nullptr;

            for (auto* control : tools->getChildren())
                if (control->isVisible() && (end == nullptr || control->getRight() > end->getRight()))
                    end = control;

            return end;
        };

        const auto fromCorner = [&upper] (juce::Component& control)
        { return upper.getLocalArea (&control, control.getLocalBounds()).withRight (upper.getWidth()); };

        // At the window's width the row ends far from the corner: its end keeps its own corner.
        auto* end = atEnd();
        REQUIRE (end != nullptr);
        REQUIRE (fromCorner (*end).getWidth() > 2 * tokens::ToolRowTint::button);
        CHECK (getCornerInCard (*end, tokens::cornerRadius) == doctest::Approx (tokens::cornerRadius));

        // Narrower, a pixel at a time, until the row's end comes as near the card's edge as a pill's gap from it.
        auto inCorner = false;

        for (int width = upper.getWidth(); width > tokens::Shell::minimumAreaWidth && ! inCorner; --width)
        {
            upper.setSize (width, upper.getHeight());
            end = atEnd();
            inCorner = end != nullptr && fromCorner (*end).getWidth() - end->getWidth() <= tokens::Space::xs;
        }

        REQUIRE (inCorner);
        const auto place = fromCorner (*end);
        const auto corner = getConcentricCorner (look, (float) (place.getWidth() - end->getWidth()), (float) place.getY());
        CHECK (getCornerInCard (*end, tokens::cornerRadius) == doctest::Approx (corner));

        if (look == tokens::Look::porcelain)
            CHECK (corner > tokens::Porcelain::tileCorner);
        else
            CHECK (corner == doctest::Approx (tokens::cornerRadius));

        for (auto* control : tools->getChildren())
            if (control != end)
                CHECK (getCornerInCard (*control, tokens::cornerRadius) == doctest::Approx (tokens::cornerRadius));
    }
}

TEST_CASE ("A key in a panel's corner paints its wash concentric with the card's corner, as a number field in one does; a panel in a "
           "window of its own is no card, and keeps its pills' own corners")
{
    using phazite::ui::getConcentricCorner;
    using phazite::ui::getCornerInCard;
    using phazite::ui::setCardCornerGaps;
    namespace tokens = phazite::ui;

    // The sum of the alpha a picture has at its top left or top right corner, so many pixels square.
    const auto cornerAlpha = [] (const juce::Image& image, bool right)
    {
        auto sum = 0;

        for (int x = 0; x < 3; ++x)
            for (int y = 0; y < 3; ++y)
                sum += image.getPixelAt (right ? image.getWidth() - 1 - x : x, y).getAlpha();

        return sum;
    };

    for (const auto theme : { tokens::ThemeName::porcelainDark, tokens::ThemeName::porcelainLight })
    {
        CAPTURE (static_cast<int> (theme));
        phazite::ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

        {
            phazite::test::AppScreen screen;
            screen.session.openAtStartup();
            phazite::test::dispatchPendingMessages();

            // The lower panel's X, in its card's top right corner, under the pointer: just inside its corner, clear, as its curve
            // begins as far from the corner as the card's does; with a key's own corner there, washed further into it.
            phazite::ui::PanelButtons* lower = nullptr;

            for (auto* each : phazite::test::findAll<phazite::ui::PanelButtons> (screen.shell))
                if (each->getNumChildComponents() == 3)
                    lower = each;

            REQUIRE (lower != nullptr);
            auto& hide = dynamic_cast<juce::Button&> (*lower->getChildComponent (2));
            const auto paintOver = [&hide]
            {
                hide.setState (juce::Button::buttonOver);
                auto image = hide.createComponentSnapshot (hide.getLocalBounds());
                hide.setState (juce::Button::buttonNormal);
                return image;
            };

            const auto concentric = paintOver();
            CHECK (concentric.getPixelAt (hide.getWidth() - 2, 1).getAlpha() == 0);
            CHECK (concentric.getPixelAt (hide.getWidth() / 2 + 2, 1).getAlpha() > 0); // its top, past the corner
            setCardCornerGaps (hide, std::nullopt);
            CHECK (cornerAlpha (paintOver(), true) > cornerAlpha (concentric, true));
        }

        // A number field (the audio clip editor's last tool), told it sits in a card's corner: its corner the concentric one.
        phazite::ui::NumberField field ("Tempo", 20.0, 999.0, 0.01, 120.0);
        field.setSize (64, 24);
        const auto paint = [&field]
        {
            juce::Image image (juce::Image::ARGB, field.getWidth(), field.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (image);
            field.paintEntireComponent (g, false);
            return image;
        };

        const auto own = paint();
        setCardCornerGaps (field, juce::Point<float> (2.0f, 4.0f));
        CHECK (getCornerInCard (field, tokens::cornerRadius) == doctest::Approx (tokens::Porcelain::plateRadius - 4.0f));
        CHECK (cornerAlpha (paint(), false) < cornerAlpha (own, false));
    }

    // A panel in a window of its own (ui/shell/ShellLayout.h) is no card: what sits in it keeps its own corner, whatever its gaps.
    phazite::ui::LookAndFeel lookAndFeel;
    lookAndFeel.setTheme (tokens::ThemeName::porcelainDark);
    juce::Component window, pill;
    window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&window] { window.setLookAndFeel (nullptr); } };
    window.addAndMakeVisible (pill);
    setCardCornerGaps (pill, juce::Point<float> (2.0f, 4.0f));
    CHECK (getCornerInCard (pill, tokens::cornerRadius) == doctest::Approx (tokens::Porcelain::plateRadius - 4.0f));
    phazite::ui::setWithoutCards (window);
    CHECK (getCornerInCard (pill, tokens::cornerRadius) == doctest::Approx (tokens::cornerRadius));
}
