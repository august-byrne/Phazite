// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's parts, for its own .cpp files: PianoRoll.cpp is the view and what it shows, PianoRollRows.cpp
// lays out the rows, PianoRollCommands.cpp holds the transforms, the settings' menus and the commands, PianoRollNotes.cpp
// is the note grid and PianoRollNoteTools.cpp what the mouse does in it (its drags in PianoRollDrags.*), PianoRollLanes.cpp
// the keys, the velocity lane and the transform bar, and PianoRollControlLane.cpp the controller lane and its chooser.
#pragma once

#include "PianoRoll.h"
#include "ui/components/Controls.h"
#include "ui/components/WheelLatch.h"
#include "ui/timeline/TimelineGesture.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>
#include <map>

namespace phazite::ui
{
// The colors the notes of these clips are drawn in: each clip's, its track's.
std::map<ClipID, TrackColourKey> getNoteColours (const ProjectContext&, const std::vector<NoteData>&);

// The ground of the note grid's rows: those in the key (in drum mode, every other row) the panel's own (the surface), the
// others a step off it, the editor's canvas (the background). The lane under the notes and its column under the keys paint
// on the canvas, the ground of a row out of the key, so that the lane reads as the grid's time line, apart from the panel's
// plate round the editor.
juce::Colour getRowGround (const Palette&, bool inKey);

// The ink of a mark in a track's colour in the lane under the notes (a velocity's stem and ball, a controller's steps, dots and
// stems, a program change's line), on that colour's clip wash over the lane's ground: the colour itself in the dark modes; in
// the light ones deepened until it reads 3:1 there, as a capsule's edge is (ui::getTrackMarkInk(), ui/theme/Materials.h).
juce::Colour getLaneMarkInk (const Palette&, juce::Colour hue);

// Where a clip shown is, as the note grid and the lane under it show it: a wash in its track's colour, a line at each end.
void paintClipPlace (juce::Graphics&, const juce::Component& on, const TimelineView&, BeatRange, TrackColourKey, juce::Rectangle<int> area);

//==============================================================================
// Down the left: the piano keys, which play their note while held and select its notes, as in Live and Logic Pro, or
// in drum mode the drums' names, which can be dragged into another order or hidden.
struct PianoRoll::Keys : public juce::Component
{
    explicit Keys (PianoRoll&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    PianoRoll& roll;
    int playingPitch = -1;                // the key held down
    int pressedPitch = -1;                // where the press began: a drag selects the notes of the pitches between
    bool addsToSelection = false;         // Ctrl or Shift was held: to the notes selected before
    std::vector<NoteRef> selectionBefore; // with it
    int draggedRow = -1;                  // drum mode: the row being moved
    int dropRow = -1;                     // and where it would go

    void selectPitches (int from, int to); // the shown notes of these pitches and those between
};

//==============================================================================
// The rows of notes. The hint bar shows what the mouse does where it is.
struct PianoRoll::NoteGrid : public juce::Component
{
    explicit NoteGrid (PianoRoll&);
    ~NoteGrid() override;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    struct Gesture;
    enum class Zone
    {
        body,
        start, // the left edge
        end    // the right edge
    };

    PianoRoll& roll;
    std::unique_ptr<Gesture> gesture; // from mouse down to mouse up
    juce::Rectangle<int> rubberBand;  // the Select and Zoom tools' rectangle

    // The other tracks' notes in view, with their colours, as they were painted last: read again once the song, the view,
    // the clips shown or the ghosts' switch changed (PianoRoll::DrawnNotes says why).
    struct DrawnGhosts
    {
        std::vector<NoteData> notes;
        std::map<ClipID, TrackColourKey> colours;
        int songVersion = 0;
        BeatRange range;
        std::vector<ClipID> clips;
        TrackID track; // shown without clips
        bool shown = true;
    };

    std::optional<DrawnGhosts> drawnGhosts;

    std::optional<NoteData> getNoteAt (juce::Point<float>) const;
    std::optional<NoteData> getNoteToEditAt (juce::Point<float>) const; // that, or a short note whose edge is just beside it
    Zone getZone (const NoteData&, juce::Point<float>) const;
    ClipID getGhostClipAt (juce::Point<float>);            // of the ghosts painted
    std::vector<NoteData> getGhostNotes (BeatRange) const; // in a part of the song, as they are now
    const DrawnGhosts& getDrawnGhosts();                   // as they are now, for painting, and for finding one

    void paintRows (juce::Graphics&, juce::Rectangle<int> area);
    void paintChordTones (juce::Graphics&, juce::Rectangle<int> area); // the chord lane's chords' notes, in their rows
    void paintNotes (juce::Graphics&);
    void press (const juce::MouseEvent&);         // the tool's press: what it does at once, and the drag it makes
    void clickNote (NoteRef, juce::ModifierKeys); // a click on a note that waited for the mouse to go up
    void addNoteAt (const juce::MouseEvent&);     // or a chord, with a chord stamp chosen
    void beginPaint (const juce::MouseEvent&);
    void showMenu();                      // the notes' menu, at the pointer (Shift+right-click)
    void addMenuItems (juce::PopupMenu&); // what it holds, which the tab row's More menu shows too (TimelineEditor::getToolRow())
    void updateHint (juce::Point<float>);
    void cancelGesture(); // when the tool changes mid-drag: what it did stays

    // While the mouse is down; Escape takes back what it did, and the selection is as it was before.
    bool isDragging() const noexcept { return gesture != nullptr; }
    void cancelDrag();
};

//==============================================================================
// What the mouse is doing in the grid, from the moment it goes down until it goes up: what the press found, and the drag it
// makes, each kind a class (PianoRollDrags.h). Pressed on a note, a click that waited for the mouse to go up selects it.
struct PianoRoll::NoteGrid::Gesture : public TimelineGesture
{
    struct GridDrag; // what the kinds share
    struct NoteDrag; // what moving and resizing notes share
    struct MoveNotes;
    struct ResizeNotes;
    struct SelectNotes;
    struct PaintNotes;
    struct EraseOrMuteNotes;
    struct ZoomToRange;
    struct PanView;

    // The drag a press that is a click until the mouse moves far enough makes: what the tool, and the note the press found,
    // say; with the notes here selected as the mouse went down, and where the shown clips ended then, before the press added
    // anything (a note the click adds past a clip's end grows the clip, which a drag that brings it back takes back too).
    std::unique_ptr<TimelineDrag> makeCandidate (NoteGrid&, std::vector<NoteRef> selectionBefore, ClipEnds clipEndsAtPress) const;

    NoteRef note {};        // the note the mouse went down on, if any, or the one its click added
    Zone zone = Zone::body; // and where on it
};

//==============================================================================
// Under the notes: each note's velocity as a bar. Dragging across the lane sets the velocities of the notes under the
// mouse, of the selected ones if any are there; a drag from a selected note's bar moves every selected note's velocity by
// as much, as Logic Pro's Velocity tool does; a right drag draws a straight ramp, as in FL Studio; and the wheel raises
// or lowers those under the pointer, a burst of it one undo step (VelocityWheel), and elsewhere scrolls.
struct PianoRoll::VelocityLane : public juce::Component,
                                 private juce::Timer
{
    explicit VelocityLane (PianoRoll&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override; // ends the wheel's burst
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void timerCallback() override; // the wheel has rested: its burst ends

    // What a drag does, from mouse down to mouse up, each one undo step (PianoRollDrags.h).
    struct DrawVelocities;  // sets the velocities under the mouse
    struct ShiftVelocities; // moves every selected note's by as much
    struct RampVelocities;  // a straight line, with the right button

    PianoRoll& roll;
    std::unique_ptr<TimelineGesture> gesture;         // a drag, with its undo step, from mouse down to mouse up
    double wheelRest = 0.0;                           // the part of a notch the wheel has turned by and not yet changed velocities for
    VelocityWheel wheel { roll.context };             // the wheel's burst, one undo step
    WheelLatch::Hearing hearing;                      // a turn of the wheel begun elsewhere goes on past the stems
    static constexpr int wheelRestMilliseconds = 500; // as long as the wheel rests before its burst ends

    bool isDragging() const noexcept { return gesture != nullptr; }
    void cancelDrag(); // Escape: as it was before the mouse went down
    void endDrag();    // another project opened: what it did stays, in the song it did it in
    void endBurst();   // the wheel's: what it changed is one step

    int velocityAt (float y) const;
    std::vector<NoteRef> getNotesAt (float x) const; // whose bars the pointer is on: the selected ones, if it is on any
};

//==============================================================================
// The chooser of what the lane under the notes shows (PianoRoll::getLaneMenu()), with its chevron: a list to pick from, as every
// list is drawn (paintListField()), the lane's name at its size, cut short with an ellipsis where the room is short and whole in
// its tooltip, its arrow at its right, and before the arrow, clear of it, a mark while the clips shown hold values the lane
// doesn't show, which its tooltip names (nothing plays unseen).
struct PianoRoll::LaneButton : public juce::TextButton
{
    LaneButton();
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    int getIdealWidth() const; // its name whole, its mark while it shows, and its arrow

    bool marked = false;
    static constexpr int arrowInset = Space::s; // its arrow's middle from its right edge (paintListField())

private:
    // In its bounds: its mark's place, at the right of where a list's name goes (getListFieldNameArea()), and its name's, the
    // rest of that, less a gap, while the mark shows.
    juce::Rectangle<float> getMarkArea (juce::Rectangle<float> bounds) const;
    juce::Rectangle<float> getNameArea (juce::Rectangle<float> bounds) const;
};

//==============================================================================
// In the velocity lane's place while a controller's lane is chosen (PianoRoll::showLane()): its values as MIDI has them,
// steps that each hold until the next, a stepped line with what is under it filled in the clip's colour (the pitch bend's
// from its middle, up and down), a dot at each value's start where they are far enough apart to see; a program change as a
// line with its number, and a note's pressure as a stem for each value, as the velocities show (they overlap). Where no
// clip shown plays, it shows what the note grid shows there, and nothing is drawn.
//
// The mouse, as in the velocity lane, whatever the tool but the Delete tool: a drag draws, the values across what the
// pointer passed replaced by those under it as it passed, one at each step of the grid with Snap on, else one at each pixel
// (with Alt too), a click one value; a right drag draws a straight ramp, shown as it goes and put in place of what is between
// its ends as the button comes up; and the Delete tool's drag deletes the values it passes over. Each a step of its own,
// "Draw Sustain Pedal" or "Delete Sustain Pedal", which Escape takes back. A value goes into the clip shown that plays where
// it is (the first shown, where two do), and its aliases. The wheel scrolls.
struct PianoRoll::ControlLaneView : public juce::Component
{
    explicit ControlLaneView (PianoRoll&);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    // What a drag does, from mouse down to mouse up (PianoRollControlLane.cpp).
    struct ValuesDrag; // what drawing and deleting share: the lane it began in, and its values then
    struct DrawValues;
    struct RampValues;  // with the right button
    struct EraseValues; // the Delete tool
    struct DrawNothing; // a note's pressure, which can't be drawn yet

    // What it draws, read again once the song (ProjectContext::getSongVersion()), the clips shown or the lane changed, not at
    // each paint (PianoRoll::DrawnNotes says why): the lane's values, clip by clip, each clip's in time order, and the clips.
    struct Drawn
    {
        struct Clip
        {
            ClipID id;
            BeatRange range;
            TrackColourKey colour;
            size_t first = 0, end = 0; // its values' place among the points
        };

        std::vector<ControlPoint> points;
        std::vector<Clip> clips;
        int songVersion = 0;
        std::vector<ClipID> shown;
        ControlLane lane;
    };

    PianoRoll& roll;
    std::optional<Drawn> drawn;

    std::unique_ptr<TimelineGesture> gesture; // a drag, with its undo step, from mouse down to mouse up
    int songVersionHeard = -1;                // the song's version as the piano roll last heard it change

    const Drawn& getDrawn();
    bool isDragging() const noexcept { return gesture != nullptr; }
    void cancelDrag(); // Escape: as it was before the mouse went down
    void endDrag();    // another project opened: what it did stays, in the song it did it in

    // A change of the song heard (PianoRoll::clipsChanged()), at its version: whether the lane repaints all of itself for it,
    // or a draw's steps made every change since the last one heard and repainted the columns they changed themselves.
    bool needsRepaintFor (int songVersion);

    // A change of the song heard that alters nothing it draws (PianoRoll::keepWhatWasRead()): what it read holds at the version
    // now by the editors' one rule for it (KeptSong::keepIfReadSince()).
    void keepDrawn (int heardBefore, int songVersion) noexcept
    {
        songVersionHeard = songVersion;

        if (drawn.has_value())
            KeptSong::keepIfReadSince (drawn->songVersion, heardBefore, songVersion);
    }

    // The rows its values span, from the highest to none: from the first under the line that sizes the lane, which takes the
    // pointer over its top rows (PianoRoll.cpp: velocityEdgeHeight), so that a click there gives the highest, to two above its
    // foot.
    static constexpr float topRow = 3.0f, footRows = 2.0f;

    // The lane's value at a height in it: the lane's rest (the bend's middle) wherever the rest is within the pixel row, so
    // that a bend can be drawn back to none at any height; and the row the rest is drawn on.
    int valueAt (float y) const;
    float yOf (int value) const;
    int getRestRow() const;
    ClipID getClipAt (BeatPosition); // the clip shown that plays there, the first of two
    BeatRange getCell (BeatPosition, juce::ModifierKeys) const;

    // The parts of a range where each clip shown is the first that plays: what it draws there.
    std::vector<std::pair<ClipID, BeatRange>> getClipParts (BeatRange);

    juce::String describeAt (const juce::MouseEvent&); // the hint: "Sustain Pedal 127 at 3.2.1: drag to draw..."
    void paintValues (juce::Graphics&, const Drawn&, const Drawn::Clip&, juce::Rectangle<int> area);
};

//==============================================================================
// The settings of the transform being previewed, with Apply and Cancel.
struct PianoRoll::TransformBar : public juce::Component
{
    explicit TransformBar (PianoRoll&);

    void show (const Transform&); // sets the controls from the transform
    void paint (juce::Graphics&) override;
    void resized() override;

    PianoRoll& roll;
    juce::Label title, info;
    ValueSlider first, second;
    juce::ToggleButton option;
    juce::TextButton applyButton, cancelButton;

    void controlsChanged(); // puts the controls' values into the transform
};
} // namespace phazite::ui
