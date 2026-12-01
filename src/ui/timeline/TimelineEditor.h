// SPDX-License-Identifier: AGPL-3.0-or-later
// What the playlist and the piano roll share (docs/design.md, sections 6 and 7): a time line in beats with a
// ruler, zoom, scrolling and the playhead; a grid that positions snap to; and the tools. The commands for
// these act on the editor used last (addTimelineCommands()), so the same keys work in both.
#pragma once

#include "FrameLog.h"
#include "SmartTool.h"
#include "TimelineView.h"
#include "model/arrangement/TimelineModel.h"
#include "model/project/ProjectContext.h"
#include "model/transport/SongTempoMap.h"
#include "ui/components/ScrollBarFade.h"
#include "ui/components/ToolRow.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/Icons.h"

#include <memory>
#include <optional>

namespace phazite::ui
{
class TimelineEditor;

//==============================================================================
// The grid's button in an editor's row (TimelineEditor::getToolRow()): the grid's size as the editor uses it now, "1/4 beat" or
// "2 bars", with "auto" after it, quieter, while the grid adapts to the zoom, and an arrow that says a click opens the grid's
// menu. As wide as what it says (getIdealWidth()): it was 180 pixels wide in a toolbar of its own until 2026-11-13.
class GridButton : public juce::Button
{
public:
    GridButton();

    void setGrid (const juce::String& size, bool adaptive);
    int getIdealWidth() const;

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    juce::String size;
    bool adaptive = false;
    std::unique_ptr<juce::Drawable> arrow;
    juce::Colour arrowColour { juce::Colours::black };
};

//==============================================================================
// The ruler over a time line: the bar numbers, each by a tick from its foot, and shorter ticks for the other bars and the
// beats where they are far enough apart to read, nothing finer (the owner, 2026-11-06: "less busy"; the grid under the
// ruler shows the rest). Its lane along the top holds the loop, as Logic Pro's cycle strip does, washed under the pointer:
// a drag there loops what it covers, a drag on the loop's edges or middle changes or moves it, a click turns looping on or
// off and a double-click loops the whole song. Ctrl+drag anywhere makes a loop too, as FL Studio's does. Lower down, a
// press takes the playhead there and a drag takes it along; the song is silent meanwhile and plays on from where it is let
// go, if it played.
class TimelineRuler : public juce::Component
{
public:
    explicit TimelineRuler (TimelineEditor&);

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

    // Escape while the mouse is down here (TimelineEditor::keyPressed()): the loop, or the playhead, goes back to where it was
    // as the mouse went down, the song playing on from there if it played; the mouse does nothing more until it goes up.
    // Returns whether the press was doing anything.
    bool cancelDrag();

private:
    // What a press in the loop's lane does once it drags.
    enum class LoopDrag
    {
        none,
        create, // loops from where it began to the pointer
        moveStart,
        moveEnd,
        move
    };

    TimelineEditor& editor;
    LoopDrag loopDrag = LoopDrag::none;
    bool loopDragged = false;      // past the threshold: not a click
    bool draggingPlayhead = false; // a press below the loop's lane, until it is let go
    bool pausedForDrag = false;    // and whether it paused playback, to play on at its end
    bool laneHovered = false;      // the loop's lane, under the pointer
    double loopAnchor = 0.0;       // the beat where the press was, snapped
    double loopStartAtPress = 0.0, loopEndAtPress = 0.0;
    LoopState loopAtPress;                          // all of it, for Escape
    BeatPosition playheadAtPress, playStartAtPress; // where the playhead was, and where Stop went back to, for Escape

    void movePlayhead (const juce::MouseEvent&);
    double getBeatAt (const juce::MouseEvent&) const; // snapped, unless Alt is held
    LoopDrag getLoopDragAt (const juce::MouseEvent&) const;
    void dragLoop (const juce::MouseEvent&);
};

//==============================================================================
// The window a part of an editor that draws the time line shows through (TimelineEditor::addTimelinePart()): on whole pixels,
// untransformed, where the part shows, and clipping it there. The part fills it from its left and is wider by as much as
// scrolling continuously moves it left (TimelineEditor::getSubPixel(), less than the view's step, a pixel at 100 %), so that
// it still covers all of it. JUCE workaround W11 (docs/juce-workarounds.md).
class TimelinePartWindow : public juce::Component,
                           private juce::ComponentListener
{
public:
    explicit TimelinePartWindow (juce::Component& part);
    ~TimelinePartWindow() override;

    juce::Component* getPart() const noexcept { return part.getComponent(); }
    void setOverhang (int pixels); // how much wider than the window the part is (TimelineEditor::getViewStep())
    void resized() override;

    // Opaque while its part shows and is (the part covers it whole, at any part of a pixel), so that what is behind needn't
    // paint at each frame the part moves by one; the part paints it all.
    void paint (juce::Graphics&) override {}

private:
    juce::Component::SafePointer<juce::Component> part; // which goes before its window, as the editor's derived class's
    int overhang = 1;

    void componentVisibilityChanged (juce::Component&) override;
    void componentBeingDeleted (juce::Component&) override;
};

// What of the time line shows around a component inside one of an editor's time line parts (a clip in the playlist's lanes),
// in that component's own coordinates: its part's window, which scrolling continuously moves the part a part of a pixel
// under. What stays in view as the song scrolls past the view's edges (a clip's name) goes in it, so that it stays put on the
// screen's pixels; in the part's own bounds it would move with the part, back and forth at every frame by up to a pixel. Its
// own bounds, if it is in none.
juce::Rectangle<float> getShownTimeline (const juce::Component&);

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

    // The song's tempo map and time signatures as the editor keeps them (model/transport/SongTempoMap.h), which its ruler,
    // its grid's lines and the parts that draw its time line paint from: taken as another project opens and as the song's
    // tempo map changes (ProjectContext.h: SongChanges::tempo), and again by what changes it and shows it at once (the tempo
    // lane's own edits: readTempoMap()).
    const SongTempoMap& getTempoMap() const noexcept { return tempoMap; }
    void readTempoMap();

    // The loop as the ruler shows it (none while playback doesn't loop), and whether Record punches into it: taken as another
    // project opens and as the song's changes tell of them (SongChanges::loop), and at once by what changes them here (the
    // ruler's own drags and clicks, a selected range that loops: readLoop(), which repaints the ruler where they changed).
    const std::optional<BeatRange>& getLoopShown() const noexcept { return shownLoop; }
    bool isPunchShown() const noexcept { return shownPunch; }
    void readLoop();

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
    const TimelineView& getView() const noexcept { return view; }
    BeatPosition getTimeOrigin() const noexcept { return timeOrigin; }
    void setViewStart (BeatPosition);

    // A scroll by hand: the overview's part in view dragged, the wheel, a pan. While the display's frames come
    // (isScrollingAtFrames()), the view goes there at the next frame rather than now: a mouse reports up to a thousand times a
    // second, each report moved the view, and a frame, which shows the last of them alone, waits until Windows has no
    // report left (docs/performance.md, "the time bar's overview dragged": 7.5 ms of a frame's 16.7 at a thousand reports a
    // second, the owner's mouse, 2026-11-16, most of it the scroll bar asking the song where it ends at each, which a move
    // of the view at a frame no longer does). Gliding, it goes there over a few frames by parts of a
    // pixel, as it follows the playhead continuously (getSubPixel()), and rests on a whole step: a pixel of the overview is
    // several of the song, so that a slow drag moved the song in jumps. A pan goes straight there, what it holds staying
    // under the pointer. Without frames (a window on no screen, the tests' unless they ask), the view goes there at once.
    // setViewStart(), and so a zoom, drops a scroll on its way.
    void scrollViewTo (BeatPosition, bool gliding = true);
    BeatPosition getScrollTarget() const noexcept { return scrollTarget.value_or (view.start); } // where it is going, or is

    // Whether scrolls by hand wait for the display's frames: from the first frame the display gives (showDisplayFrame(),
    // which its frames call), until none came between two of the editor's ticks (a display asleep; what waits goes at once
    // then). A test that gives the frames itself (showFrame()) says so with setScrollingAtFrames(), which no tick takes back.
    bool isScrollingAtFrames() const noexcept { return framesComing; }
    void setScrollingAtFrames (bool);
    void showDisplayFrame (double seconds);

    void zoomAround (double x, double factor); // x from the left of the time line
    void zoom (double factor);                 // around the playhead if it is in view, otherwise the middle
    void zoomTo (BeatRange);
    void zoomToFit(); // shows getContentRange()
    void centreOnPlayhead();

    // Zoom to Selection shows what is selected (getSelectedRange()), filling the editor but for a little room either side, and
    // Zoom Back goes back to how the editor was zoomed before that or Zoom to Fit, as Ableton Live's Z and X do (the owner's
    // UX audit, 2026-11-12). Neither moves a view the editor keeps fixed (isViewFixed()).
    void zoomToSelection();
    void zoomBack();
    bool canZoomBack() const noexcept { return ! zoomHistory.empty(); }
    virtual std::optional<BeatRange> getSelectedRange() const { return {}; }

    // Whether the view stays where the editor puts it (zoomTo()): zooming, scrolling and centring by the user, and turning
    // the page while playing, leave it. The audio clip editor's shows its clip's whole audio, always.
    virtual bool isViewFixed() const { return false; }
    void movePlayheadTo (BeatPosition); // playback starts there from now on (phazite::movePlayhead())
    BeatPosition getPlayheadBeat() const;
    BeatPosition getShownPlayheadBeat() const; // where its line shows: while playing, the beat heard at the frame shown
    bool isPlayheadShowingLinkedClip() const;  // where a linked clip plays elsewhere (getLinkedPlayheadBeat()), for tests

    // A frame of the display, at its vertical blank's time (seconds by juce::Time::getMillisecondCounterHiRes()): while the
    // song plays where the editor shows, the playhead moves to the beat heard then (getHeardPlayheadBeat()) and the frame is
    // logged (FrameLog.h); once it stops, the playhead goes where playback went back to, and the log is written. The
    // display's own frames call it from the moment a project shows (a juce::VBlankAttachment); tests call it with times of
    // their own. JUCE workaround W27 (docs/juce-workarounds.md), for the frames' clock.
    void showFrame (double seconds);

    // Where the playhead's line is drawn, in pixels from the time line's left: between pixels, so that it moves evenly, but on
    // a whole pixel while the view scrolls under it (for tests).
    double getPlayheadX() const noexcept { return playheadX; }

    // How many times it asked for the content's range to show it in its scroll bar (getContentRange()), and a tick of its
    // timer, which notices what changed elsewhere (for tests).
    int getContentAsks() const noexcept { return contentAsks; }
    void tickNow() { timerCallback(); }

    // Scrolling continuously, how far the song has moved past the view's whole step (getViewStep(), a pixel at 100 %), from 0
    // up to the step, by which the editor's parts that draw the time line (addTimelinePart()) are moved left inside their
    // windows, so that the song glides under the playhead rather than stepping a pixel at a time (docs/archive/performance-audit.md,
    // section 16, option 15); 0 otherwise (for tests).
    float getSubPixel() const noexcept { return subPixel; }

    // The whole pixels the view's start goes by (setViewStart()): one where the display's scale makes each of the editor's
    // pixels a whole number of the screen's (100 %, 200 %), and otherwise the fewest that do (two at 150 %, four at 125 % and
    // 175 %), so that what is drawn on the screen's own pixels (TimelineView::beatToEdge()) is sharp in every view, as what is
    // drawn on the editor's columns is. Started on one of the editor's pixels, notes' edges came out half a screen pixel off in
    // every other view at 150 % (known bug 17 until 2026-11-11). Scrolling continuously moves the parts by less than this.
    int getViewStep() const noexcept { return viewStep; }

    // While playing, turn the page when the playhead reaches the right edge; or, scrolling continuously (View > Scroll
    // Continuously, which the app keeps in its settings), keep the playhead in the middle and scroll the song under it, as
    // Logic Pro's Scroll in Play and Cubase's Stationary Cursor do. Scrolling the view sideways while the song plays pauses
    // either, as in Ableton Live, until playback starts again, the playhead is moved or the view is centred on it
    // (centreOnPlayhead()).
    bool isFollowingPlayback() const noexcept { return followPlayback; }
    void setFollowingPlayback (bool shouldFollow);
    bool isFollowingPaused() const noexcept { return followPaused; }
    bool isScrollingContinuously() const noexcept { return scrollContinuously; }
    void setScrollingContinuously (bool shouldScroll);

    // Scrolling while something is dragged past an edge. Call autoScroll() on each mouse drag, with the drag
    // and the area it scrolls, in the coordinates of the drag's position (juce::MouseEvent::getEventRelativeTo()):
    // near or past an edge, the view scrolls that way, faster the further out the pointer is, by the time since the
    // drag before (the events' own times), however often the mouse reports. Sideways that is the time line; up and
    // down, scrollVerticallyBy(). Returns true if anything scrolled. A drag that may scroll calls
    // juce::Component::beginDragAutoRepeat() when it starts, so drags keep coming while the mouse is still.
    enum class ScrollDirections
    {
        sideways,
        upAndDown,
        both
    };

    bool autoScroll (const juce::MouseEvent&, juce::Rectangle<int> area, ScrollDirections = ScrollDirections::both);
    static constexpr int autoRepeatInterval = 16; // milliseconds, for beginDragAutoRepeat()

    //==============================================================================
    // The grid.
    const GridSettings& getGrid() const noexcept { return grid; }
    void setGrid (const GridSettings&); // and keeps it in the project
    GridStep getGridStep() const;       // the grid's size at the current zoom, over the bars of the tempo map it keeps (getTempoMap())
    double getGridStepInBeats() const;
    BeatPosition snap (BeatPosition, juce::ModifierKeys) const;     // to the nearest line; Alt places freely
    BeatPosition snapDown (BeatPosition, juce::ModifierKeys) const; // to the line at or before it

    // How far a move takes what started at a place, as the pointer has gone a distance: by the grid's steps, so that what is
    // moved stays as far from the grid's lines as it was (Ableton Live's snapping of a move: an item off the grid keeps its
    // offset, and a move up or down alone moves nothing in time; Quantize puts it on a line). With Alt, the distance itself.
    BeatDuration snapMove (BeatPosition from, BeatDuration distance, juce::ModifierKeys) const;
    void showGridMenu();
    juce::PopupMenu makeGridMenu(); // what the grid's button shows: snapping, adapting, triplets and the fixed sizes

    //==============================================================================
    // The tools.
    Tool getTool() const noexcept { return tool; }
    virtual bool canUseTool (Tool) const { return true; }
    void setTool (Tool);

    // Whether a tool's key and command pick the Smart Tool here instead, the tool's button hidden: in the piano roll the Draw
    // Tool would do just what the Smart Tool does (one way to do one thing).
    virtual bool usesSmartToolFor (Tool) const { return false; }

    // The tool commands. Tool keys spring back, as in Bitwig and Live: tapping a tool's key switches to the
    // tool, but holding the key while using the mouse keeps the tool only until the key is let go (or, if a
    // drag is still going on then, until it ends). Buttons and the palette switch for good. A tool chosen while the mouse is
    // down in the editor takes over once it goes up: what the mouse is doing goes on with the tool it began with.
    void pressTool (Tool);
    void releaseTool(); // the key that pressed it was let go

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

    // A right-click on the ruler, at a place in the song: the loop's commands. The playlist offers the song's
    // sections there too.
    virtual void showRulerMenu (BeatPosition);

    // While a drag moves something, where it is now, which the hint bar shows in place of the hints (the owner's UX audit,
    // 2026-11-12, as Logic Pro's help tag and Cubase's info line show it): "Starts at 17.3.1, 2 bars long". Empty while
    // nothing is dragged.
    const juce::String& getDragReadout() const noexcept { return dragReadout; }

    // Escape while the mouse is down takes back all the press and its drag did, in any part of the editor, leaving nothing
    // to undo or redo, as in Ableton Live, Bitwig, Logic Pro and REAPER; the mouse does nothing more until it goes up.
    // Otherwise the key is the commands' (KeyDispatcher), Escape among them.
    bool keyPressed (const juce::KeyPress&) override;

    // A trackpad's pinch, anywhere over the editor: zooms around the pointer by as much as the fingers spread or close, as
    // Ctrl and the wheel zoom (nothing in a view the editor keeps fixed, isViewFixed()).
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

protected:
    // What Escape does to what the mouse is doing in the derived editor (keyPressed()): takes it back, and returns whether
    // there was anything to take back.
    virtual bool cancelDrag() { return false; }

    // The whole steps the wheel turned by, at so many steps a notch, the rest kept in rest for its next move: a trackpad
    // sends parts of a notch, many a second, which taken by their direction alone each made a whole step (known bug 55 until
    // 2026-11-14), and rounded each on its own were lost or doubled.
    static int takeWheelSteps (float wheelDelta, double stepsPerNotch, double& rest);

    // Says where what a drag moves is now (getDragReadout()), or nothing, as the drag ends; and the words for it: a clip's or a
    // note's start and end, and a place with a value at it.
    void setDragReadout (const juce::String& text) { dragReadout = text; }
    juce::String describePlace (BeatPosition) const;                          // "17.3.1"
    juce::String describeLength (BeatPosition start, BeatPosition end) const; // "2 bars 1.5 beats long"
    juce::String describeSpan (BeatPosition start, BeatPosition end) const;   // "17.3.1, 2 bars long"

    // Fills the editor's background.
    void paintEditorBackground (juce::Graphics&);

    // Call when another project opens, or none (the derived class's projectChanged()): resets the view and loads the grid
    // the project keeps.
    void showProject();

    // The one rule for what an editor keeps of the song by the song's version it read it at (ProjectContext::getSongVersion()),
    // read again where it is used next once the version differs: told of changes that alter nothing of what it read, what was
    // read at or after the version the changes told before these ended at (heardBefore) holds at the version these end at
    // (now: SongChanges::version), as every change between is one of these; what was read before that is left as it is, to be
    // read again where it is used next, whether or not a change told since concerned it. So what isn't kept by this rule is
    // read again, never kept stale.
    static void keepIfReadSince (int& readAt, int heardBefore, int now) noexcept
    {
        if (readAt >= heardBefore)
            readAt = now;
    }

    // The content's range asked last (the timer asks it again once told of a change of the song since), by that rule: call when the
    // derived class is told of a change of the song that alters nothing getContentRange() depends on.
    void keepContentAsAsked (int heardBefore, int now) noexcept { keepIfReadSince (contentSongVersion, heardBefore, now); }

    // Moves the time origin; the view stays where it is in the song, unless that is before the new origin.
    void setTimeOrigin (BeatPosition);

    // Where the view starts when it starts at the time origin: the whole pixel of the song nearest it (setViewStart()). A view
    // kept so many pixels from the origin counts them from here.
    BeatPosition getEarliestStart() const;

    // Where beats are drawn, in this component's coordinates: x starts from beat view.start at the left.
    virtual juce::Rectangle<int> getTimelineArea() const = 0;

    // The parts that draw the time line by the view: the ruler, and those the derived class adds, each once, from its
    // constructor, in the order the editor's children are to be drawn in. Each shows through a window of its own
    // (TimelinePartWindow), which the derived class places where the part is to show (placeTimelinePart()), and the part, a
    // step of the view wider (getViewStep(), a pixel at 100 %), fills it. Scrolling continuously moves the parts left by less
    // than a step (getSubPixel()) inside their windows, so that their edges stay on whole pixels: moved by themselves, a part's
    // edges fell between pixels, and the
    // renderer, rounding them out to whole ones, let the part paint over the column beside it at every frame that moved it one
    // way and not the other (the owner, 2026-11-11: the track headers' edge flickered while the playlist followed the playhead).
    // A part is shown or hidden as any child is.
    void addTimelinePart (juce::Component&);
    void placeTimelinePart (juce::Component&, juce::Rectangle<int> area);    // where it shows, in this component
    juce::Rectangle<int> getTimelinePartArea (const juce::Component&) const; // where it shows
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
    // they go straight there. getRowsTarget() is where they are going, for a scroll counted from where they are (the
    // wheel's); the derived class's setter calls rowsPlaced() when it puts them elsewhere, which drops a scroll on its way.
    void scrollRowsTo (int y);
    int getRowsTarget (int current) const noexcept { return rowsTarget.value_or (current); }
    void rowsPlaced() noexcept { rowsTarget.reset(); }

    // A zoom by hand that comes at each of the mouse's reports (an end of the overview's part in view dragged): at the next
    // frame, likewise.
    void zoomViewTo (BeatRange);
    // Scrolls the content up (negative) or down by some pixels, for autoScroll(); returns true if it moved.
    virtual bool scrollVerticallyBy (int /*pixels*/) { return false; }
    // Where the playhead shows instead of the song's position, in song beats: the piano roll shows there where the
    // notes it edits are playing while a clip linked to its own plays elsewhere in the song. Nothing as a rule.
    virtual std::optional<double> getLinkedPlayheadBeat (double /*songBeat*/) const { return {}; }
    // The playhead's line was placed again (at each frame of the display while the song plays): for what follows it, as the
    // playlist's recordings grow with it.
    virtual void playheadShown() {}
    // A frame of the display is about to be painted (at each one, playing or not, before showFrame() moves the playhead): for
    // what must be up to date in it that the editor would otherwise hear of a message later, after the frame.
    virtual void frameComing() {}
    // What a tool does here, for its button's tooltip.
    virtual juce::String describeToolHere (Tool toolToDescribe) const { return describeTool (toolToDescribe); }

    // The row's controls (getToolRow()): Snap, the grid, a button for each of allTools, in order, that the editor uses
    // (canUseTool()), and Follow, which a derived editor whose view doesn't follow the playhead leaves out (isViewFixed()).
    // A derived editor adds its own after them.
    juce::OwnedArray<IconButton> toolButtons;
    IconButton snapButton { "Snap to grid", Icon::magnet };
    GridButton gridButton;
    IconButton followPlaybackButton { "Follow playback", Icon::follow };
    ToolRow toolRow;
    TimelineRuler ruler { *this };
    juce::ScrollBar horizontalScrollBar { false }, verticalScrollBar { true };
    ScrollBarFade verticalFade { verticalScrollBar, *this }; // the rows' bar, over them, shown while it is wanted

    // The room the vertical scroll bar takes: none while everything fits, when it hides (the editor is laid out again
    // when it shows or hides). The horizontal one always shows, as the time line goes on past the song.
    int getVerticalScrollBarWidth() const noexcept { return verticalScrollBar.isVisible() ? scrollBarSize : 0; }

    // The mouse wheel over the time line. Each notch zooms by a step around x, or scrolls in time.
    void zoomByWheel (float x, float wheelDelta);
    void scrollByWheel (float wheelDelta);
    static double getWheelNotches (float wheelDelta);

    void updatePlayhead();
    void updateScrollBar(); // for the content's end as it is now (getContentRange()), and the view
    void updateGridControls();

    // The view scrolled or zoomed sideways by the user, as a scroll bar does it: following the playhead pauses (the playlist's
    // overview of the song does it too).
    void pauseFollowing();

    // What the editor shows, the whole of it, in miniature along its time bar's top, as FL Studio's playlist and piano roll show it
    // under their scroll bar there, and code editors' minimaps a file (the owner, 2026-11-06): each mark a clip or a note, from
    // beat to beat, across a share of its height, in its colour; the part in view a see-through thumb over them, which drags to
    // scroll the editor, either of its ends to zoom it; a press elsewhere brings that part into view, centred, and drags on from
    // there; the wheel scrolls. It takes the place of a scroll bar under the editor: the derived class shows it (getOverview()),
    // hides horizontalScrollBar, and calls overviewContentChanged() when what it gives changes.
    struct OverviewMark
    {
        double start = 0.0, end = 0.0;   // in beats, from the song's start
        float top = 0.0f, bottom = 1.0f; // its share of the overview's height, from the top
        juce::Colour colour;
        bool faint = false; // muted
    };

    virtual std::vector<OverviewMark> getOverviewMarks() const { return {}; }
    void overviewContentChanged();
    juce::Component& getOverview() noexcept;
    static constexpr int overviewHeight = 20;

    // A scroll bar over what it scrolls, thin and see-through, as FL Studio's are: its colours, again for another theme.
    static void makeSeeThrough (juce::ScrollBar&);

private:
    struct Playhead;
    struct UseListener;
    struct Overview;
    struct TimeWatch; // takes the tempo map and the loop as another project opens and as the song's changes tell of them

    CommandBridge& commands;
    const GridOwner gridOwner;
    ProjectContext& timelineContext;
    SongTempoMap tempoMap; // getTempoMap()
    std::unique_ptr<TimeWatch> timeWatch;
    juce::String dragReadout;
    TimelineView view;
    BeatPosition timeOrigin;
    GridSettings grid;
    Tool tool = Tool::smart;
    std::optional<Tool> toolBeforeKey; // while a tool's key is down: the tool to spring back to
    bool usedWhileKeyDown = false;     // and whether the mouse was pressed meanwhile
    std::optional<Tool> toolAfterDrag; // the key was let go during a drag: the tool to go back to when it ends
    bool mouseIsDown = false;
    bool holdsTimeline = false; // the mouse went down on a part that draws the time line, and is down still: the view stays put
    bool followPlayback = true, active = false, scrollContinuously = false;
    bool followPaused = false, playedWhenFollowed = false; // by a scroll while playing; and whether it played last time
    bool layingOutForScrollBar = false, scrollBarChangedMeanwhile = false;
    double contentEnd = 0.0;            // in beats, as the scroll bar knows it
    int contentSongVersion = -1;        // the song's version when it was asked (ProjectContext::getSongVersion())
    int contentAsks = 0;                // getContentAsks()
    int songVersionTold = -1;           // the song's version the editor was told of last (TimeWatch), or another project's
    std::optional<BeatRange> shownLoop; // the loop the ruler shows (none while playback doesn't loop), to repaint it on changes
    bool shownPunch = false;            // whether it shows the loop red, Record punching into it (RecordingModel.h)
    juce::Time lastAutoScrollTime;      // the drag's before (juce::MouseEvent::eventTime)
    double autoScrollRest = 0.0;        // the part of a pixel a drag past an edge has scrolled, which the view keeps till it is one
    double autoScrollRestY = 0.0;       // the same up and down, the rows' scrolling being by whole pixels too
    double wheelRest = 0.0;             // the same for the wheel (a trackpad's moves are parts of a notch)
    std::unique_ptr<Playhead> playhead;
    std::unique_ptr<juce::Component> overview; // an Overview (TimelineOverview.cpp), made as the derived class first asks for it
    std::vector<std::unique_ptr<TimelinePartWindow>> partWindows; // addTimelinePart()
    juce::VBlankAttachment playheadFrames;                        // showFrame() at each frame of the display, while a project shows
    std::unique_ptr<UseListener> useListener;
    std::optional<BeatPosition> frameBeat; // while playing, the beat heard at the frame shown last (showFrame())
    bool holdsPlayhead = false;            // scrolling continuously, the view moves under the playhead, which stays put
    double playheadX = 0.0;                // getPlayheadX()
    float subPixel = 0.0f;                 // getSubPixel()

    // Scrolls by hand on their way (scrollViewTo(), scrollRowsTo(), zoomViewTo()), which the next frame takes.
    std::optional<BeatPosition> scrollTarget; // a start the view can have: a whole step, within its limits
    bool scrollGlides = false;                // whether it goes there over a few frames
    std::optional<int> rowsTarget;
    std::optional<BeatRange> zoomTarget;
    bool framesComing = false;                       // isScrollingAtFrames()
    bool framesSaid = false;                         // by setScrollingAtFrames(), whatever the ticks find
    bool frameSinceTick = false;                     // a frame came since the editor's last tick
    double lastFrameSeconds = 0.0;                   // the frame before's time
    void placeView (BeatPosition, bool readContent); // setViewStart(), a scroll on its way kept; the content's end read again or not
    BeatPosition getWholeStart (BeatPosition) const; // the start a view has that is given this one: a whole step, within its limits
    void advanceScrolls (double seconds);            // a frame's share of them
    void finishScrolls();                            // all of them, at once
    void showViewInScrollBar();                      // the view, for the content's end as the scroll bar knows it
    FrameLog frameLog;
    void setSubPixel (float);                                          // moves the time line's parts left by it, in their windows
    TimelinePartWindow* findPartWindow (const juce::Component&) const; // the window a part added shows through
    bool isInTimelinePart (const juce::Component*) const;              // a part added, or inside one
    int viewStep = 1;                                                  // getViewStep()
    void updateViewStep();                                             // for the display's scale now

    // Follow's look and tooltip: lit while the view follows the playhead; in the attention colour while a scroll has paused it as
    // the song plays, a click following again, as Ableton Live's Follow turns orange while paused; plain while it is off. Only
    // a change repaints it.
    void updateFollowButton();
    int shownFollow = -1;

    // How the editor was zoomed before each Zoom to Selection and Zoom to Fit, the latest last, for Zoom Back; forgotten when
    // another project opens.
    struct ZoomState
    {
        double pixelsPerBeat = 0.0;
        BeatPosition start;
    };

    std::vector<ZoomState> zoomHistory;
    void rememberZoom();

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
