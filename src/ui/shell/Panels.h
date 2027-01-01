// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's tabbed areas of views (docs/design.md, section 4): two rows, one over the other, each one area or two side by
// side, so at most two by two; by default the whole song in the upper row and the selection, in detail, in the lower one.
// Their views move between them (the owner, 2026-11-01: "the user should be able to drag the mixer tab down into the bottom
// panel, or the piano roll up"; 2026-11-03: "drag a window to one side of the window space and have it tile next to the
// other window horizontally"), as editors' tabs move between groups in VS Code: a tab dragged onto another area's tabs or
// middle goes there, onto its left or right edge beside it, and onto its edge toward a row without views into that row; its
// right-click menu moves it too, and the settings keep where each view is. An area left without views hides, and so does a
// row. The views belong to the window; the areas only show them. A view has a tab only while it applies to what is selected
// (the owner, 2026-12-04: "they could show up when you click on something that uses them"): the clip editor's goes while a
// folder or the master is selected, which hold no clips, and comes back with a track's, shown again if it was
// the tab chosen last. An area whose views all don't apply stays, with a word, so that the window doesn't lay out again
// at each selection.
#pragma once

#include "PanelLayout.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/base/TrackColours.h"
#include "model/project/ProjectContext.h"
#include "ui/components/ToolRow.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class AudioClipEditor;
class CommandBridge;
class DevicesView;
class PianoRoll;
class TimelineEditor;

//==============================================================================
// What moves between the areas, each with a tab where it is: the playlist, the mixer, the selected clip's editor, and the
// selected track's devices.
enum class View
{
    playlist,
    mixer,
    clipEditor,
    devices
};

// An area: its row, the upper one (the panel PanelLayout calls Panel::song) or the lower one (Panel::editor), and its column
// in the row, the left (0) or the right (1).
struct ViewPlace
{
    Panel row = Panel::song;
    int column = 0;

    bool operator== (const ViewPlace&) const = default;
};

// Which views each area holds, in their tabs' order.
struct ViewPlaces
{
    // A row's areas, left to right: the right one without views while the row has one area.
    using Row = std::array<std::vector<View>, 2>;

    Row upper { std::vector { View::playlist, View::mixer }, std::vector<View> {} };
    Row lower { std::vector { View::clipEditor, View::devices }, std::vector<View> {} };

    ViewPlace getPlace (View) const;
    const Row& getRow (Panel) const;
    const std::vector<View>& getViews (ViewPlace) const;
    bool isEmpty (Panel row) const;       // without views: it takes no room
    bool hasRoomBeside (Panel row) const; // one area at most, so that another can go beside it

    // Moves a view into an area, before the view at an index there (after its views for -1, or an index past them); or into
    // an area of its own beside a row's one, left or right of it (into the row, if it is empty; into the area on that side,
    // if the row has two already).
    void move (View, ViewPlace, int index = -1);
    void placeBeside (View, Panel row, bool left);

    // A row without views given its own back, as they start (the upper row's the playlist and the mixer, the lower one's the
    // clip editor and the devices), from wherever they went, so that showing it shows something; whether it was without.
    bool bringViewsBack (Panel row);

    // As the settings keep them: the rows split by ";" and each row's areas by "|", "playlist|mixer;clipEditor,devices".
    // Anything but every view once reads as where they start.
    juce::String toString() const;
    static ViewPlaces fromString (const juce::String&);

    bool operator== (const ViewPlaces&) const = default;

private:
    Row& getRow (Panel);
    void tidy(); // in each row, a lone area on the left
};

// What a view's tab carries while it is dragged (DragAndDropContainer's description), and the view it names, if it is one.
juce::var makeViewDrag (View);
std::optional<View> readViewDrag (const juce::var&);

//==============================================================================
// The selected clip's editor: the piano roll for MIDI clips, the audio clip editor for audio clips, as the song's selection
// asks (model/arrangement/AudioClipModel.h: getClipTypeToEdit()); its tab is named for the one it shows.
class ClipEditorView : public juce::Component,
                       private juce::ChangeListener,
                       private ProjectContext::Listener
{
public:
    ClipEditorView (ProjectContext&, PianoRoll&, AudioClipEditor&);
    ~ClipEditorView() override;

    // Opens a clip: a MIDI clip in the piano roll, an audio clip in the audio clip editor.
    void openClip (ClipID);

    // Opens a track's clip at the playhead, or the one nearest to it, with the playhead in view where it is in the clip. A track
    // without clips (a bus) changes nothing.
    void openClipAtPlayhead (TrackID);

    TimelineEditor& getEditor() const noexcept;
    bool showsAudioClip() const noexcept { return showingAudio; }

    // The track whose clip the editor shows (the piano roll's track, even without a clip; the audio clip's), if any.
    std::optional<TrackID> getShownTrack() const;

    std::function<void()> onEditorChanged; // the other editor shows: its tab's name and tooltip follow

    void resized() override;

private:
    ProjectContext& context;
    PianoRoll& pianoRoll;
    AudioClipEditor& audioClipEditor;
    bool showingAudio = false;

    void show (ClipType);
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed: what it asks to show
    void projectChanged() override {}
    void songChanged (const SongChanges&) override; // the lower panel's track may be another (an Undo, a Redo): what it holds
};

//==============================================================================
// The track whose content an area's shown tab shows (the clip editor's track, the Devices view's channel), named at the tab
// row's right end, before the corner's buttons: its mark, down, as tall as the text, as a track's header has it
// (ui/theme/Materials.h: drawTrackMark()), and its name in the muted text, cut short with "..." where the row is narrow; the
// master's name, with no mark, as the master has no colour. So the lower panel says whose it is without a bar of colour down
// a view; at the row's end, it reads as the panel's, not as the name of the tools beside it.
class TrackTag : public juce::Component
{
public:
    struct Shown
    {
        juce::String name {};
        std::optional<TrackColourKey> colour {}; // none for the master

        bool operator== (const Shown&) const = default;
    };

    TrackTag();

    void show (std::optional<Shown>); // nothing, while no track's content shows
    const std::optional<Shown>& getShown() const noexcept { return shown; }
    int getIdealWidth() const; // its mark and its whole name

    void paint (juce::Graphics&) override;

private:
    std::optional<Shown> shown;
};

//==============================================================================
// One of the areas: a tab for each view it holds, one showing at a time.
class ViewArea : public juce::TabbedComponent,
                 public juce::DragAndDropTarget,
                 private juce::AsyncUpdater
{
public:
    // The views, which any area can show, and the project they show.
    struct Views
    {
        juce::Component& playlist;
        juce::Component& mixer;
        ClipEditorView& clipEditor;
        DevicesView& devices;
        ProjectContext& context;
    };

    ViewArea (ViewPlace, const Views&);
    ~ViewArea() override;

    ViewPlace getPlace() const noexcept { return place; }
    Panel getArea() const noexcept { return place.row; } // its row

    // Holds these views, in this order, each with a tab while it applies (setApplies(); all do at first). The tab that showed
    // still shows if it is there; one that comes back shows again if it was the one chosen last here, by its tab or by
    // showTab(); where the one that showed goes, the first tab shows.
    void setViews (const std::vector<View>&);
    void setApplies (View, bool);
    bool holds (View) const;  // among its views, with a tab or not
    bool offers (View) const; // and with a tab now
    bool isEmpty() const noexcept { return heldViews.empty(); }

    // Shows a view's tab, if it offers it; one it holds without a tab now shows once its tab is back. A tab shown takes the
    // keys, as one clicked does (JUCE gives them to a tab's content); with keepKeys, what has the keys keeps them: for a
    // tab that a click elsewhere shows (ShellLayout::followClick()), as for the tabs that come and go with the selection.
    void showTab (View, bool keepKeys = false);
    std::optional<View> getShownTab() const;

    // What each tab shows, with its key in the keymap in use (AppShell::refreshShortcutTexts()), and the clip editor's
    // name as it changes, with its controls.
    void refreshTooltips (const CommandBridge&);
    void refreshTabs();

    // The shown view's controls, in the tab row right of the tabs, while it has any (TimelineEditor::getToolRow(): the
    // playlist's and the clip editor's tools; DevicesView::getHeaderRow(): the shown device editor's header), as Bitwig 6
    // puts each panel's tools along its top and VS Code an editor's actions beside its tabs; and the tab of the editor that
    // the time line's commands act on marked with a line in the accent colour (AppShell::setActiveEditor()). In the Devices
    // view, the column's line runs on up through the row to the card's top, the tabs left of it, over the column (which is at
    // least as wide as they are), and the device's header right of it, from the editor's content's left edge, each control
    // over what it changes: as macOS draws a toolbar's sections over a split view's panes.
    void refreshTools();
    void markEditorInUse();
    juce::Component* getShownTools() const noexcept { return shownTools.getComponent(); } // for tests

    // The hairline between the tabs and the controls, as tall as the tab row less an inset at each end: empty while the shown
    // view has no controls, and in the Devices view, whose column's line parts them. And that line's part in the tab row, from
    // the card's top to the view's (empty where the Devices view doesn't show).
    juce::Rectangle<int> getToolsDivider() const;
    juce::Rectangle<int> getColumnLine() const;

    // At the row's right end, before the corner's buttons with a gap before them, the track whose content the shown tab shows
    // (TrackTag): the clip editor's or the Devices view's; nothing for the playlist and the mixer, which show the whole song,
    // or while none shows. Read again a turn of the message loop after it may have changed (the selection, the song's tracks,
    // clips and devices, another project), once the views have followed, and at once as the tab changes. Its name goes before
    // the controls do where the row is narrow, cut short first.
    void refreshTrackTagSoon() { triggerAsyncUpdate(); }
    void refreshTrackTag();
    TrackTag& getTrackTag() noexcept { return trackTag; } // for tests

    // Where a view dragged over it can go besides its tabs (the shell says, as the places change): beside it, while its row
    // has room; and into the other row, while that has no views. And how many of the row's panel buttons its tab bar leaves
    // room for in its corner: the row's right area holds them.
    void setDropSides (bool beside, bool otherRow);
    void setCornerButtons (int);

    // A view dragged here, or moved here from a tab's menu: into an area, before the view at an index there, or after them
    // (-1), or beside a row's area, left or right of it; the shell moves it (ViewPlaces). And the tab menu's Reset View Places.
    std::function<void (View, ViewPlace, int index)> onMove;
    std::function<void (View, Panel row, bool left)> onPlaceBeside;
    std::function<void()> onReset;

    // While a view is dragged over it, where it would go: among its tabs, before the view at an index here, or after them
    // (-1); or beside it, or into the other row. For tests.
    enum class Drop
    {
        tabs,
        left,
        right,
        otherRow
    };

    std::optional<Drop> getDrop() const noexcept { return drop; }
    std::optional<int> getDropIndex() const noexcept { return drop == Drop::tabs ? dropIndex : std::nullopt; }

    void resized() override;                           // its tabs leave the panel's buttons their corner
    void paint (juce::Graphics&) override;             // the row's background, and the line between the tabs and the controls
    void paintOverChildren (juce::Graphics&) override; // a view dragged over it: a tint where it would go, and a line among the tabs
    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override { return std::make_unique<PastToolsTraverser>(); }

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    class TabButton; // which drags its view to another area

    // A tab's content: the view, while the tab shows (so that clearing the tabs never hides a view another area shows).
    // JUCE gives a tab's content the keys as it shows (TabbedComponent::changeCallback(): toFront (true)), which is right
    // for a tab clicked or shown by its key, and wrong for one shown because the selection changed or something was clicked
    // elsewhere: the arrow keys that selected a folder would go on in the Devices view, and a clip just clicked would lose
    // Delete to the piano roll. While its area says so (keysStay), the content hands that grab to whatever has the keys,
    // which changes nothing. JUCE workaround W69 (docs/juce-workarounds.md)
    struct Holder : public juce::Component
    {
        void resized() override;
        std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override;
        const bool* keysStay = nullptr; // its area's
    };

    const ViewPlace place;
    const Views views;
    std::vector<View> heldViews;                            // in their order
    std::array<bool, 4> applies { true, true, true, true }; // each view's, by its number
    std::vector<View> shownTabs;                            // those of heldViews that apply, in the tabs' order
    std::optional<View> chosen;                             // the view chosen last here, by its tab or by showTab()
    bool settingTabs = false;                               // while updateTabs() makes the tabs: a tab shown then isn't chosen
    bool keysStay = false;                                  // while a tab shows that nobody asked for by its tab or its key (Holder)
    void updateTabs();
    std::array<Holder, 4> holders;
    const CommandBridge* shortcuts = nullptr;
    bool canGoBeside = false, canMakeRow = false;
    int cornerButtons = 0;
    std::optional<Drop> drop;
    std::optional<int> dropIndex;
    juce::Component::SafePointer<juce::Component> shownTools; // the shown view's controls, which another area may take with it
    bool layingOut = false, layOutAgain = false;              // resized()'s, which lays it out again where layOut() asks
    void layOut();
    TrackTag trackTag;

    TimelineEditor* getEditor (View) const;   // the editor a tab shows, if it shows one
    juce::Component* getToolsOf (View) const; // the controls a tab's view puts in the tab row, if it has any
    DevicesView* getShownDevices() const;     // the Devices view, while its tab shows here
    int getTabsLength() const;                // how wide the tabs are at their best, as the tab bar lays them out

    // A tab's name, and what its tooltip says it shows.
    struct TabText
    {
        juce::String name, about;
    };

    TabText describeTab (View) const;
    juce::Component& getViewComponent (View) const;
    Drop getDropAt (juce::Point<int>) const;
    int getDropIndexAt (juce::Point<int>) const;
    float getDropLineX (int index) const;
    std::optional<TrackTag::Shown> findShownTrack() const;
    void handleAsyncUpdate() override { refreshTrackTag(); }
    juce::TabBarButton* createTabButton (const juce::String& name, int index) override;
    void popupMenuClickOnTab (int index, const juce::String& name) override;
    void currentTabChanged (int, const juce::String&) override; // the tab's view moves into its holder
};

//==============================================================================
// A row of areas: its one area, or two side by side with the line between them, which a drag moves (each area at least
// Shell::minimumAreaWidth wide). The panel buttons go in the corner of its right area.
class ViewRow : public juce::Component
{
public:
    ViewRow (Panel row, const ViewArea::Views&);

    Panel getRow() const noexcept { return row; }
    ViewArea& getArea (int column) noexcept { return *areas[(size_t) juce::jlimit (0, 1, column)]; }

    void setViews (const ViewPlaces::Row&);
    bool isEmpty() const noexcept;
    bool holds (View) const;
    ViewArea& getAreaOf (View); // the one that holds it, or the left one

    // The left area's part of the row's width while it has two, which the line's drag changes; the settings keep it.
    double share = 0.5;
    std::function<void()> onShareChanged;
    std::function<void()> onLayout; // once its areas are laid out: the panels' cards follow them (PanelCards)

    void resized() override;
    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override { return std::make_unique<PastToolsTraverser>(); }

private:
    const Panel row;
    std::array<std::unique_ptr<ViewArea>, 2> areas;
    PanelDivider divider;
    double shareAtDragStart = 0.5;
};
} // namespace phazite::ui
