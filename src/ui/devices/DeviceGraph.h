// SPDX-License-Identifier: AGPL-3.0-or-later
// What devices' displays share (docs/design.md, section 9): a graph's axes (frequency, level) and grid, curves, a spectrum
// of what a device plays, the last seconds of a level, and the gestures their handles make: a drag or a turn of the wheel,
// each one undo step.
#pragma once

#include "devices/core/SampleTap.h"
#include "devices/core/Spectrum.h"
#include "model/devices/ParameterHandle.h"
#include "ui/components/WheelBurst.h"
#include "ui/theme/DesignTokens.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class TypedField; // ui/components/TypedField.h: the field a value is typed in
} // namespace phazite::ui

namespace phazite::ui::graph
{
// Frequencies across an area, on a log scale: 20 Hz to 20 kHz unless given others.
struct FrequencyAxis
{
    juce::Rectangle<float> area;
    double low = 20.0, high = 20000.0;

    float xFor (double frequency) const;
    double frequencyAt (float x) const;
};

// Levels up an area, in decibels.
struct LevelAxis
{
    juce::Rectangle<float> area;
    float low = -60.0f, high = 0.0f;

    float yFor (float decibels) const;
    float levelAt (float y) const;
};

// A graph's background, rounded as a shape a device's editor paints in its look (getShapeCorner()); and its grid: a
// line at 100 Hz, 1 kHz and 10 kHz (and the ones between, fainter), and one every step decibels, 0 brighter. A level
// grid's lines from its bottom to its top, its ends too, and their numbers, painted over what the graph fills
// (a history's: LevelHistoryView); or a frequency graph's (paintLevelLines()), at its levels (getLevelSteps() at
// getLevelLineStep()), whose numbers placeAxisLabels() places:
// without 0 where the graph draws that over its spectra (paintZeroLine()), the level its response is measured from.
void paintBackground (juce::Graphics&, const Palette&, Look, juce::Rectangle<float> area);
void paintFrequencyGrid (juce::Graphics&, const Palette&, const FrequencyAxis&);
void paintLevelGrid (juce::Graphics&, const Palette&, const LevelAxis&, float step);
void paintLevelNumbers (juce::Graphics&, const Palette&, const LevelAxis&, float step);
void paintLevelLines (juce::Graphics&, const Palette&, const LevelAxis&, float step, bool withZero = true);
void paintZeroLine (juce::Graphics&, const Palette&, const LevelAxis&);

// A curve across an area, y for each x, every step pixels.
juce::Path makeCurve (juce::Rectangle<float> area, const std::function<float (float x)>& yAt, float step = 1.5f);

// A graph's label, such as a number of its grid or an axis's name, in the box it is drawn in (in the graph's coordinates).
struct PlacedText
{
    juce::String text;
    juce::Rectangle<float> box;
};

// The band of a filter's graph above where Sample & Hold folds back what comes in (devices::dsp::getFoldFrequency()), from
// the fold to the graph's right edge (empty for no fold, 0, or one past the axis's top); a filter's curve stops at its edge.
// And that band painted as what it is rather than as a level that passes: washed and hatched faintly in the response's
// colour, its lines slanting back toward the fold, its edge marked, and "Folds back" along its foot (getFoldWordsBox()).
juce::Rectangle<float> getFoldBand (const FrequencyAxis&, double fold);
void paintFoldBand (juce::Graphics&, const Palette&, const FrequencyAxis&, double fold, juce::Colour tint,
                    const std::vector<PlacedText>& labels);

// Where "Folds back" stands in that band: at its right end, on the row over the frequencies' numbers, away from the levels'
// numbers up the graph's left; none where the band doesn't hold the words, or where they would meet one of the graph's
// labels.
std::optional<juce::Rectangle<float>> getFoldWordsBox (const FrequencyAxis&, double fold, const std::vector<PlacedText>& labels);

// Where a filter graph's handle sits: on its curve at the cutoff (x), as high as the curve is there (curveY), as FabFilter's
// and Vital's filter displays place theirs and the EQ's band dots sit on its curve, so that it rises with the peak as the
// Resonance grows; kept inside the area, its whole dot of that radius, where the curve leaves it (a notch's null, a peak off
// the top).
juce::Point<float> placeOnCurve (juce::Rectangle<float> area, float x, float curveY, float radius);

// A filter type's response as a small curve in a box, by its number among the filter modes (devices::dsp::FilterMode: low-pass,
// high-pass, band-pass, notch, comb +, comb -, vowel, phaser, sample and hold), the one picture of each wherever a device picks
// its filter's type of those (the Filter's response, the synths' Filter parts, a drum pad's three): a choice's picture
// (ChoiceButtons::Picture, PictureList).
juce::Path makeFilterTypePicture (int type, juce::Rectangle<float> box);

// A short text in a corner of a graph, such as what the pointer is over ("1.2 kHz  +3.0 dB").
void paintReadout (juce::Graphics&, const Palette&, juce::Rectangle<float> area, const juce::String&, juce::Justification);

// Two readouts along a graph's top, at its left and its right: the right one only where both fit, so that on a graph narrowed to
// its least they never overlap.
void paintReadouts (juce::Graphics&, const Palette&, juce::Rectangle<float> area, const juce::String& left, const juce::String& right);

// How a label that runs past its area's right or bottom edge moves back inside: across and up, or across alone, for a
// number that names the line it stands by (an axis's), which moved up would stand by another.
enum class MoveBack
{
    acrossAndUp,
    acrossOnly
};

// Adds a label, its box as wide as its text in the font given, where the box lies inside the area and a gap (Space::xs) clear
// of the labels placed before it; false where it gives way. A box that runs past the area's right or bottom edge moves back
// inside first, as near its place as it fits, as the last argument lets it. A graph places what matters most first (an
// axis's name before its numbers), so that where it is narrow the numbers give way rather than meet one another or run past
// its edge.
bool placeLabel (std::vector<PlacedText>&, const juce::Font&, const juce::String& text, juce::Point<float> topLeft,
                 juce::Rectangle<float> within, MoveBack = MoveBack::acrossAndUp);

// The labels, each in its box in the small text and the muted colour, on the graph's ground (paintBackground()): what a graph
// fills (a spectrum, the wash under a dynamics curve, a history of levels) may be any of its colours, on which a muted number
// read at 1.8:1 where a word needs 4.5:1. So a graph paints its fills, then its numbers, then its curves and handles; a history
// its numbers last, as its lines run through every level.
void paintLabels (juce::Graphics&, const Palette&, const std::vector<PlacedText>&);

// The row along a frequency axis's bottom its numbers are drawn in (placeAxisLabels()), which what a graph draws along its
// bottom keeps clear of (the phaser's sweep's reach, Sample & Hold's words, the Vocoder's columns and the marks of where
// each band listens).
juce::Rectangle<float> getFrequencyNumbersRow (const FrequencyAxis&);

// The row along an area's top a readout is drawn in (paintReadout()), which a graph's numbers keep clear of wherever the
// graph draws one: it shows under the pointer.
juce::Rectangle<float> getReadoutRow (juce::Rectangle<float> area);

// The levels a frequency graph's grid draws a line at and numbers, every step decibels from its bottom up: those inside its
// level axis (its ends are its edges, as 20 Hz and 20 kHz are), and 0 wherever it is in it (the top of the Vocoder's lights).
std::vector<float> getLevelSteps (const LevelAxis&, float step);

// The step a frequency graph's level lines and their numbers go at, from the step it asks for (paintLevelLines() and
// placeAxisLabels() both take it from here, so that its lines and numbers agree): that step where a level's number fits between
// its line and the one above (its height, its gap from its line, the most it rises over the frequencies' row, and the line
// above's pixel); otherwise every second step (0 and the multiples of twice the step), or every fourth where that doesn't fit
// either, and so on. A line through a number would read as that line's.
float getLevelLineStep (const LevelAxis&, float step);

// The numbers along the axes of a graph whose x is frequency in hertz and whose y is a level in decibels, and their units
// (docs/design/devices.md, "A graph of frequency against level numbers both its axes"), each in its box, in the small text,
// placed one after another where each is clear of those before it and inside the area given (placeLabel()), the graph's
// under what it draws along its top:
//   - the frequencies of the 1-2-5 series inside the axis, bare as the EQ writes them (50, 100, 200, 500, 1k, 2k, 5k, 10k),
//     each right of its line along the bottom (getFrequencyNumbersRow()); "Hz" once at that row's right end, past 10k, which
//     moves back inside, left of it, rather than give way;
//   - the levels at the steps (getLevelSteps() at getLevelLineStep(); 6 dB on the EQ, 12 elsewhere, every second where a
//     number doesn't fit between two lines), each just above its line at the left edge,
//     clear of the frequencies' row, a gain with its plus ("+12") and 0 bare, on its line or nowhere (MoveBack::acrossOnly),
//     rising at most its gap from the line to clear that row; "dB" once, after the top one on its row ("+12 dB"), so that
//     the column's top takes no row of its own from the numbers on a short graph;
//   - in this order: "Hz" with the first of the frequencies that fits, taken back where none does; then 0; then the decades
//     100, 1k and 10k; then the levels, the multiples of twice the lines' step first (the EQ's ±12, everyone else's ±24), each
//     nearer 0 before those further; then "dB" (nowhere without a level's number, so that no unit stands alone); then 50,
//     500 and 5k; then 200 and 2k.
// One scale on a graph: a response's levels where it draws one over a spectrum, whose own levels it numbers nowhere.
std::vector<PlacedText> placeAxisLabels (const FrequencyAxis&, const LevelAxis&, float step, juce::Rectangle<float> within);

// What a graph whose x is frequency and whose y a level numbers (placeAxisLabels()), kept by the graph: placed again where they
// could move, at its size and with another look's fonts (its resized() and lookAndFeelChanged() place them), never at a paint;
// painted over its fills (paintLabels()), under its curves, handles and readouts. For the tests: its labels, each in its box in
// its own coordinates, the band along its top that its readouts and its controls there take (its readout's row, its types, its
// slopes), which they stay under, and the level axis they number with the step its lines and numbers go at.
class AxisLabels
{
public:
    virtual ~AxisLabels() = default;

    const std::vector<PlacedText>& getAxisLabels() const noexcept { return axisLabels; }
    juce::Rectangle<float> getTakenTop() const noexcept { return takenTop; }
    const LevelAxis& getNumberedLevels() const noexcept { return numberedLevels; }
    float getNumberedStep() const noexcept { return numberedStep; } // where its level lines and numbers go (getLevelLineStep())

    // Whether a label paints beside a box shown over the graph for a while (a readout under the pointer, none for empty): not
    // where it meets it, within the gap labels keep from one another (Space::xs). It gives way while the box shows, and paints
    // again when it goes, without being placed again.
    static bool paintsBeside (const PlacedText&, juce::Rectangle<float> shownOver);

protected:
    // In the area its axes lie in, under the band along its top it takes (none for empty).
    void placeAxisLabels (const FrequencyAxis&, const LevelAxis&, float step, juce::Rectangle<float> area, juce::Rectangle<float> taken);

    // Every label, or those that paint beside a box shown over the graph (paintsBeside()).
    void paintAxisLabels (juce::Graphics&, const Palette&, juce::Rectangle<float> shownOver = {}) const;

private:
    std::vector<PlacedText> axisLabels;
    juce::Rectangle<float> takenTop;
    LevelAxis numberedLevels;
    float numberedStep = 0.0f;
};

// "1.2 kHz", "350 Hz"; "+3.0 dB", "-12 dB".
juce::String formatFrequency (double hertz);
juce::String formatDecibels (float decibels);

// A parameter's value as its control shows it, with its unit ("20%", "400 ms", "1/8").
juce::String describeValue (const ParameterHandle&, float value);

//==============================================================================
// The spectrum of a device's sound (devices/core/Spectrum.h), as an analyzer shows it: a filled area and a line, each
// level tilted up 4.5 dB an octave around 1 kHz, as analyzers show music, so that a mix looks about flat; each pixel the
// loudest of the frequencies it spans, and each level falling 40 dB a second, as Pro-Q's and SPAN's do by default, so that
// a clap flashes up and falls away within a beat or two.
//
// One trace for both channels, as Pro-Q's and Ableton's Spectrum's (L+R) are, but each channel analyzed apart and each level
// the louder of the two (known bug 120): a sound in the middle reads as a sum's average does, at its level, and a sound panned
// hard reads at its level too, where an average read it 6 dB low, and one out of phase between the channels shows, where an
// average cancelled it to nothing. Or a trace of one way through the sound alone, as an EQ that plays a band on it shows its
// curve's: the middle, (L + R) / 2, the side, (L - R) / 2, the left or the right, each analyzed from the same samples (a
// tap gives both channels; the middle and the side are worked out from them as they are pulled), and only while asked for.
//
// Every analyzer's levels go from -90 dB at the bottom to +6 dB at the top (getLevels()): a sound can be over full scale
// inside a chain.
class SpectrumTrace
{
public:
    SpectrumTrace();

    // What a trace can show: the louder of the two channels, the middle, the side, the left or the right.
    enum class Channels
    {
        louder,
        middle,
        side,
        left,
        right
    };

    void setSampleRate (double);

    // The ways it analyzes, besides the louder of the two channels (which the left's and the right's give): asked for, the
    // middle's and the side's start from silence; no longer asked for, they stop (made the first time, on the message thread).
    void analyze (bool middleAndSide);

    // Takes the newest samples (each channel apart), analyzing them as they come; call at each refresh, then update(), which
    // shows them and returns whether the trace moved.
    void pull (devices::StereoTap&);
    void pull (devices::SampleTap&);
    bool update();

    // Afresh: what it has analyzed goes, every level at the floor (a display shown again: DisplayTicker::Display::shownAgain()).
    void clear();

    void paint (juce::Graphics&, const FrequencyAxis&, const LevelAxis&, juce::Colour fill, juce::Colour line,
                Channels = Channels::louder) const;
    float getLevelAt (double frequency, Channels = Channels::louder) const;         // tilted, in decibels
    float getLevelOver (double from, double to, Channels = Channels::louder) const; // the loudest between two, tilted at their middle

    static constexpr float tiltPerOctave = 4.5f;
    static constexpr float fallPerSecond = 40.0f; // decibels

    // Every analyzer's levels up an area.
    static constexpr float lowest = -90.0f, highest = 6.0f;
    static LevelAxis getLevels (juce::Rectangle<float> area) { return { area, lowest, highest }; }

private:
    devices::Spectrum left, right;
    std::unique_ptr<devices::Spectrum> middle, side; // while asked for
    bool middleAndSideShown = false;
    double sampleRate = 48000.0;
    std::vector<float> lefts, rights, ways;

    void add (int numPulled);
    float getRawLevelOver (double from, double to, Channels) const;
};

//==============================================================================
// The last readings of a value, for a display that scrolls: one a reading that comes at an even rate (Age's pitch), or one a
// refresh with the moment it was taken, each the loudest of what came since the one before (a delay's peaks), so that what it
// shows is where it was in time, however late a refresh came.
class LevelHistory
{
public:
    explicit LevelHistory (int length, float initialValue);

    void push (float);
    void push (float, double milliseconds); // by juce::Time::getMillisecondCounterHiRes()
    int size() const noexcept { return (int) values.size(); }
    float get (int index) const noexcept;      // from the oldest (0) to the newest (size() - 1)
    double getTime (int index) const noexcept; // when it was pushed, the same way; 0 for none

    // The reading that covers a moment: the oldest taken at it or after (each covers the time since the one before); -1 for
    // a moment before them all or after the newest.
    int findAt (double milliseconds) const noexcept;

    // Afresh: every reading this value, none with a time (a display shown again).
    void clear (float value);

    // Its values, oldest first, after the numbers there: what a display draws from (DrawnNumbers, DisplayTicker.h).
    void appendTo (std::vector<float>& numbers) const;

    // Across an area, the oldest at the left: a line through the values, or the area under it down to the bottom.
    juce::Path makeLine (juce::Rectangle<float> area, const std::function<float (float value)>& yFor) const;
    juce::Path makeArea (juce::Rectangle<float> area, const std::function<float (float value)>& yFor, float baseY) const;

private:
    std::vector<float> values;
    std::vector<double> times;
    int next = 0;
};

//==============================================================================
// A handle of a graph, as the graph declares it (HandleDrag::makeHandles), in a list made again as the graph's values or size
// change, never as the pointer moves:
//   - What it is to the graph: its id, the graph's own number for it, which stays the same as the list is made again (an EQ
//     band's dot); several handles may share one, lit as one (the reverb's decay, at its end and anywhere in the tail).
//   - What it moves: the parameters a drag of it moves (the first names the undo step), the one the wheel turns over it (none
//     for nothing), more its menu and readout show, after those (an EQ band's threshold beside its Dynamic), more a
//     double-click puts back with those it moves (an EQ band's Q with its frequency and gain), and the graph's own items for
//     its menu, after the parameters' sections (an EQ band's types). A handle that is a thing rather than its parameters'
//     values (a sampler's slice, a breakpoint's point) moves none and keeps no double-click: its graph takes those itself.
//   - Where the pointer takes it (findAt()): its shape, at its place: a point (as near as its distance from the pointer), a
//     line straight up and down at its place across or straight across at its place up (as near as the pointer is to it
//     across or up), or an area, edges and all, between its ranges across and up (as near as can be, inside it; by default all
//     of the graph); only within reach, and only inside within, where it is given (as juce::Rectangle::contains() has it, its
//     right and bottom edges out). Of the handles within reach of a place, the one of the highest rank, then the nearest, then
//     the later in the list. For where a value is typed in (HandleDrag::typeValue()), its place, which a line takes along it
//     to where the pointer is, and which fieldAtPointer leaves to the pointer.
//   - What the pointer says over it: its cursor; about, the graph's description while the pointer is over it, where the graph
//     describes its handles (HandleDrag::describeElsewhere()); a tooltip of its own, which takes the place of the grammar's
//     (HandleDrag::getTooltip()). Both are words made when they are shown, not as the list is made, which formats nothing.
struct Handle
{
    enum class Shape
    {
        point,
        verticalLine,
        horizontalLine,
        area
    };

    static constexpr juce::Range<float> everywhere { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max() };

    int id = 0;
    std::vector<ParameterHandle*> parameters {};
    ParameterHandle* wheel = nullptr;
    Shape shape = Shape::point;
    juce::Point<float> at {};
    juce::Range<float> across = everywhere, up = everywhere; // an area's
    float reach = std::numeric_limits<float>::max();
    std::optional<juce::Rectangle<float>> within {};
    int rank = 0;
    bool fieldAtPointer = false;
    juce::MouseCursor::StandardCursorType cursor = juce::MouseCursor::NormalCursor;
    std::function<juce::String()> about {}, tooltip {};
    bool revertsOnDoubleClick = true;
    std::vector<ParameterHandle*> alsoShown {}, alsoReverted {};
    std::function<void (juce::PopupMenu&)> addItems {};

    // How near a place is to it, or none where the pointer there can't take it (out of its reach, its area or within).
    std::optional<float> getDistance (juce::Point<float>) const;
};

// The handle a pointer at a place takes, by its place in a list of them (-1 for none): of those within reach, the one of the
// highest rank, then the nearest, then the later in the list.
int findHandleIn (const std::vector<Handle>&, juce::Point<float>);

// Just past a value, upward or downward: an area's edge for a place that must be past it, not on it ("x > edge").
float justAfter (float);
float justBefore (float);

// What a handle moves, by name and value as its knob writes it, from the values set by hand: "Cutoff 1.2 kHz  Resonance 40%";
// the words its names begin with alike said once ("Band 4  Frequency 800 Hz  Gain +3.0 dB").
juce::String describe (const std::vector<ParameterHandle*>&);

// How far a drag moves a handle for each pixel the pointer goes, and a notch of the wheel turns it: a fifth as far while Shift
// is held, as on a knob (fineDragFactor).
float getFineFactor (const juce::ModifierKeys&);

//==============================================================================
// A drag of a graph's handles, which every graph's drag goes through, so that each takes a handle the same way (known bugs
// 116, 117 and 140), and the grammar every graph's handles keep, as a knob does (docs/design/devices.md, "A graph's gestures"):
//   - A drag moves a handle as far as the pointer goes, a fifth as far while Shift is held (getMoved()); a double-click puts
//     back the defaults of what it moves (revert()); a right-click shows the menu of each parameter it moves (getMenu()),
//     whose Type a Value... opens the field a knob has, over the handle (typeValue()); the wheel over it turns what it says,
//     and elsewhere goes on to what is around the graph (passWheelOn()); and while it is under the pointer or dragged, its
//     values show in the graph's corner (getReadout()) and the pointer's tooltip says what it does (getTooltip()).
//   - A graph declares its handles (makeHandles), and the drag finds the one at a place (findAt()), keeps which is under the
//     pointer and which is dragged, lighting one (getLit()) and repainting the graph as that changes, sets the pointer's cursor
//     and, where the graph asks, its description for the handle under it. It hears the graph's mouse after the graph, for the
//     double-click, the right-click and the pointer's place; the graph takes its presses and drags, takes the handle pressed
//     (take()), and draws its handles, the lit one lit. What is under the pointer is found as the pointer moves (not while a
//     button is held), at a press, as the drag ends, and as the graph's values change under a still pointer; a paint only
//     asks which handle is lit, finding and making nothing.
//   - A press takes the handles it moves (take()), each from its value set by hand (ParameterHandle::getBaseValue()), not from
//     the value it plays with its modulation, which the graph draws. It begins their gesture, as a knob's press does, so that
//     a handle held still while the song plays grabs its parameter in Touch and Latch; but it changes no value, and a gesture
//     that changed nothing leaves no undo step and no unsaved change.
//   - The drag moves each from there by as far as the pointer has gone since the press (moveAlong()), so that a handle taken
//     at its edge doesn't jump to the pointer, as Ableton Live's and FabFilter's handles don't; an axis the pointer hasn't
//     moved along keeps its value exactly, and a value is written only when it changes (a tremor under a pixel writes
//     nothing). The drag is one undo step, named after the first handle taken, which the others join; the mouse going up
//     keeps it (end()).
//   - Escape in the middle takes back all it did, leaving nothing to redo, as in Ableton Live and most DAWs (and as
//     ParameterHandle::cancelGesture() does for a knob), and the drag does nothing more until the mouse goes up. It hears
//     Escape through a key listener on the graph's window, from the press until the mouse goes up, so that a graph is no
//     stop for the keyboard's focus; and a click on one leaves the keys where they were (setMouseClickGrabsKeyboardFocus()).
//   - The graph's wheels (WheelGesture) are its too: a press ends a turn of the wheel that is still one undo step, so that
//     the drag is a step of its own (it ends every one: WheelBurst::endAll()), and the wheel turns nothing while a drag is
//     taken.
// The handles are the graph's, and must outlive the drag (make it a member declared after them).
class WheelGesture;

class HandleDrag : private juce::KeyListener,
                   private juce::MouseListener,
                   private juce::ComponentListener
{
public:
    explicit HandleDrag (juce::Component& graph);
    ~HandleDrag() override;

    // A press takes a declared handle's parameters, which it lights until the drag ends; or these (none, for a drag that changes
    // the song only as it ends, which Escape still takes back), lighting the handle with this id where one is given.
    void take (const Handle&);
    void take (std::vector<ParameterHandle*>, std::optional<int> handleID = std::nullopt);
    bool isTaken() const noexcept { return taken; } // from take() until end() or Escape
    float getStart (size_t handle) const;           // its value set by hand as the press took it

    // How far the pointer has gone since the press, for the handles to move by: a fifth as far while Shift is held, which may be
    // pressed or let go in the middle without a jump. In the graph's coordinates, from the graph's own drags.
    juce::Point<float> getMoved (const juce::MouseEvent&);

    // A value for a handle taken, kept to its range; nothing is written when it is the value the handle has.
    void set (size_t handle, float value);

    // A handle moved from its value set by hand at the press, along one of the graph's axes: from where that value is
    // (placeOf, in the graph's pixels), as far as the pointer has moved along it, and back to a value (valueAt); moved by
    // nothing, it keeps its value as the press took it, exactly.
    void moveAlong (size_t handle, float moved, const std::function<float (float value)>& placeOf,
                    const std::function<float (float place)>& valueAt);

    void end();    // the mouse went up: keeps what the drag did
    bool cancel(); // Escape: takes it back; whether there was a drag to take back

    // After Escape took the drag back, for the graph to show the values from before (and forget what it was dragging); and after
    // a double-click or a value typed set a handle's values, for the graph to show them.
    std::function<void()> onCancelled;

    // The graph's handles, as it declares them now: made again after handlesChanged(), which the graph calls as its values that
    // place them change (and the graph's size changing calls itself), when the pointer is next over the graph, or at once
    // where it is over it now; never as the pointer moves, and never while the pointer is elsewhere. Unset, the graph finds and
    // lights what it shows itself, and takes its double-clicks, right-clicks and wheel itself.
    std::function<std::vector<Handle>()> makeHandles;
    void handlesChanged();

    // For a graph whose values can change without its hearing of it (a parameter's value read as it plays): whether what
    // places its handles, or what they say, differs from what they were made with. Asked as the pointer moves over the graph,
    // at a press and where the handles are asked for (never in a paint); it compares a few numbers and allocates nothing.
    std::function<bool()> handlesMoved;

    // The pointer's cursor over the graph where no handle is.
    juce::MouseCursor::StandardCursorType cursorElsewhere = juce::MouseCursor::NormalCursor;

    // The handle a press at a place in the graph's coordinates takes, or none there (empty space): until the handles are made
    // again. And a copy of it, its place where a value is typed in (a line's along it at the pointer, or the pointer's).
    const Handle* findAt (juce::Point<float>) const;
    std::optional<Handle> getHandleAt (juce::Point<float>) const;

    // The handle under the pointer and the one dragged, by their ids; and the one lit: the one dragged, or else the one under
    // the pointer. For a paint: they find and make nothing, and with the pointer elsewhere and no drag, none is lit.
    std::optional<int> getHovered() const;
    std::optional<int> getDragged() const noexcept { return dragged; }
    std::optional<int> getLit() const;
    bool isLit (int handleID) const { return getLit() == handleID; }

    // The graph's description says what the handle under the pointer does (its about), and elsewhere these words.
    void describeElsewhere (const juce::String&);

    // A double-click on a handle: the defaults of the parameters it moves, exactly, as one undo step named as its drag's is.
    void revert (const std::vector<ParameterHandle*>&);

    // A right-click on a handle: a section for each parameter it moves, as a knob's menu has (makeParameterMenu(), Type a
    // Value... opening the field over the handle), then the graph's own items. Empty where there is no handle.
    juce::PopupMenu getMenu (const Handle&);
    juce::PopupMenu getMenuAt (juce::Point<float>);

    // The field a knob opens to type a value in, over a place in the graph: what is typed, read in the parameter's units, is set
    // as one undo step. The field while it is open, else nullptr.
    void typeValue (ParameterHandle&, juce::Point<float> at);
    juce::TextEditor* getValueField() const noexcept;

    // The wheel where the graph turns nothing: to what is around it, as a component without a wheel of its own passes it on (a
    // view that scrolls).
    void passWheelOn (const juce::MouseEvent&, const juce::MouseWheelDetails&);

    // What the handle dragged, or else the one under the pointer (while a button is held without a drag, the one it is over
    // now), moves, by name and value (describe()), for the graph's corner; empty over empty space. And the pointer's tooltip
    // over the handle lit: what it moves and how, and what the wheel turns there ("Wheel: Drive"), or its own tooltip; empty
    // elsewhere, where the graph's description says what it is.
    juce::String getReadout() const;
    juce::String getTooltip() const;

    // The drag of a graph, for the tests, which right-click, read and turn its handles through it.
    static HandleDrag* findOf (const juce::Component& graph);

private:
    friend class WheelGesture;

    juce::Component& graph;
    juce::Component::SafePointer<juce::Component> window; // whose keys it hears while a drag is taken
    std::vector<ParameterHandle*> handles;
    std::vector<float> starts;
    bool taken = false;
    bool movedFromPress = false;                 // getMoved() has heard the drag since the press
    juce::Point<float> lastPosition, movedSoFar; // where the pointer was last, and how far the handles have gone
    std::optional<juce::Point<float>> pointer;   // over the graph, where; none while it is elsewhere
    std::unique_ptr<TypedField> valueField;      // Type a Value...'s, while it is open and until a message after it closed

    bool held = false; // a button is down over the graph, from the press until it goes up

    // The declared handles, made again where stale; the one under the pointer, lit, by its place among them; the one the
    // readout names (the one lit, or while a button is held without a drag, the one under the pointer now); and the one
    // dragged, by its id.
    mutable std::vector<Handle> declared;
    mutable bool stale = true;
    mutable int hovered = -1, named = -1;
    std::optional<int> dragged;
    std::optional<juce::String> elsewhere; // describeElsewhere()'s

    void listen (bool shouldListen);
    void letGo(); // forgets the handles, and stops listening
    void changed();
    const std::vector<Handle>& getHandles() const; // made again where stale or moved (handlesMoved)
    const Handle* findByID (int) const;
    const Handle* getLitHandle() const;
    std::optional<int> getID (int index) const;

    // The handle under the pointer, by its place: its cursor and words, the graph repainted where it isn't the one that was.
    // From a mouse event, a key or a change of the values, never from a paint.
    void hover (int index) const;
    void pointAt (std::optional<juce::Point<float>>); // the pointer moved: what is under it found, lit and said
    void findUnderPointer() const;                    // the same, where the pointer is
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;

    void mouseEnter (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void componentMovedOrResized (juce::Component&, bool wasMoved, bool wasResized) override; // resized: handles made again

    JUCE_DECLARE_NON_COPYABLE (HandleDrag)
};

//==============================================================================
// The wheel turning a parameter, such as an EQ band's Q, as one undo step for a burst of it (WheelBurst: until it rests for a
// moment, a press, or the pointer leaving the graph). The handle turned is the caller's, and must outlive this (make it a
// member declared after the handles). A turn starts from the value set by hand (ParameterHandle::getBaseValue()), as a drag
// does. It is its graph's, whose drag (HandleDrag, declared before it) ends it as a press takes a handle, and while a drag
// is taken it turns nothing.
class WheelGesture
{
public:
    explicit WheelGesture (HandleDrag& graphsDrag);

    // Whether a notch over a handle the wheel turns is the graph's to turn (WheelLatch: a turn of the wheel begun on it, not
    // one scrolling the view it slid under); where it isn't, it has gone on to what is around the graph.
    bool takes (const juce::MouseEvent&, const juce::MouseWheelDetails&);
    void turn (ParameterHandle&, float newValue);
    void end() { burst.end(); }

    // Whether the wheel is turning its handle now: from a burst's first notch until it ends (rests, a press, the pointer gone),
    // for the graph's readout to name what it turns while it turns it.
    bool isTurning() const noexcept { return burst.isOpen(); }

private:
    HandleDrag& drag;
    ParameterHandle* turning = nullptr;
    WheelBurst burst; // after what it ends

    JUCE_DECLARE_NON_COPYABLE (WheelGesture)
};
} // namespace phazite::ui::graph
