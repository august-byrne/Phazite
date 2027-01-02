// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window's layout (docs/design.md, section 4), which AppShell hands its panels to: which panels show, how large, which
// fills the window and which is in a window of its own (PanelLayout.h), what the left panel shows, which views each area of
// the centre holds and which of them shows (ViewPlaces, Panels.h); the dividers' drags; the panels' corner buttons and cards;
// all kept in the settings as they change and read back as the window opens; and the commands that change them. AppShell owns
// the parts it lays out and the views in them, and lays out the bars around them.
#pragma once

#include "ActivityBar.h"
#include "PanelLayout.h"
#include "Panels.h"
#include "TitleBar.h"
#include "services/Settings.h"
#include "song/commands/CommandRegistry.h"
#include "song/project/ProjectContext.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/ComputerKeyboard.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixerView.h"
#include "ui/playlist/Playlist.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace phazite::ui
{
// The left panel: the browser, the project's view, the versions, the AI Assistant or the check of the mix, as the activity
// bar picks (PanelLayout::leftView). What moves to a window of its own when the panel is detached, with whichever view it
// shows.
class LeftPanel : public juce::Component
{
public:
    LeftPanel (juce::Component& browser, juce::Component& project, juce::Component& versions, juce::Component& assistant,
               juce::Component& mixCheck);

    void show (LeftView);
    juce::Component& getView (LeftView) const noexcept;
    void resized() override;

private:
    juce::Component &browserView, &projectView, &versionsView, &assistantView, &mixCheckView;
};

// Holds the two areas of views, one over the other, and the divider between them, and lays them out when resized.
class CentrePanel : public juce::Component
{
public:
    std::function<void()> onResize;

    void resized() override
    {
        if (onResize != nullptr)
            onResize();
    }

    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override { return std::make_unique<PastToolsTraverser>(); }
};

class ShellLayout
{
public:
    // What it lays out and shows, AppShell's, which outlive it: the window's content and its bars, the panels and the dividers
    // between them, the panels' corner buttons and cards, and the views it shows and gives the keys to; and what AppShell does
    // as the layout moves: the editor given the keys becomes the one in use, and a panel docked again goes under the cards.
    struct Parts
    {
        juce::Component& shell;
        TitleBar& titleBar;
        ActivityBar& activityBar;
        LeftPanel& leftPanel;
        Inspector& inspector;
        CentrePanel& centre;
        ViewRow &upperRow, &lowerRow;
        PanelDivider &leftDivider, &inspectorDivider, &editorDivider;
        PanelButtons &editorButtons, &inspectorButtons;
        PanelCards& cards;
        Playlist& playlist;
        MixerView& mixer;
        ClipEditorView& clipEditor;
        DevicesView& devices;
        std::function<void (TimelineEditor*)> onEditorFocused;
        std::function<void()> keepOverlaysInFront;
        std::function<bool (View)> viewApplies; // whether a view applies to what is selected: its tab shows only while it does
    };

    // The commands, the settings that keep the layout, and the keys a panel's own window takes as the main window does.
    ShellLayout (Parts, CommandBridge&, Settings&, KeyDispatcher&, ComputerKeyboard&);
    ~ShellLayout();

    // The layout as the settings kept it, laid out: as the window opens.
    void restoreSaved();

    const PanelLayout& getPanelLayout() const noexcept { return panels; }

    // Lays the panels out after they changed, and keeps the layout in the settings.
    void update();

    // The panels in what the bars leave of the window (after the activity bar): the side panels at the widths they keep, as far
    // as the window has room, the centre between them, and their dividers, buttons and cards.
    void layOut (juce::Rectangle<int> area);
    void layOutCentre(); // the song's views over the editor dock

    // A panel (not the upper area of views) can move to a window of its own, for example on a second monitor. Closing that
    // window puts the panel back.
    void setDetached (Panel, bool);
    bool isDetached (Panel) const;
    juce::Component& getPanel (Panel);                       // docked, or in its own window
    std::array<juce::Component*, 3> getPanelWindows() const; // the left panel's, the inspector's and the lower panel's; null while docked

    // The panel the keyboard focus moved into, which "Maximize the Panel in Use" maximizes.
    void focusMoved (juce::Component* focused);

    // The tabs follow what is selected (Parts::viewApplies), and the track each area names after them (ViewArea::TrackTag)
    // a turn later: AppShell calls it as the selection changes, and whatever shows a view asks first, as the selection's own
    // message comes a turn later.
    void updateTabsShown();

    // A plain click in a view on what another view shows in detail (a track's header: its devices; a clip: its editor) shows
    // that view's tab, as Ableton Live shows a track's devices or a clip's view by what is clicked: only where its panel
    // shows already (a click opens no panel), and never in the area of the view clicked in, which would go out of sight.
    void followClick (View toShow, View clickedIn);

    // A view shown in its area, even if it shows already (where a command's result shows); the left panel's views shown, never
    // hidden; the browser shown whatever showed there, without the keys.
    void revealView (View);
    void revealLeftView (LeftView);
    void revealBrowser();

    std::array<ViewArea*, 4> getAreas(); // the upper row's two, then the lower one's

    // The commands that change the layout, in three groups, which AppShell registers where they go among its own: the left
    // panel's views (view.browser, view.project, view.versions, view.assistant, view.mixCheck); the panels' and the views'
    // (Show or Hide and Maximize each panel, the panel in use, the clip editor, the devices, the selected device, the
    // playlist, the mixer and the three layouts); and where the views and panels are (Reset View Places, and each panel in a
    // window of its own).
    void addLeftViewCommands (CommandRegistry&);
    void addPanelCommands (CommandRegistry&, ProjectContext&);
    void addPlaceCommands (CommandRegistry&);

private:
    struct PanelWindow;

    Parts parts;
    CommandBridge& commands;
    Settings& settings;
    KeyDispatcher& shortcutKeys;
    ComputerKeyboard& computerKeyboard;

    PanelLayout panels;
    ViewPlaces viewPlaces;               // which views each area holds
    Panel panelInUse = Panel::song;      // the one the keyboard focus was in last
    std::optional<Panel> dividerDragged; // the panel beside the divider being dragged, which stays while its panel is closed
    DividerDrag dividerDrag;             // where it began (PanelLayout::withDividerDragged())
    std::unique_ptr<PanelWindow> leftWindow, inspectorWindow, editorWindow; // null while docked

    // A view shown in its area: in the lower panel, or the panel hidden if it shows it already, as FL Studio's F7; and given the
    // keys where it shows, a time line's view also becoming the editor in use.
    void showView (View);
    void focusView (View);
    ViewArea& getAreaOf (View); // the area that holds it

    // The left panel's view shown, or the panel hidden if it shows it: an activity bar icon's click.
    void showLeftView (LeftView);

    std::unique_ptr<PanelWindow>& getWindow (Panel); // a detachable panel's (not the song's views)
    bool takesRoom (Panel) const;                    // PanelLayout::takesRoom(), and for the two rows, holding a view
    void savePanels();
    void savePlaces();

    void arrange (PanelLayout::Arrangement); // the layout's views shown too, its main one last
    void togglePanel (Panel);
    void toggleMaximized (Panel);
    void maximizePanelInUse();                 // or restores the panels
    void toggleMixer();                        // the mixer, or the playlist again if it shows beside it ("view.mixer")
    void showPlaylist();                       // the playlist, in place of the view beside it ("view.playlist")
    void showSelectedDevice (ProjectContext&); // in the Devices view (the "device.show" command)

    void placeViews();                                 // in the areas, as viewPlaces says
    void moveView (View, ViewPlace, int index);        // into that area (ViewPlaces::move()), where it shows
    void placeViewBeside (View, Panel row, bool left); // in an area of its own beside a row's (ViewPlaces::placeBeside())
    void resetViewPlaces();                            // every view back where it starts

    void startDividerDrag (Panel);
    void dragDivider (Panel, int distance);
    void endDividerDrag();
    void resetPanelSize (Panel); // to the size it starts at: a double-click on its divider

    int sharedWidth = 0; // what the side panels and the centre had between them as they were last laid out (layOut())

    void placePanelButtons();
    void updateCards(); // where the panels' cards are, after they moved

    JUCE_DECLARE_NON_COPYABLE (ShellLayout)
};
} // namespace phazite::ui
