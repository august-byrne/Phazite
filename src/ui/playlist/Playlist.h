// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist: the song's tracks and clips on a time line, with a header for each track (roadmap step 1.1).
// Its tools edit the clips (ui/timeline/SmartTool.h): by default the Smart Tool, where the spot a drag starts on
// a clip decides what it does. The time line, the grid and the tools come from TimelineEditor. It works on the
// model's playlist by IDs (model/arrangement/PlaylistModel.h).
#pragma once

#include "ChordLane.h"
#include "ClipComponent.h"
#include "ClipWaveform.h"
#include "ListenerNotesLane.h"
#include "SectionsStrip.h"
#include "TempoLane.h"
#include "TrackHeader.h"
#include "model/automation/AutomationModel.h"
#include "model/project/ProjectContext.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/EdgeHold.h"
#include "ui/components/KeptComponents.h"
#include "ui/timeline/TimelineEditor.h"

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace phazite::ui
{
class Playlist : public TimelineEditor,
                 public juce::FileDragAndDropTarget,
                 public juce::DragAndDropTarget,
                 public juce::DragAndDropContainer,
                 private TrackHeader::Owner,
                 private juce::ChangeListener,
                 private juce::AsyncUpdater,
                 private ProjectContext::Listener,
                 private CommandRegistry::Listener,
                 private DisplayTicker::Display
{
public:
    // Shows the open project's tracks and clips, and none while no project is open: audio clips with the waveforms a maker
    // makes (ClipWaveform.h), which outlives this, and none without one.
    Playlist (CommandBridge&, ProjectContext&, ClipWaveformMaker* = nullptr);
    ~Playlist() override;

    // Called when a clip is double-clicked, to open it in the editor dock: the piano roll or the audio clip editor.
    std::function<void (ClipID)> onOpenClip;

    // Called at a plain click, with neither Ctrl nor Shift, on a track's header, and at one on a clip: the app shows the
    // header's track's devices, or the clip's editor, where the lower panel shows already (ShellLayout::followClick()), as
    // Ableton Live shows a track's devices or a clip's view by what is clicked. The arrow keys' selections, and clicks that
    // add to the selection, call neither.
    std::function<void()> onTrackPicked, onClipPicked;

    // What listeners wrote about the song on its share links, which outlives this, shown above the tracks (ListenerNotesLane.h);
    // without it, where Phazite has no sharing server, nothing of that is here. Set before addCommands(), which has its commands
    // too. Whether those that aren't dealt with show there; and the way to one of them, as a click on its mark goes.
    void setListenerNotes (ListenerNotes*);
    void setListenerNotesShown (bool);
    bool areListenerNotesShown() const noexcept { return listenerNotesLane.showsNotes(); }
    void goToListenerNote (const ListenerNotes::Name&);

    // What the user writes under the one that is open (ListenerConversation.h). And told where they ask for a reply to it while
    // the playlist can't be seen, which is to come into sight for it.
    ListenerConversation& getListenerConversation() noexcept { return listenerNoteBand.getConversation(); }
    std::function<void()> onNeedsSight;

    // Told once a look for new ones that the user asked for is over (ListenerNotesLane.h: onLooked).
    std::function<void (const juce::String& problem, int numNew)> onListenerNotesLooked;

    // Told where the version that a note's writer heard was to be opened and couldn't be: why (the same, onHeardVersionNotOpened).
    std::function<void (const juce::String& why)> onHeardVersionNotOpened;

    // Told the track of the stem that a note is about as the note is gone to (the same, onStemTrackPicked).
    std::function<void (TrackID)> onStemTrackPicked;

    // Adds an audio or MIDI file at the play start (where Space plays from), as the browser's Enter does: onto the
    // selected track if it suits the file, or a new track after it. Returns false if nothing could be added. Its import reads
    // in the background (model/arrangement/internal/AudioWork.h): onBrowserSoundPlaced hears of each file from the browser,
    // placed so or dragged in, once its clip is in the song, for the browser's recent items.
    bool placeFile (const juce::File&);
    std::function<void (const juce::File&)> onBrowserSoundPlaced;

    // How wide the track headers' column is: its right edge drags it, from minHeaderWidth to maxHeaderWidth, and a
    // double-click on it puts it back, as in Logic Pro and REAPER. The app keeps it in its settings (onHeaderWidthChanged).
    int getHeaderWidth() const noexcept { return headerWidth; }
    void setHeaderWidth (int);
    std::function<void (int)> onHeaderWidthChanged; // as the drag ends
    // Settings::playlistHeaderWidth's default and range (Playlist.cpp checks them).
    static constexpr int defaultHeaderWidth = 200, minHeaderWidth = 150, maxHeaderWidth = 360;

    // Adds the playlist's own commands: renaming and coloring tracks, shrinking the others, and typing the selected automation points'
    // value. The time line's commands are addTimelineCommands()'s.
    void addCommands (CommandRegistry&);
    void refreshShortcutTexts() override;

    // Typing an automation point's value (the owner, 2026-11-13: "dragging to exactly the right point can be hard"), as
    // Ableton Live's Edit Value and FL Studio's Type in value... take one: a field over the point, which opens with its value
    // in the parameter's units, all of it selected; Enter sets every selected point in its lane to what it says, as one undo
    // step, and Esc leaves them. It opens over the point pressed or right-clicked last, if it is selected, else the first
    // selected; Type a Value... (automation.typeValue) in a point's menu and the command search open it. The field while it
    // is open, else nullptr (for tests).
    bool canTypeAutomationValue() const;
    void typeAutomationValue();
    juce::TextEditor* getAutomationValueField() const;

    // A lane's right-click menu, as it shows; with a point, the point's: Type a Value... first.
    juce::PopupMenu makeLaneMenu (TrackID, const ParameterRef&, bool onPoint = false);

    // How many times its automation lanes have read their points from the song (for the speed gates).
    int countLaneReads() const noexcept { return laneReads; }
    int countSelectedPointsReads() const noexcept { return pointsReads; } // the selected points read from the selection

    // TimelineEditor
    bool canUseTool (Tool) const override { return true; }
    bool canNudgeSelection() const override;
    void nudgeSelection (int direction) override; // the selected clips, or the range
    bool canQuantizeSelection() const override;
    void quantizeSelection() override;                          // the selected clips' starts
    std::optional<BeatRange> getSelectedRange() const override; // the time range selected, or the selected clips'

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override; // where dragged tracks would go
    void resized() override;
    void lookAndFeelChanged() override; // another theme: its scroll bar's colours in it; the empty song's title's font
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override; // Escape in the middle of a drag, and what it means for the selection's loop

private:
    int headerWidth = defaultHeaderWidth;
    static constexpr double scrollPerNotch = 48.0;
    double heightWheelRest = 0.0, scrollWheelRest = 0.0; // the parts of a step the wheel has turned the tracks' height and scroll by

    // Its parts (PlaylistParts.h).
    struct HeaderEdge; // the headers' column's right edge, which drags its width
    struct Lanes;
    struct Gesture;
    struct UnderHeaders;
    struct AutomationLaneView;   // a lane's curve, under its track's clips
    struct AutomationLaneHeader; // the lane's header, under its track's header

    // An automation lane, under its track's row (model/automation/AutomationModel.h).
    struct LaneRow
    {
        AutomationLane lane;
        int top = 0, height = 0; // from the top of its track's row; no height while its track is shrunk
        bool collapsed = false;  // a thin row: collapsed itself, or its track is
        StripRuns runs {};       // its track's marks that run on into it and past it (layOutRows())
    };

    // A track shown in the playlist, with its lanes under it. Pinned tracks stay in a band at the top; the rest scroll
    // under it.
    struct Row
    {
        TrackRow track;
        int top = 0, height = 0; // in the pinned band, or among the scrolling rows before scrolling; the height is the
                                 // track's own, where its clips are
        std::vector<LaneRow> lanes {};
        int lanesHeight = 0;
        StripRuns runs {}; // its header's marks that run on from the row above it and past it (layOutRows())

        int getTotalHeight() const noexcept { return height + lanesHeight; }
    };

    ProjectContext& context;
    ClipWaveformMaker* const waveformMaker; // the audio clips' waveforms', if any
    SongSelection& selection;               // the context's, by IDs
    SongRange& range;                       // a time range across tracks

    // What the lanes paint of the selection and of the time range selected, as read when they told of a change and as another
    // project opened, as the clips' and the headers' looks are: the selected tracks, the selected automation points, and the
    // range with its tracks (none while it is empty). The points again, once for each pass that reads lanes' points (the
    // selection holds them by their keys, whose indices a change of their curve moves) and after a lane's own events, each
    // time only where the selection or the song changed since they were read (readSelectedPointsIfMoved()): each read finds
    // the keys in the curve; the range after the tools' own changes of it.
    std::vector<TrackID> selectedTracks;
    std::optional<TrackID> shownChannel; // whose devices the lower panel shows (getShownChannel()), as the headers were shown last
    bool isShownBelow (const TrackRow&) const;
    SongSelection::AutomationPoints selectedPoints;
    std::optional<BeatRange> shownRange;
    std::vector<TrackID> shownRangeTracks;
    void readSelection();
    void readSelectedPoints();
    void readSelectedPointsIfMoved();
    std::uint64_t pointsReadAtChange = 0; // the selection's count of its changes as they were read
    int pointsReadAtVersion = -1;         // and the song's version
    int pointsReads = 0;                  // countSelectedPointsReads()
    void readLanesPoints(); // every lane's in view, after the playlist's own edit of their curves (a nudge, clips dragged with theirs)
    void readRange();
    bool isSelectedAsShown (TrackID) const;
    int shownProject = -1; // the project shown (ProjectContext::getProjectNumber()), to tell another one from the same one
    int scrollY = 0;

    SectionsStrip sectionsStrip; // in the time bar, above the ruler

    // Under it, what listeners wrote about the song, while there is any that isn't dealt with, and the note that is open.
    ListenerNotesLane listenerNotesLane;
    ListenerNotesHeader listenerNotesHeader;
    ListenerNoteBand listenerNoteBand;
    bool listenerNotesLaneShown = false, listenerNoteBandShown = false;
    bool listenerNotesWait = false; // for the mouse to go up: the rows move as either comes or goes
    int getListenerNoteBandHeight();
    void showListenerNotes(); // shows them, or takes them away, as there are any

    TempoLane tempoLane; // under the time bar, above the chord lane and the tracks, while the song's tempo changes
    TempoLaneHeader tempoLaneHeader;
    bool tempoLaneShown = false;
    void showTempoLaneWithChanges(); // shows the tempo lane, or takes it away, as the song has more than one tempo or not

    ChordLane chordLane; // under the time bar, above the tracks, while the song has chords
    ChordLaneHeader chordLaneHeader;
    bool chordLaneShown = false;
    void showChordLaneWithChords(); // shows the chord lane, or takes it away, as the song has chords or not

    IconButton addTrackButton;                 // over the track headers, left of the time bar
    IconButton collapseAllButton;              // in its row: every row thin, or every one expanded
    IconButton shrinkOthersButton;             // beside that: every track small but the selected ones, while it is on
    ClipID lastClip;                           // the clip the Draw and Paint tools place copies of
    std::vector<ClipID> clipsSelectedBefore;   // as the selection was last heard of: what a change selected anew
    std::vector<TrackID> tracksSelectedBefore; // (changeListenerCallback())
    std::uint64_t selectionHeardAt = 0;        // the selection's count of its changes as it told of them last: who made them since

    std::optional<BeatRange> loopedSelection; // with a keymap whose selection loops: the selected time range it looped last

    // The header column holds the pinned headers in a band at the top, and below it the scrolling
    // headers, inside headerContent, and what is left under them; the lanes hold the clips in two layers the same way.
    juce::Component headerColumn, pinnedHeaders, scrollingHeaders, headerContent;
    std::unique_ptr<UnderHeaders> underHeaders;

    // While the song has no tracks, what to do, over the lanes, where the eye is, as the mixer and the Devices view say it in
    // place (the owner's UX audit, 2026-11-12; NN/g's empty states: the system's status, a cue to learn, a way to start). It
    // takes no clicks: a double-click there adds a track, and a drop there makes one.
    // Its title is in Phazite's voice, the serif (getVoiceTitleFont()): where Phazite speaks to you rather than shows a control.
    juce::Label emptyTitle, emptyText;
    std::unique_ptr<Lanes> lanes;
    std::unique_ptr<HeaderEdge> headerEdge;
    void keepHeaderWidth();        // tells the app the width the headers' edge was dragged to
    void updateScrollBarColours(); // the rows' scroll bar's, see-through over the lanes
    juce::Component pinnedClips, scrollingClips;

    std::vector<Row> rows;
    std::unordered_map<TrackID, int> rowOf; // rows[i] by its track

    // The headers of the rows in view, by their tracks: every pinned row's, and the scrolling rows' the view shows, with one
    // more at either end, which the Tab key goes on to (scrolling it into view), as a list that shows a window of its rows. A
    // song can have hundreds of tracks: a header is made as its row comes into view, and goes as it leaves, but not while it
    // is in use (it has the keyboard focus, as while its name is typed, or the mouse is pressed on it, as while it is dragged).
    // A screen reader hears the headers in view, and from the headers' column how many tracks there are and which show.
    KeptComponents<TrackID, TrackHeader> headers;
    void showOnHeader (TrackHeader&, const Row&) const; // the row's track, selected or not, faded while it moves

    // Which of the rows' headers and lanes have components (headers and shownLanes): those the view shows, top to
    // bottom, and one more at either end; every pinned one.
    struct ItemsInView
    {
        std::vector<bool> headers;            // by row
        std::vector<std::vector<bool>> lanes; // by row, then by lane
    };

    ItemsInView findItemsInView() const;

    // The headers, lanes and clips made in one go as the view jumps (a scroll bar's thumb dragged far): at most what part of a
    // frame can bear, the rest a turn of the message loop later, and so on (makeRestLater()), so that a jump never stalls a frame.
    // A MakingPass sets their budget while it lives; without one (a rebuild), everything in view is made at once.
    struct MakingPass;
    static constexpr double makingBudgetMs = 6.0;
    static constexpr int alwaysMade = 4;
    MakingBudget making; // the pass's, or one without limits
    bool budgeted = false, restPosted = false;
    void makeRestLater();
    void layOutHeaders (const ItemsInView&); // after the rows were laid out or scrolled

    // The Tab key gave a track's header, or one of its lanes', the keys: it scrolls into view.
    void focusedByKeys (TrackID, std::optional<ParameterRef> lane);
    void scrollToShowSpan (const Row&, int top, int height); // a part of a scrolling row, from its top, all of it in view

    // The lanes in view, as the headers are: each lane's header and view, by its track and parameter.
    struct LaneKey
    {
        TrackID track;
        ParameterRef parameter;

        bool operator== (const LaneKey&) const = default;
    };

    struct LaneKeyHash
    {
        std::size_t operator() (const LaneKey&) const noexcept;
    };

    // The view is declared first, so that the header goes before it.
    struct ShownLane
    {
        std::unique_ptr<AutomationLaneView> view;     // under its track's clips
        std::unique_ptr<AutomationLaneHeader> header; // under its track's header
    };

    KeptComponents<LaneKey, ShownLane, LaneKeyHash> shownLanes;
    const LaneRow* findLaneRow (TrackID, const ParameterRef&) const;
    AutomationLaneView* findLaneView (TrackID, const ParameterRef&) const;
    std::optional<std::pair<TrackID, ParameterRef>> findShownLaneOf (const ParameterRef&) const; // in view or not
    AutomationShape paintShape = AutomationShape::sine;                                          // what the Paint tool draws in a lane
    std::optional<std::vector<ParameterRef>> knownLanes; // the lanes shown when they were built last: none for a new project
    std::vector<TrackID> knownRows;                      // and the tracks

    // The clips on the rows, row by row as the model lists them, which the tools find and select, and where each is in that
    // list. Clips that overlap show one under another in their row (getClipSubRows()); where two crossfade, a later one
    // shows over an earlier one. Only the clips in view have components, made as they come into view: a song can hold
    // thousands of clips (docs/archive/performance-audit.md, section 8). An audio clip's waveform stays until the clip leaves the
    // rows, so that it doesn't load again each time the clip scrolls back into view.
    std::vector<ClipInfo> shownClips;
    std::vector<ClipSubRow> shownSubRows; // shownSubRows[i] is shownClips[i]'s
    std::unordered_map<ClipID, size_t> clipIndex;
    KeptComponents<ClipID, ClipComponent> clipComponents;
    std::unordered_map<ClipID, juce::Rectangle<int>> shownParts; // what showed of each, in its own coordinates (layOutClips())
    std::unordered_map<ClipID, std::unique_ptr<ClipWaveform>> waveforms;
    std::unordered_map<TrackID, FolderSummary> folderSummaries; // what each folder's row shows of its tracks' clips

    // Where audio clips on a track meet, by track, as the model found them at the zoom of crossfadeZoom (its pixels a beat),
    // asked for when the mouse first comes over the track: a mouse move asks the model nothing, which made a move over a
    // track of a dozen audio clips take a frame's time (docs/archive/performance-audit.md, section 16). rebuildClips() forgets them.
    std::unordered_map<TrackID, std::vector<CrossfadeSpot>> crossfadeSpots;
    double crossfadeZoom = 0.0;

    int contentHeight = 0;                    // of the scrolling rows
    int pinnedHeight = 0;                     // of the pinned band
    bool shrinksOthers = false;               // Shrink Other Tracks is on
    std::vector<TrackID> keptTall;            // while it is, the tracks it leaves as tall as they are (readTracksKeptTall())
    std::vector<TrackID> tracksNamed;         // and what the selection named when they were read
    bool rowsHeld = false;                    // a click on one may be a double-click's first: they stay as they are until it can't be
    int rowHolds = 0;                         // how many clicks held them, so that only the last one's end lets them go
    std::optional<BeatPosition> fileDropBeat; // where files dragged over the playlist would go
    int fileDropX = 0;                        // the pointer, in the lanes: where the beat is found again as the view moves
    int fileDropRow = -1;
    bool fileDropOnNewTrack = false; // the file doesn't suit fileDropRow's track: it goes on a new track below it
    bool deviceDropping = false;     // a device from the browser is dragged over the playlist, to fileDropRow
    void showFileDrop (const juce::File& first, juce::Point<int> inLanes); // where a file dragged over the lanes would go
    void showInstrumentDrop (juce::Point<int> inLanes);                    // and an SFZ instrument
    void showItemDrop (const SourceDetails&);                              // and the browser's item

    // What is held over the playlist to be dropped, while it is: at an edge, each frame scrolls the song under it, where it
    // goes in at a beat, and the tracks, by how near the edge it is held (EdgeHold), and shows again where it would go.
    struct HeldDrop
    {
        juce::Point<int> at;                  // the pointer, in the playlist
        juce::File file {};                   // the first of the files, from Explorer,
        std::optional<SourceDetails> item {}; // or the browser's item
    };

    std::optional<HeldDrop> heldDrop;
    EdgeHold dropAlong, dropDown; // the song, and the tracks
    void showHeldDrop();
    void scrollHeldDrop (double seconds) override;
    void letGoOfDrop();      // it is held here no more, and nothing of it shows
    TrackID selectionAnchor; // where Shift-click ranges start

    // While tracks are dragged by a header: where they would go, at a row's track (TrackDrop, model/arrangement/PlaylistModel.h);
    // nothing where they can't go. Before or after a track by the half of it the pointer is in; on a folder, into it in its
    // middle, and before or after it in its top and bottom quarters (before its first track while that shows); under the
    // tracks, at the end.
    struct TrackDropPlace
    {
        int row = -1;
        TrackDrop drop = TrackDrop::before;
    };

    std::optional<TrackDropPlace> trackDrop;
    std::optional<TrackDropPlace> findTrackDrop (int y) const; // y in the lanes
    void fadeMovingHeaders (bool);                             // the selected tracks' while they move, and those in them
    bool headersFaded = false;
    void paintTrackDrop (juce::Graphics&) const;

    // The row the last double-click on a header made thin or whole again (headerDoubleClicked()), and where on it the pointer was,
    // from its top left, until the pointer moves off that place. A row made shorter leaves the pointer over what follows it, the
    // next header, a lane's or the space under the last, where another double-click is for that row again
    // (putBackLastFolded()), but on a button, which takes its own presses.
    struct FoldedRow
    {
        TrackID track {};
        juce::Point<int> pointer {};
    };

    std::optional<FoldedRow> lastFolded;
    juce::Point<int> getPlaceOnRow (TrackID, const juce::MouseEvent&) const; // of a track shown

    // With Snap on and Alt not held, the start or the end of another clip in view that a clip's edge dragged to a place catches, as
    // it catches the grid's lines (Ableton Live's clips do so: a recording seldom ends on the grid): the nearest within
    // SnapTint::reach of the place, and nearer to it than where the grid puts the edge. One that can't be told from a line of the
    // grid's, less than a pixel from it, is on the line. Never one of the clips that move.
    std::optional<BeatPosition> findClipEdge (BeatPosition place, BeatPosition onGrid, const std::vector<ClipID>& moving,
                                              juce::ModifierKeys) const;
    std::optional<BeatPosition> caughtEdge; // the one a drag holds on to now, which a line down the lanes shows
    void showCaughtEdge (std::optional<BeatPosition>);

    std::unique_ptr<Gesture> gesture; // what the mouse is doing in the lanes, from mouse down to mouse up
    juce::Rectangle<int> rubberBand;  // the Select and Zoom tools' rectangle, in the lanes
    bool cancelDrag() override;       // Escape: in the lanes, an automation lane or the tempo lane

    void showProject(); // the open project's, or none
    void projectChanged() override { showProject(); }
    void songChanged (const SongChanges&) override;
    void versionsChanged() override;

    // A command that put the playhead elsewhere (Command::movesPlayhead): the view goes along.
    void commandAdded (const Command&) override {}
    void commandInvoked (const Command&) override;

    // Audio clips whose renders are being made (model/arrangement/AudioClipModel.h): silent until then, and shown so, with
    // how far each has come: asked ten times a second (every third of the ticker's ticks), which walks the song's audio clips
    // while anything renders, and nothing otherwise.
    bool showsRendering = false;
    void lookAtRenders();
    TickedLook renderLook { static_cast<juce::Component&> (*this), 10.0, [this] { lookAtRenders(); } };
    void tick() override;

    // What is being recorded, on each track it records onto, growing as it comes in, as Ableton Live draws it
    // (PlaylistRecording.cpp): a clip that shows it (ClipComponent::showRecording()), from where it started to the
    // playhead, brought up to date at each of the ticker's ticks, and its end at each frame of the display.
    struct ShownRecording;
    std::vector<ShownRecording> shownRecordings;
    void showRecordings();
    void layOutRecordings();
    void playheadShown() override;

    // The rows of tracks.
    std::vector<TrackRow> getShownRows() const; // the playlist's tracks, and the master while it has lanes
    void rebuild();                             // after tracks were added, deleted, moved or changed
    void layOutRows();
    void layOutStripRuns(); // which of the rows' marks run on from one row into the next (Row::runs, LaneRow::runs)
    void updateHeaders();
    void updateCollapseAllButton(); // Collapse All while any row is expanded, Expand All otherwise

    // The automation lanes (PlaylistAutomation.cpp).
    void refreshLanes(); // the rows' lanes as the model has them now, laid out; it scrolls to show a lane shown just now
    void rebuildLanes(); // their headers and views, keeping those of lanes still shown
    void layOutLanes (const ItemsInView&);
    void updateLanes();                                     // their colors, modes, selected points and curves
    void noteLanes();                                       // after the lanes were built: one shown since the last time scrolls into view
    void curvesChanged (const ChangedItems<ParameterRef>&); // a change of automation alone: the lanes of those curves
    int laneReads = 0;                                      // countLaneReads()
    void showLaneMenu (TrackID, const ParameterRef&, bool onPoint = false); // a lane's right-click menu (makeLaneMenu())
    AutomationLaneView* findLaneView (const ParameterRef&) const;           // the lane showing a parameter's automation, if any
    std::optional<std::pair<ParameterRef, int>> pointPressed;               // the automation point pressed or right-clicked last
    void setLaneCollapsed (TrackID, const ParameterRef&, bool collapse);    // expanding one opens a collapsed track
    int getRowAt (int y) const;                                             // y in the lanes; -1 below the last row
    int getRowOf (TrackID) const;
    int getRowTop (const Row&) const; // where a row is in the lanes now

    // Shrink Other Tracks. It leaves tall the tracks the selection names (those selected, those of the selected clips, or a
    // selected device's), and the folders they are in. Where it names none (a note, an automation point or nothing), those it
    // left so before; at first, or once they are gone, the one the lower panel shows; and a track an automation lane is shown
    // on. The rows change once the mouse is up, as they would move under it, and after a click once it can't be a
    // double-click's first, whose second would then be on another track; and what is in view keeps its place.
    void setShrinksOthers (bool);
    bool isShrunk (TrackID) const override;
    bool isKeptTall (const Row&) const;
    std::vector<TrackID> findTracksNamed() const;
    bool readTracksKeptTall(); // true if they are others now
    bool canRowsChange() const;
    void updateShrunk(); // the rows laid out again, if it is on and leaves others tall now
    void layOutRowsInPlace();
    void mouseWasLetGo (const juce::MouseEvent&) override;
    TrackHeader* getHeaderFor (TrackID) const;
    void setScrollY (int);
    void scrollToShow (int row);
    bool isRowFullyInView (int row) const; // all of it, between the pinned rows and the lanes' foot (or a pinned row)
    void updateVerticalScrollBar();

    // The clips.
    void rebuildClips (bool whatClipsHoldChanged = true); // the clips on the rows, as they are now
    void showChangedClips (const SongChanges&);           // those a change was in, and their tracks' rows, as they are now
    void layOutClips();                                   // a component for each clip in view, where it is
    std::unique_ptr<ClipComponent> makeClipComponent (const ClipInfo&);
    void waveformLoaded (ClipID);                                        // more of an audio clip's waveform loaded: its component paints it
    int getZOrderFor (const juce::Component& layer, size_t index) const; // after the clips before it in the list
    void updateClips();                                                  // their colors and whether they are selected
    void showLookOf (ClipComponent&) const;
    juce::Rectangle<int> getClipBounds (const ClipInfo&) const; // in the lanes, in its sub-row
    const ClipInfo* getClipAt (juce::Point<int>) const;         // the one shown on top there, or nullptr
    void clipClicked (ClipID, const juce::ModifierKeys&);
    void showClipMenu();

    // The tools: the mouse in the lanes.
    void lanesMouseMove (const juce::MouseEvent&);
    void lanesMouseDown (const juce::MouseEvent&);
    void lanesMouseDrag (const juce::MouseEvent&);
    void lanesMouseUp (const juce::MouseEvent&);
    void lanesDoubleClick (const juce::MouseEvent&);
    void pressLanes (const juce::MouseEvent&); // the tool's press: what it does at once, and the drag it makes
    void smartToolDown (const juce::MouseEvent&);
    std::optional<CrossfadeSpot> findCrossfadeAt (juce::Point<int>);
    void selectRange (BeatPosition from, BeatPosition to, int fromRow, int toRow);
    ClipID placeClip (int row, BeatPosition, bool snapStart); // a copy of lastClip, for Draw and Paint

    // Audio and MIDI files dropped from Explorer: onto a track that suits them, or onto new tracks.
    void importFiles (const juce::StringArray& paths, juce::Point<int> position);
    bool addFiles (const juce::StringArray& paths, TrackID target, BeatPosition start, bool fromBrowser = false); // one undo step
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

    // Items dragged from the browser: a sound or MIDI file goes in as a file from Explorer does; a device goes on the track
    // it is dropped on, or a new track below the last (phazite::addDeviceTo()).
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    BeatPosition getFileDropBeat (int x) const; // on another clip's edge near x, else the grid line at or before it, unless Alt is held

    void setColourOfSelectedTracks (TrackColourKey);
    void showRulerMenu (BeatPosition) override; // the sections there, the song outlines and the loop
    void timeDrawnOnRuler (BeatRange) override; // with FL Studio's keymap, that time selected on every track
    void loopSelectedRange();                   // with FL Studio's keymap: while a time range is selected, it loops

    // After the last track: a track or a folder (and it shows), and the menu of what can be added there.
    void addTrackAtEnd (bool folder);
    void showAddTrackMenu();

    // What the overview shows: the tracks that hold clips, in the playlist's order, folders' tracks too however collapsed, and
    // each one's clips (its marks' places in time, colours and whether they are faint), which its picture is drawn from. Read
    // whole as the rows are shown again (readOverview(), from the rows' clips and, for the tracks in collapsed folders, the
    // song), and again only for the tracks a change of clips was in (refreshOverviewMarks(): true if their marks are other
    // than they were): a picture of thousands of clips read them all from the song at each step of a drag.
    std::vector<TrackID> overviewTracks;
    std::unordered_map<TrackID, std::vector<OverviewMark>> overviewMarks;
    void readOverview();
    std::vector<OverviewMark> readOverviewMarks (TrackID) const;
    bool refreshOverviewMarks (const std::vector<TrackID>&);

    // TimelineEditor
    juce::Rectangle<int> getTimelineArea() const override;       // the lanes'
    std::vector<OverviewMark> getOverviewMarks() const override; // the sections, and each track's clips, a row each
    BeatRange getContentRange() const override;
    void timelineChanged() override;
    void toolChanged() override;
    void gridChanged() override;
    void verticalScrollBarMoved (double newRangeStart) override;
    bool scrollVerticallyBy (int pixels) override;

    // TrackHeader::Owner
    void trackClicked (TrackID, const juce::ModifierKeys&) override;
    void showTrackMenu (TrackID) override;
    void showColourMenu (TrackID, juce::Component& target) override;
    void trackDragged (TrackHeader&, const juce::MouseEvent&) override;
    bool trackDraggedOut (TrackHeader&, const juce::MouseEvent&) override;
    void trackDragEnded (TrackHeader&, const juce::MouseEvent&) override;
    void trackHeightChanged() override; // the row's height, as the model keeps it now
    void headerFocusedByKeys (TrackID) override;
    void headerPicked (TrackID) override;
    void headerLetKeysGo() override;
    void headerDoubleClicked (TrackID, const juce::MouseEvent&) override;
    bool isWhereLastFolded (const juce::MouseEvent&) const override;
    bool putBackLastFolded (const juce::MouseEvent&) override;
    void pointerMovedOnHeaders (const juce::MouseEvent&) override;

    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection or the range changed
    void handleAsyncUpdate() override { rebuild(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Playlist)
};
} // namespace phazite::ui
