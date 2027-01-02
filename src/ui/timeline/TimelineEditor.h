// SPDX-License-Identifier: AGPL-3.0-or-later
// What the playlist and the piano roll share (docs/design.md, sections 6 and 7): a time line in beats with a
// ruler, zoom, scrolling and the playhead; a grid that positions snap to; and the tools. The commands for
// these act on the editor used last (addTimelineCommands()), so the same keys work in both. The editor holds a part for each
// of its jobs, and runs them together: what it keeps of the song (KeptSong.h), the view (EditorView.h), the parts that draw
// the time line through their windows (TimelineParts.h), the scrolls by hand (TimelineScrolls.h), following the playhead
// (PlayheadFollow.h), the grid (TimelineGrid.h), the tools (ToolChoice.h), the zoom history (ZoomHistory.h), the overview
// (TimelineOverview.h) and the frames' log (FrameLog.h).
#pragma once

#include "EditorView.h"
#include "FrameLog.h"
#include "KeptSong.h"
#include "PlayheadFollow.h"
#include "RulerBars.h"
#include "SmartTool.h"
#include "TimeSignatureMenu.h"
#include "TimelineGrid.h"
#include "TimelineOverview.h"
#include "TimelineParts.h"
#include "TimelineScrolls.h"
#include "TimelineView.h"
#include "ToolChoice.h"
#include "ZoomHistory.h"
#include "song/arrangement/TimelineModel.h"
#include "song/project/ProjectContext.h"
#include "ui/components/ScrollBarFade.h"
#include "ui/components/ToolRow.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/Icons.h"
#include "ui/theme/KeptText.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace phazite::ui
{
class TimelineGesture;
class TimelineEditor;

//==============================================================================
// The ruler over a time line: the bar numbers, each by a tick from its foot, and shorter ticks for the other bars and the
// beats where they are far enough apart to read, nothing finer (the owner, 2026-11-06: "less busy"; the grid under the
// ruler shows the rest). Zoomed in further, so that the ruler always says where it is: each beat labelled with its bar and
// beat ("5.2") once a beat is wide enough for it, then each sixteenth ("5.2.3"), in the muted text colour; and the number
// of the bar under its left edge stays there while the bar's start is scrolled out of view, as a clip's name stays in view,
// pushed aside by the next bar's number as it comes. Its lane along the top holds the loop, as Logic Pro's cycle strip
// does, washed under the pointer: a drag there loops what it covers, a drag on the loop's edges or middle changes or
// moves it, a click turns looping on or off and a double-click loops the whole song. Ctrl+drag anywhere makes a loop too
// (timeDrawnOnRuler()). A range looped on purpose stays in the lane as an outline while looping is off, where a click loops it
// again and a drag changes or moves it. A loop made here is played from its start (startAtLoop()). Lower down, a press takes
// the playhead there and a drag takes it along; the song is silent meanwhile and plays on from where it is let go, if it
// played. While the playhead is elsewhere, its marker shows hollow where Stop goes back to and Play starts next. In a song of
// more than one time signature, each has a flag after the number of the bar it starts (RulerBars.h): a click on it, or a
// right-click, opens its menu (TimeSignatureMenu.h), and a drag moves it from bar line to bar line, there as the mouse goes up.
class TimelineRuler : public juce::Component
{
public:
    explicit TimelineRuler (TimelineEditor&);
    ~TimelineRuler() override;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    juce::Rectangle<int> getLoopLane() const;                   // along the top
    bool isLoopLaneLit() const noexcept { return laneHovered; } // under the pointer (for tests)

    // The labels its last paint drew, each with its text, its left and whether it is a bar's number kept in view at the
    // ruler's left (for tests).
    struct Label
    {
        juce::String text;
        float x = 0.0f;
        bool pinned = false;
    };

    const std::vector<Label>& getLabelsPainted() const noexcept { return labelsPainted; }

    // The time signatures' flags as they show now, from left to right: each one's time signature and where it starts in the
    // song, the bar of the ruler it stands for, from 0, its area, empty where there is no room for more than a mark, and
    // whether its start is out of view, or before the ruler's first bar: such a one doesn't drag.
    struct Flag
    {
        TimeSignatureChange change;
        int bar = 0;
        juce::Rectangle<float> area;
        bool startsEarlier = false;
    };

    std::vector<Flag> getFlags() const;

    // What a click on a flag opens, and a time signature typed there (TimeSignatureField); and the field while it is open.
    juce::PopupMenu getFlagMenu (const Flag&);
    const TimeSignatureField& getTimeSignatureField() const noexcept { return timeSignatureField; }

    // Where a menu's time signature is typed, for one from a place in the song on.
    TypeTimeSignature typeTimeSignatureAt (BeatPosition);

    // Where playback starts, and Stop goes back to, while the playhead is elsewhere, else nothing: the editor gives it as it
    // places the playhead (TimelineEditor::updatePlayhead()), and only a change repaints it. And its marker's box.
    void setStartShown (std::optional<BeatPosition>);
    std::optional<BeatPosition> getStartShown() const noexcept { return startShown; }
    juce::Rectangle<int> getStartMarker() const; // empty while none shows

    // Escape while the mouse is down here (TimelineEditor::keyPressed(), which puts the loop back): the playhead goes back to
    // where it was as the mouse went down, the song playing on from there if it played, and what was selected is selected again
    // where a drag selected something else (timeDrawnOnRuler()); the mouse does nothing more until it goes up.
    // Returns whether the press was doing anything.
    bool cancelDrag();

    // Another project opened, or none: a press going on was on the last one's loop or playhead, and does nothing to this one's.
    void showProject();

private:
    // What a press does (TimelineGesture.h): below the loop's lane, the playhead taken along from the press, or on a time
    // signature's flag, once it drags, the change moved; in the lane, once it drags, a loop made from where it began to the
    // pointer, or the loop's start, end or whole moved. A click in the lane turns looping on or off, and one on a flag opens its
    // menu.
    struct MovePlayhead;
    struct MoveTimeSignature;
    struct LoopDrag; // what the loop's drags share
    struct MakeLoop;
    struct MoveLoopStart;
    struct MoveLoopEnd;
    struct MoveLoop;

    // Where on the ruler the pointer is, for what a press there does.
    enum class Place
    {
        belowLane, // the playhead
        flag,      // a time signature's
        newLoop,   // a loop made, or with Ctrl anywhere
        loopStart,
        loopEnd,
        loop
    };

    TimelineEditor& editor;
    std::unique_ptr<TimelineGesture> gesture; // from the press until the mouse goes up
    bool laneHovered = false;                 // the loop's lane, under the pointer
    std::optional<BeatPosition> startShown;   // setStartShown()
    std::optional<Flag> hoveredFlag;          // the time signature's flag under the pointer
    std::optional<Flag> pressedFlag;          // the one the mouse went down on
    TimeSignatureField timeSignatureField { *this };

    // The bars' numbers as it draws them, by number, each laid out once rather than at each frame the song scrolls; those
    // far from what it painted last let go once there are many. The time signatures' flags' texts, likewise, by both numbers.
    const juce::Font numberFont;
    mutable std::unordered_map<int, KeptText> barNumbers;
    mutable std::unordered_map<int, KeptText> flagTexts;
    std::unordered_map<std::int64_t, KeptText> placeLabels; // the beats' and sixteenths' labels, by their place
    std::vector<Label> labelsPainted;

    KeptText& getBarNumber (int bar) const; // bar from 0
    KeptText& getFlagText (TimeSignature) const;
    KeptText& getPlaceLabel (int bar, int beat, int sixteenth); // sixteenth -1 for a beat's label

    RulerBars layOutBars (juce::Range<int> columns) const; // what shows of the song's bars between two columns, in its view
    std::vector<Flag> getFlagsOf (const RulerBars&) const;
    float getFlagWidth (TimeSignature) const;
    juce::Rectangle<float> getFlagArea (juce::Range<float> x) const;
    void paintLoop (juce::Graphics&);
    void paintFlags (juce::Graphics&, const RulerBars&);
    void paintFlag (juce::Graphics&, TimeSignature, juce::Rectangle<float> area, juce::Colour fill);
    void paintPlaceLabels (juce::Graphics&, const RulerBars&, juce::Range<int> columns, juce::Colour tick);

    double getBeatAt (const juce::MouseEvent&) const; // snapped, unless Alt is held
    Place getPlaceAt (const juce::MouseEvent&) const;
    std::optional<Flag> getFlagAt (juce::Point<float>) const;
    static bool canDrag (const Flag&);
    juce::String describeFlag (const Flag&) const; // for the hint bar
    void showHovered (const juce::MouseEvent&);
    void showFlagMenu (const Flag&);
};

//==============================================================================
class TimelineEditor : public juce::Component,
                       private juce::ScrollBar::Listener,
                       private juce::ComponentListener,
                       private juce::Timer
{
public:
    static constexpr int rulerHeight = 28, scrollBarSize = 12;

    // The editor keeps its grid in the project as that GridOwner's (loadGridSettings()).
    TimelineEditor (CommandBridge&, ProjectContext&, GridOwner);
    ~TimelineEditor() override;

    ProjectContext& getContext() const noexcept { return timelineContext; }
    bool hasProject() const noexcept { return timelineContext.hasProject(); }
    CommandBridge& getCommands() const noexcept { return commands; }

    // What the editor keeps of the song (KeptSong.h): the tempo map and time signatures its ruler, its grid's lines and the
    // parts that draw its time line paint from, the loop as its ruler shows it, and the song's versions it was told of and
    // asked at, by which it and its derived editor keep or read again what they read lazily.
    KeptSong& getKeptSong() noexcept { return keptSong; }
    const KeptSong& getKeptSong() const noexcept { return keptSong; }

    // Its parts' state, for what reads it: the view with its origin and step, the parts that draw the time line (the part of a
    // pixel they are moved by), the scrolls by hand, following the playhead, and the zoom history.
    const EditorView& getEditorView() const noexcept { return editorView; }
    const TimelineParts& getTimelineParts() const noexcept { return timelineParts; }
    const TimelineScrolls& getScrolls() const noexcept { return handScrolls; }
    const PlayheadFollow& getFollow() const noexcept { return playheadFollow; }
    const ZoomHistory& getZoomHistory() const noexcept { return zoomHistory; }

    // The editor's controls, which the area that shows it puts in its tab row, right of its tabs (ui/shell/Panels.h), as
    // Bitwig 6 puts each panel's tools along its top: Snap, the grid, the tools and Follow, and what a derived editor adds;
    // what doesn't fit goes into the row's More menu (ToolRow.h). Until 2026-11-13 they were a toolbar of the editor's own, a
    // row 36 pixels tall under the tabs. A press there makes this the editor in use, as a press in the editor does.
    ToolRow& getToolRow() noexcept { return toolRow; }

    //==============================================================================
    // The time line. Positions are song beats, but the ruler and the grid count from the time origin: the
    // playlist's is the start of the song, and the piano roll's the start of its clip, so that bar 1 is where
    // the clip starts, as in FL Studio and Live. The view doesn't scroll back past it. It starts on the whole pixel of the
    // song nearest the beat it is given, at its zoom (the origin's too, which can be up to half a pixel before the origin),
    // so that everything it shows moves together by whole pixels as it scrolls: started between pixels, each line and edge
    // took the column its own place rounded to, and they stepped at different moments as the view moved by parts of a pixel
    // (dragging past an edge, a trackpad, turning pages), lines' spacing and clips' widths changing by a pixel as they went.
    const TimelineView& getView() const noexcept { return editorView.get(); }
    BeatPosition getTimeOrigin() const noexcept { return editorView.getOrigin(); }
    void setViewStart (BeatPosition);

    // A scroll by hand: the overview's part in view dragged, the wheel, a pan. While the display's frames come
    // (TimelineScrolls::isAtFrames()), the view goes there at the next frame rather than now: a mouse reports up to a
    // thousand times a second, each report moved the view, and a frame, which shows the last of them alone, waits until
    // Windows has no report left (docs/performance.md, "the time bar's overview dragged": 7.5 ms of a frame's 16.7 at a
    // thousand reports a second, the owner's mouse, 2026-11-16, most of it the scroll bar asking the song where it ends at
    // each, which a move of the view at a frame no longer does). Gliding, it goes there over a few frames by parts of a
    // pixel, as it follows the playhead continuously (TimelineParts::getShift()), and rests on a whole step: a pixel of the
    // overview is several of the song, so that a slow drag moved the song in jumps. A pan goes straight there, what it holds staying
    // under the pointer. Without frames (a window on no screen, the tests' unless they ask), the view goes there at once.
    // setViewStart(), and so a zoom, drops a scroll on its way.
    void scrollViewTo (BeatPosition, bool gliding = true);

    // Where the view is going, or is.
    BeatPosition getScrollTarget() const noexcept { return handScrolls.getViewTarget().value_or (getView().start); }

    // Whether scrolls by hand wait for the display's frames (TimelineScrolls::isAtFrames()): from the first frame the display
    // gives (showDisplayFrame(), which its frames call), until none came between two of the editor's ticks (a display asleep;
    // what waits goes at once then). A test that gives the frames itself (showFrame()) says so with setScrollingAtFrames(),
    // which no tick takes back.
    void setScrollingAtFrames (bool);
    void showDisplayFrame (double seconds);

    // Zooms around a place on the time line (x from its left): the beat there stays there, through a run of zooms at the same
    // place (the wheel's notches, a pinch), as the run began, though each view starts on a whole pixel.
    void zoomAround (double x, double factor);
    void zoom (double factor); // around the playhead if it is in view, otherwise the middle
    void zoomTo (BeatRange);
    void zoomToFit(); // shows getContentRange()
    void centreOnPlayhead();

    // Zoom to Selection shows what is selected (getSelectedRange()), filling the editor but for a little room either side, and
    // Zoom Back goes back to how the editor was zoomed before that, Zoom to Fit or the Zoom tool (getZoomHistory()), as Ableton
    // Live's Z and X do (the owner's UX audit, 2026-11-12).
    void zoomToSelection();
    void zoomBack();
    virtual std::optional<BeatRange> getSelectedRange() const { return {}; }

    // How far the view zooms out and in, in pixels per beat: as far as suits the song's bars (TimelineView::minPixelsPerBeat
    // to maxPixelsPerBeat), unless the editor shows something finer (the audio clip editor, to a sample of its clip's audio).
    virtual juce::Range<double> getZoomLimits() const { return { TimelineView::minPixelsPerBeat, TimelineView::maxPixelsPerBeat }; }

    // What the view stays within, if anything: it zooms out no further than all of it and scrolls no further than its ends,
    // Zoom to Fit shows it across the whole width, and the overview spans it. The time line goes on past the song otherwise.
    virtual std::optional<BeatRange> getViewBounds() const { return {}; }
    void movePlayheadTo (BeatPosition); // playback starts there from now on (phazite::movePlayhead())
    void showPlayheadPut();             // the playhead was put elsewhere by hand: shown there at once, and followed again
    void turnPageToPlayhead();          // the same, by a command, the page turned to it where it is out of view
    BeatPosition getPlayheadBeat() const;
    BeatPosition getShownPlayheadBeat() const; // where its line shows: while playing, the beat heard at the frame shown
    bool isPlayheadShowingLinkedClip() const;  // where a linked clip plays elsewhere (getLinkedPlayheadBeat()), for tests

    // A frame of the display, at its vertical blank's time (seconds by juce::Time::getMillisecondCounterHiRes()): while the
    // mouse is down in a press or a drag of the editor's own, the song's changes not yet told are told first
    // (ProjectContext::tellChangesNow()), so that the frame shows the drag's own step (only then, as the selection and the
    // range tell of their changes by messages of their own: TimelineEditor.cpp says more); while the song plays where the
    // editor shows, the playhead moves to the beat heard then (getHeardPlayheadBeat()) and the frame is
    // logged (FrameLog.h); once it stops, the playhead goes where playback went back to, and the log is written. The
    // display's own frames call it from the moment a project shows (a juce::VBlankAttachment); tests call it with times of
    // their own. JUCE workaround W27 (docs/juce-workarounds.md), for the frames' clock.
    void showFrame (double seconds);

    // Where the playhead's line is drawn, in pixels from the time line's left: between pixels, so that it moves evenly, but on
    // a whole pixel while the view scrolls under it (for tests).
    double getPlayheadX() const noexcept { return playheadX; }

    // A tick of its timer, which notices what changed elsewhere (for tests).
    void tickNow() { timerCallback(); }

    // Whether the view follows the playhead while playing, and whether by scrolling continuously (PlayheadFollow.h): Follow
    // and View > Scroll Continuously, which the app keeps in its settings. centreOnPlayhead() follows again after a scroll
    // paused it.
    void setFollowingPlayback (bool shouldFollow);
    void setScrollingContinuously (bool shouldScroll);

    // Scrolling while something is dragged past an edge. Call autoScroll() on each mouse drag, with the drag, the area it
    // scrolls, in the coordinates of the drag's position (juce::MouseEvent::getEventRelativeTo()), and what places what it
    // drags from that drag (its move), then place it: near or past an edge, the view scrolls that way, faster the further out
    // the pointer is, however often the mouse reports. Sideways that is the time line; up and down, scrollVerticallyBy(). While
    // the display's frames come (TimelineScrolls::isAtFrames()), the frames scroll it, as the scrolls by hand go (scrollViewTo()):
    // each frame by its time since the one before, after which what is dragged is placed again from the mouse's last drag, so
    // that the frame shows it under the pointer in the view it shows; a drag's report scrolls nothing then, and the mouse resting
    // at the edge scrolls on. Without frames (a window on no screen, the tests' unless they ask), each drag scrolls by the time
    // since the drag before (the events' own times). A drag that may scroll calls juce::Component::beginDragAutoRepeat() when
    // it starts, so drags keep coming while the mouse is still. The mouse up, Escape, another project, a modal component over
    // the editor, the pointer away from the edges or the drag no longer running ends the scrolling. The drag's callback says
    // whether the drag still runs (it may have stopped itself, as a drag whose items went does), and given a report, places
    // what it drags again from it first.
    enum class ScrollDirections
    {
        sideways,
        upAndDown,
        both
    };

    using HeldDragCallback = std::function<bool (const juce::MouseEvent* again)>;
    void autoScroll (const juce::MouseEvent&, juce::Rectangle<int> area, ScrollDirections, HeldDragCallback);
    static constexpr int autoRepeatInterval = 16; // milliseconds, for beginDragAutoRepeat()

    //==============================================================================
    // The grid (TimelineGrid.h), over the bars of the tempo map the editor keeps; without a project, nothing snaps.
    const GridSettings& getGrid() const noexcept { return timelineGrid.getSettings(); }
    void setGrid (const GridSettings&); // and keeps it in the project
    GridStep getGridStep() const;       // the grid's size at the current zoom, where the view starts

    // How long a step of the grid is at a place; where the first of its lines after one is; and how far a place goes by a step
    // later (1) or earlier (-1), to as far from the line there. Its beats and bars are as long as the time signature there says.
    BeatDuration getGridStepAt (BeatPosition) const;
    BeatPosition getNextGridLine (BeatPosition) const;
    BeatDuration getGridMove (BeatPosition from, int direction) const;
    bool snaps (juce::ModifierKeys) const;                                        // whether snap() moves anything: Snap on, Alt not held
    BeatPosition snap (BeatPosition, juce::ModifierKeys) const;                   // to the nearest line; Alt places freely
    BeatPosition snapDown (BeatPosition, juce::ModifierKeys) const;               // to the line at or before it
    const TimelineGrid& getTimelineGrid() const noexcept { return timelineGrid; } // what paintGridLines() draws, and what tests ask

    // How far a move takes what started at a place, as the pointer has gone a distance: by the grid's steps, so that what is
    // moved stays as far from the grid's lines as it was (Ableton Live's snapping of a move: an item off the grid keeps its
    // offset, and a move up or down alone moves nothing in time; Quantize puts it on a line). With Alt, the distance itself.
    BeatDuration snapMove (BeatPosition from, BeatDuration distance, juce::ModifierKeys) const;
    void showGridMenu();
    juce::PopupMenu makeGridMenu(); // what the grid's button shows: snapping, adapting, triplets and the fixed sizes

    //==============================================================================
    // The tools (ToolChoice.h).
    Tool getTool() const noexcept { return toolChoice.get(); }
    virtual bool canUseTool (Tool) const { return true; }
    void setTool (Tool);

    // Whether a tool's key and command pick the Smart Tool here instead, the tool's button hidden: in the piano roll the Draw
    // Tool would do just what the Smart Tool does (one way to do one thing).
    virtual bool usesSmartToolFor (Tool) const { return false; }

    // Whether a tool has its button in the row now: each the editor uses, but the Zoom Tool only while it is the one in use
    // (its key or the palette picks it), as the wheel with Ctrl and the overview's ends zoom with any tool.
    bool isShownInRow (Tool) const;

    // The tool commands: a tool's key, which springs back, and buttons and the palette, which switch for good (ToolChoice.h).
    void pressTool (Tool);
    void releaseTool(); // the key that pressed it was let go

    // The mouse went up after a press anywhere in the editor, and what the press did is done: what waited for that comes now.
    virtual void mouseWasLetGo (const juce::MouseEvent&) {}

    //==============================================================================
    // What the commands for the selection do in this editor.
    virtual bool canNudgeSelection() const = 0;
    virtual void nudgeSelection (int direction) = 0; // by a step of the grid: earlier (-1) or later (1)
    virtual bool canQuantizeSelection() const = 0;
    virtual void quantizeSelection() = 0;

    // The Quantize command's name here, naming what it uses beyond the grid (the piano roll's strength and swing), or
    // nothing for the plain name.
    virtual juce::String getQuantizeName() const { return {}; }

    // Puts the current shortcuts into the row's tooltips; call after the keymap changed.
    virtual void refreshShortcutTexts();

    // Whether the time line's commands act on this editor: the one used last, while it is on the screen. AppShell
    // sets it; the active editor's tab has a line in the accent colour along its foot (ui/shell/Panels.h).
    bool isActive() const { return active && isShowing(); }
    void setActive (bool);

    // Called when the mouse goes down anywhere in the editor, before its buttons run their commands, so that
    // they act on this editor. (JUCE reports focus changes later.)
    std::function<void()> onUsed;

    // A right-click on the ruler, at a place in the song: the loop's commands, Punch In among them, as Record punches into the
    // loop. The playlist offers the song's sections there too.
    virtual void showRulerMenu (BeatPosition);

    // The item of a ruler's menu that puts a time signature from the bar at a place on ("Add Time Signature Here"), with the
    // list of them (TimeSignatureMenu.h).
    void addTimeSignatureItem (juce::PopupMenu&, BeatPosition);

    // Ctrl and a drag anywhere along the ruler, at each move: the time it covers loops. The playlist, with FL Studio's keymap,
    // selects that time on every track, which loops while it is selected, as FL Studio's does; Escape puts back what was
    // selected.
    virtual void timeDrawnOnRuler (BeatRange);

    // While a drag moves something, where it is now, which the hint bar shows in place of the hints (the owner's UX audit,
    // 2026-11-12, as Logic Pro's help tag and Cubase's info line show it): "Starts at 17.3.1, 2 bars long". Empty while
    // nothing is dragged.
    const juce::String& getDragReadout() const noexcept { return dragReadout; }

    // Says where what a drag moves is now (getDragReadout()), or nothing, as the drag ends, for the editor's parts and its own
    // drags; and the words for it: a place, a length, a start with how long it is, and both ends with it.
    void setDragReadout (const juce::String& text) { dragReadout = text; }
    juce::String describePlace (BeatPosition) const;                          // "17.3.1"
    juce::String describeLength (BeatPosition start, BeatPosition end) const; // "2 bars 1.5 beats long"
    juce::String describeSpan (BeatPosition start, BeatPosition end) const;   // "17.3.1, 2 bars long"
    juce::String describeRange (BeatPosition start, BeatPosition end) const;  // "17.1.1 to 19.1.1, 2 bars long"

    // Escape while the mouse is down takes back all the press and its drag did, in any part of the editor, the loop with it,
    // leaving nothing to undo or redo, as in Ableton Live, Bitwig, Logic Pro and REAPER; the mouse does nothing more until it
    // goes up. Otherwise the key is the commands' (KeyDispatcher), Escape among them. Returns whether it took a press back.
    bool keyPressed (const juce::KeyPress&) override;

    // A trackpad's pinch, anywhere over the editor: zooms around the pointer by as much as the fingers spread or close, as
    // Ctrl and the wheel zoom.
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

protected:
    // What Escape does to what the mouse is doing in the derived editor (keyPressed()): takes it back, and returns whether
    // there was anything to take back.
    virtual bool cancelDrag() { return false; }

    // The whole steps the wheel turned by, at so many steps a notch, the rest kept in rest for its next move: a trackpad
    // sends parts of a notch, many a second, which taken by their direction alone each made a whole step (known bug 55 until
    // 2026-11-14), and rounded each on its own were lost or doubled.
    static int takeWheelSteps (float wheelDelta, double stepsPerNotch, double& rest);

    // Fills the editor's background.
    void paintEditorBackground (juce::Graphics&);

    // Call when another project opens, or none (the derived class's projectChanged()): resets the view and loads the grid
    // the project keeps.
    void showProject();

    // Moves the time origin; the view stays where it is in the song, unless that is before the new origin.
    void setTimeOrigin (BeatPosition);

    // What the view stays within, or how far it zooms, changed (getViewBounds(), getZoomLimits()): the view is placed again
    // within them where it is no longer, and left as it is otherwise, a part of a pixel the playhead's following moved it by
    // too.
    void keepViewWithinBounds();

    // Where beats are drawn, in this component's coordinates: x starts from beat view.start at the left.
    virtual juce::Rectangle<int> getTimelineArea() const = 0;

    // The parts that draw the time line by the view (TimelineParts.h): the ruler, and those the derived class adds, each once,
    // from its constructor, in the order the editor's children are to be drawn in. Each shows through a window of its own
    // (TimelinePartWindow), which the derived class places where the part is to show (placeTimelinePart()), and the part, a
    // step of the view wider (EditorView::getStep(), a pixel at 100 %), fills it. Scrolling continuously moves the parts left
    // by less than a step (TimelineParts::getShift()) inside their windows, so that their edges stay on whole pixels: moved by
    // themselves, a part's edges fell between pixels, and the renderer, rounding them out to whole ones, let the part paint over
    // the column beside it at every frame that moved it one way and not the other (the owner, 2026-11-11: the track headers'
    // edge flickered while the playlist followed the playhead). A part is shown or hidden as any child is; where it shows is
    // TimelineParts::getArea().
    void addTimelinePart (juce::Component&);
    void placeTimelinePart (juce::Component&, juce::Rectangle<int> area); // where it shows, in this component
    // What zoom to fit shows; the scroll bar covers it and some room after it.
    virtual BeatRange getContentRange() const = 0;
    // The view moved or zoomed: lay out and repaint what depends on it.
    virtual void timelineChanged() = 0;
    virtual void toolChanged() {}
    virtual void gridChanged() {}
    // The vertical scroll bar was dragged; it is the derived class's to set up and use.
    virtual void verticalScrollBarMoved (double /*newRangeStart*/) {}

    // A scroll of the rows by hand (their scroll bar, the wheel, a pan): at the next frame while the display's frames come,
    // as scrollViewTo() and for its reason, else at once, through verticalScrollBarMoved(). The rows are by whole pixels, so
    // they go straight there. TimelineScrolls::getRowsTarget() is where they are going, for a scroll counted from where they
    // are (the wheel's); the derived class's setter calls rowsPlaced() when it puts them elsewhere, which drops a scroll on its
    // way.
    void scrollRowsTo (int y);
    void rowsPlaced() noexcept { handScrolls.dropRowsAim(); }

    // A zoom by hand that comes at each of the mouse's reports (an end of the overview's part in view dragged): at the next
    // frame, likewise.
    void zoomViewTo (BeatRange);
    // Scrolls the content up (negative) or down by some pixels, for autoScroll(); returns true if it moved.
    virtual bool scrollVerticallyBy (int /*pixels*/) { return false; }

    // What a frame scrolls for something held at an edge: the view sideways by so many pixels, whole steps of it, and the rows
    // by whole pixels; returns true if either moved. And at each frame, while a project shows, what the derived class scrolls so
    // for what is held over it to be dropped (the playlist, for files and the browser's items).
    bool scrollAtEdge (juce::Point<double> pixels);
    virtual void scrollHeldDrop (double /*seconds*/) {}

    // A drag held at an edge scrolls no more (autoScroll()): what it drags went out of the editor (a track header carried away).
    void letGoOfHeldDrag();
    // Where the playhead shows instead of the song's position, in song beats: the piano roll shows there where the
    // notes it edits are playing while a clip linked to its own plays elsewhere in the song. Nothing as a rule.
    virtual std::optional<double> getLinkedPlayheadBeat (double /*songBeat*/) const { return {}; }
    // The playhead's line was placed again (at each frame of the display while the song plays): for what follows it, as the
    // playlist's recordings grow with it.
    virtual void playheadShown() {}
    // What a tool does here, for its button's tooltip.
    virtual juce::String describeToolHere (Tool toolToDescribe) const { return describeTool (toolToDescribe); }

    // The row's controls (getToolRow()): Snap, the grid, a button for each of allTools, in order, that the editor uses
    // (canUseTool()), and Follow. A derived editor adds its own after them.
    juce::OwnedArray<IconButton> toolButtons;
    IconButton snapButton;
    RowMenuButton gridButton; // the grid's size as the editor uses it now, a quieter word after it while it adapts to the zoom
    IconButton followPlaybackButton;
    ToolRow toolRow;
    TimelineRuler ruler { *this };
    juce::ScrollBar horizontalScrollBar { false }, verticalScrollBar { true };
    ScrollBarFade verticalFade { verticalScrollBar, *this }; // the rows' bar, over them, shown while it is wanted

    // The room the vertical scroll bar takes: none while everything fits, when it hides (the editor is laid out again
    // when it shows or hides). The horizontal one always shows, as the time line goes on past the song.
    int getVerticalScrollBarWidth() const noexcept { return verticalScrollBar.isVisible() ? scrollBarSize : 0; }

    // How the editor is zoomed now, for Zoom Back: before Zoom to Selection and Zoom to Fit, and before each of the Zoom tool's
    // clicks and drags (the wheel, a pinch and the overview zoom in small steps, which a turn the other way takes back).
    void rememberZoom();

    // The mouse wheel over the time line. Each notch zooms by a step around x, or scrolls in time.
    void zoomByWheel (float x, float wheelDelta);
    void scrollByWheel (float wheelDelta);
    static double getWheelNotches (float wheelDelta);

    void updatePlayhead();
    void updateScrollBar(); // for the content's end as it is now (getContentRange()), and the view
    void updateGridControls();
    void keepGridButtonRight();
    std::optional<GridStep> gridStepShown; // the one its button names

    // The view scrolled or zoomed sideways by the user, as a scroll bar does it: following the playhead pauses (the playlist's
    // overview of the song does it too).
    void pauseFollowing();

    // What the editor shows, the whole of it, in miniature along its time bar's top (TimelineOverview.h), in place of a scroll
    // bar under the editor: the derived class shows it (getOverview()), hides horizontalScrollBar, and calls
    // overviewContentChanged() when the marks it gives change.
    virtual std::vector<OverviewMark> getOverviewMarks() const { return {}; }
    void overviewContentChanged();
    juce::Component& getOverview() noexcept;
    static constexpr int overviewHeight = 20;

    // A scroll bar over what it scrolls, thin and see-through, as FL Studio's are: its colours, again for another theme.
    static void makeSeeThrough (juce::ScrollBar&);

private:
    friend class TimelineOverview; // which scrolls and zooms the editor as its thumb is dragged

    struct Playhead;
    struct UseListener;

    CommandBridge& commands;
    const GridOwner gridOwner;
    ProjectContext& timelineContext;

    // Its parts. What it keeps of the song listens to the context from the editor's member initialisers, so that it is told
    // of each change before the derived editor, which adds itself in its constructor (KeptSong.h).
    KeptSong keptSong { timelineContext, ruler };
    EditorView editorView;
    TimelineGrid timelineGrid { keptSong.getTempoMap(), editorView };
    ToolChoice toolChoice;
    juce::Component::SafePointer<juce::Component> pressedOn; // what the mouse went down on, in the editor or its tool row
    void forgetLostPress();
    PlayheadFollow playheadFollow;
    TimelineScrolls handScrolls;
    ZoomHistory zoomHistory;
    FrameLog frameLog;

    juce::String dragReadout;
    LoopState loopAtPress;      // as the mouse went down, for Escape (keyPressed())
    bool holdsTimeline = false; // the mouse went down on a part that draws the time line, and is down still: the view stays put
    bool active = false;
    bool layingOutForScrollBar = false, scrollBarChangedMeanwhile = false;
    std::unique_ptr<Playhead> playhead;
    std::unique_ptr<TimelineOverview> overview; // made as the derived class first asks for it
    TimelineParts timelineParts;                // addTimelinePart()
    juce::VBlankAttachment playheadFrames;      // showFrame() at each frame of the display, while a project shows
    std::unique_ptr<UseListener> useListener;
    double playheadX = 0.0; // getPlayheadX()

    // A drag held at an edge while the display's frames come (autoScroll()): the mouse's last report of it, what it was a report
    // to, and what places what it drags again; and a frame's scroll of it.
    std::optional<juce::MouseEvent> heldDrag;
    juce::Component::SafePointer<juce::Component> heldDragComponent;
    HeldDragCallback placeHeldDrag;
    void scrollHeldDrag (double seconds);

    void placeView (BeatPosition, bool readContent); // setViewStart(), a scroll on its way kept; the content's end read again or not

    // The beat a run of zooms around a place began on, and the view it left (zoomAround()): another zoom there, from that view,
    // keeps that beat there. Read again from the view, it moved by the part of a pixel each zoom's whole start rounded it by,
    // which every zoom after multiplied: a hundred pixels away after zooming into a sample from a whole file.
    struct ZoomAnchor
    {
        double x = 0.0;
        BeatPosition beat, start;
        double pixelsPerBeat = 0.0;
    };

    std::optional<ZoomAnchor> zoomAnchor;
    void applyZoomLimits();                         // the editor's (getZoomLimits(), getViewBounds()) for the view's width now
    BeatPosition keepInBounds (BeatPosition) const; // a start of the view within getViewBounds(), at the zoom now
    void advanceScrolls (double seconds);           // a frame's share of the scrolls by hand on their way
    void finishScrolls();                           // all of them, at once
    void showViewInScrollBar();                     // the view, for the content's end as the scroll bar knows it
    void setSubPixel (float);                       // moves the time line's parts left by it, in their windows
    void updateViewStep();                          // for the display's scale now
    void applyTool (Tool);                          // the tool chosen: its button lit, and the derived editor told

    // Follow's look and tooltip: lit while the view follows the playhead; in the attention colour while a scroll has paused it as
    // the song plays, a click following again, as Ableton Live's Follow turns orange while paused; plain while it is off. Only
    // a change repaints it.
    void updateFollowButton();
    int shownFollow = -1;

    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void componentVisibilityChanged (juce::Component&) override; // the vertical scroll bar showed or hid itself
    void timerCallback() override;                               // notices what changed elsewhere, a few times a second
    void followPlayhead();                                       // moves the playhead, and turns the page while playing
    void writeFrameLog();                                        // the frames since playback started, into Phazite's log

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineEditor)
};

//==============================================================================
// Paints the grid's vertical lines over an area of an editor: bars, beats and the steps between them, as
// fine as the snapping unless the lines would be too close to see. area is in the editor's time line
// coordinates (x 0 is view.start), as the Graphics context is.
void paintGridLines (juce::Graphics&, const TimelineEditor&, juce::Rectangle<int> area);

// The commands for the editor used last (getActiveEditor() may return nullptr): zooming, following
// playback, the grid, the tools, and nudging and quantizing the selection.
void addTimelineCommands (CommandRegistry&, std::function<TimelineEditor*()> getActiveEditor);
} // namespace phazite::ui
