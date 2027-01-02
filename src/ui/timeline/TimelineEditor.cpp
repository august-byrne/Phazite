// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineEditor.h"
#include "SongPlaceText.h"
#include "TimelineGesture.h"
#include "player/transport/PlaybackModel.h"
#include "player/transport/RecordingModel.h"
#include "song/transport/TempoModel.h"
#include "song/transport/TransportModel.h"
#include "ui/components/Controls.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/song-commands.h>
#include <PhaziteText/ui-timeline.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::timeline;
namespace categories = ::phazite::text::song::commands::categories;

namespace
{
    constexpr double zoomPerNotch = 1.25;
    constexpr double zoomStep = 1.5;               // for the zoom commands
    constexpr double zoomToSelectionMargin = 0.05; // the room either side of what Zoom to Selection shows, a part of its length

    constexpr int placeWidth = 64; // the room a ruler's label for a beat or a sixteenth has ("5.2.3"), as wide as any is

    // How far a place is from the song's start, as a length: the time origin's, which the grid and the ruler count from.
    BeatDuration fromSongStart (BeatPosition position)
    {
        return position - BeatPosition();
    }

    juce::StringArray getToolSynonyms (Tool tool)
    {
        auto synonyms = phazite::splitSynonyms (words::commands::tool::every::synonyms);

        switch (tool)
        {
            case Tool::draw:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::draw::synonyms));
                break;
            case Tool::paint:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::paint::synonyms));
                break;
            case Tool::slice:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::slice::synonyms));
                break;
            case Tool::slip:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::slip::synonyms));
                break;
            case Tool::mute:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::mute::synonyms));
                break;
            case Tool::erase:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::deleteCommand::synonyms));
                break;
            case Tool::select:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::select::synonyms));
                break;
            case Tool::zoom:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::zoom::synonyms));
                break;
            case Tool::smart:
            default:
                synonyms.addArray (phazite::splitSynonyms (words::commands::tool::smart::synonyms));
                break;
        }

        return synonyms;
    }

    Icon getToolIcon (Tool tool)
    {
        switch (tool)
        {
            case Tool::draw:
                return Icon::draw;
            case Tool::paint:
                return Icon::paint;
            case Tool::slice:
                return Icon::slice;
            case Tool::slip:
                return Icon::slip;
            case Tool::mute:
                return Icon::mute;
            case Tool::erase:
                return Icon::erase;
            case Tool::select:
                return Icon::select;
            case Tool::zoom:
                return Icon::zoom;
            case Tool::smart:
            default:
                return Icon::smartTool;
        }
    }

    // How much a tool's button is needed in an editor's row, where the row is too narrow for them all (ToolRow.h): the Smart
    // Tool most, then the tools with no other way to them; the Select Tool least, as Ctrl+drag selects. The one in use, which
    // the Zoom Tool's is whenever it shows (isShownInRow()), stays longest (ToolRow::Item::isInUse).
    int getToolPriority (Tool tool)
    {
        switch (tool)
        {
            case Tool::smart:
                return 100;
            case Tool::draw:
                return 70;
            case Tool::slice:
                return 65;
            case Tool::paint:
                return 60;
            case Tool::erase:
                return 55;
            case Tool::mute:
                return 50;
            case Tool::slip:
                return 45;
            case Tool::select:
            case Tool::zoom:
            default:
                return 30;
        }
    }

    // The row's other controls: Snap and the grid are needed most after the Smart Tool, and Follow after them.
    constexpr int snapPriority = 90, gridPriority = 90, followPriority = 80;

    // Made once, not at each move of the mouse.
    const juce::String rulerHint (words::timelineEditor::ruler::description);
    const juce::String startHint (words::timelineEditor::ruler::start);

    bool isNear (BeatPosition a, BeatPosition b)
    {
        return std::abs ((a - b).inBeats()) < 1.0e-6;
    }

    // The loop as a press on the ruler takes it: the one playing, or the range set aside while looping is off.
    std::optional<BeatRange> getLoopToTake (const ProjectContext& context)
    {
        const auto loop = getLoop (context);
        return loop.has_value() ? loop : getLoopSetAside (context);
    }

    // The playhead's marker in a box: square at the top, its corners rounded, its sides turning in to the point at the middle of
    // the box's foot.
    juce::Path makePlayheadMarker (juce::Rectangle<float> box)
    {
        const auto left = box.getX(), top = box.getY(), right = box.getRight();
        const auto body = top + PlayheadTint::body, corner = PlayheadTint::corner;
        juce::Path marker;
        marker.startNewSubPath (left, body);
        marker.lineTo (left, top + corner);
        marker.quadraticTo (left, top, left + corner, top);
        marker.lineTo (right - corner, top);
        marker.quadraticTo (right, top, right, top + corner);
        marker.lineTo (right, body);
        marker.lineTo (box.getCentreX(), box.getBottom());
        marker.closeSubPath();
        return marker;
    }
} // namespace

//==============================================================================
// The ruler's drags (TimelineGesture.h). Below the loop's lane, the playhead, from the press: snapping to the grid (Alt places
// it freely), the song silent while it is held, paused where it was if it played, and playing on from where the playhead is
// let go. While a take records, the press alone takes the playhead there: each move ends the take where it is and starts
// another (phazite::movePlayhead()), which a drag would do at every line of the grid it crosses.
struct TimelineRuler::MovePlayhead : public TimelineDrag
{
    explicit MovePlayhead (TimelineEditor& e)
        : editor (e),
          playheadAtPress (e.getPlayheadBeat()),
          playStartAtPress (getPlayStart (e.getContext())),
          pausedForDrag (pausePlayback (e.getContext()))
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        if (! isRecording (editor.getContext()))
            place (e);

        return true;
    }

    void place (const juce::MouseEvent& e) // the press, and each move
    {
        editor.movePlayheadTo (editor.snap (editor.getView().xToBeat (std::max (0.0f, e.position.x)), e.mods));
    }

    // The song plays on from where the playhead is let go, if the press paused it.
    void finish (const juce::MouseEvent&) override
    {
        if (std::exchange (pausedForDrag, false))
            resumePlayback (editor.getContext());
    }

    // The playhead where it was, playing on from there if it played; then where Stop goes back to, which moving the playhead
    // moved too (while it played, the place it started from, not where it was). While a take records, the press alone moved
    // the playhead, ending the take there: taken back, it would end the next one too.
    void cancel() override
    {
        if (isRecording (editor.getContext()))
            return;

        editor.movePlayheadTo (playheadAtPress);

        if (std::exchange (pausedForDrag, false))
            resumePlayback (editor.getContext());

        setPlayStart (editor.getContext(), playStartAtPress);
    }

    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return isRecording (editor.getContext()) ? std::nullopt : std::optional (TimelineEditor::ScrollDirections::sideways);
    }

    TimelineEditor& editor;
    const BeatPosition playheadAtPress, playStartAtPress; // where the playhead was, and where Stop went back to, for Escape
    bool pausedForDrag;                                   // whether the press paused playback, to play on at its end
};

// A time signature's flag: its change goes to the bar line nearest the pointer, of the bars as they are without it
// (getTimeSignatureMove()). Shown as it goes, and made as the mouse goes up: made at once, it would move the bar lines under
// the pointer.
struct TimelineRuler::MoveTimeSignature : public TimelineDrag
{
    MoveTimeSignature (TimelineRuler& r, const TimeSignatureChange& dragged)
        : ruler (r),
          change (dragged)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        const auto& timelineEditor = ruler.editor;
        target = getTimeSignatureMove (timelineEditor.getContext(), change.beat,
                                       timelineEditor.getView().xToBeat (std::max (0.0f, e.position.x)));
        ruler.repaint();
        return target.has_value(); // none once it is gone, which something else took away meanwhile
    }

    void finish (const juce::MouseEvent&) override
    {
        if (target.has_value())
            moveTimeSignatureChange (ruler.editor.getContext(), change.beat, *target);
    }

    // By the bar it would start, counted as the ruler counts, with the change there (in place of one that is).
    juce::String describe() const override
    {
        if (! target.has_value())
            return {};

        auto changes = ruler.editor.getKeptSong().getTempoMap().getBars().getTimeSignatures();
        std::erase_if (changes, [this] (const TimeSignatureChange& each) { return isNear (each.beat, change.beat); });
        const auto after = std::find_if (changes.begin(), changes.end(), [this] (const TimeSignatureChange& each)
                                         { return each.beat > *target && ! isNear (each.beat, *target); });
        changes.insert (after, { *target, change.signature });
        const auto origin = ruler.editor.getTimeOrigin();
        const auto bar = Bars (changes).startingAt (origin).getBarAt (BeatPosition() + (*target - origin));
        return describeTimeSignatureFrom (change.signature, std::max (0, bar) + 1);
    }

    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    TimelineRuler& ruler;
    const TimeSignatureChange change;
    std::optional<BeatPosition> target; // where it would go
};

// What the loop's drags share: the loop's ends at the press, and the beat where the press was, snapped. Not an undo step, as a
// loop never is; Escape puts it back (TimelineEditor::keyPressed()). A drag turns looping on. As it ends, a loop it made is
// played from its start (startAtLoop()), and so is one it moved whose start playback started at, which goes along; one it only
// made longer leaves that alone.
struct TimelineRuler::LoopDrag : public TimelineDrag
{
    LoopDrag (TimelineRuler& r, const juce::MouseEvent& e)
        : ruler (r),
          anchor (r.getBeatAt (e))
    {
        if (const auto loop = getLoopToTake (r.editor.getContext()))
        {
            startAtPress = loop->getStart().inBeats();
            endAtPress = loop->getEnd().inBeats();
            startGoesAlong = isNear (getPlayStart (r.editor.getContext()), loop->getStart());
        }
    }

    bool move (const juce::MouseEvent& e) override
    {
        auto& timelineEditor = ruler.editor;

        if (! timelineEditor.hasProject())
            return true;

        const auto [start, end] = getLoopTo (ruler.getBeatAt (e));

        // An empty range loops nothing.
        if (end > start)
        {
            loop ({ BeatPosition::fromBeats (start), BeatPosition::fromBeats (end) });
            looped = true;
        }

        timelineEditor.getKeptSong().readLoop();
        ruler.repaint();
        return true;
    }

    void finish (const juce::MouseEvent&) override
    {
        if (looped && startGoesAlong && startAtLoop (ruler.editor.getContext()))
            ruler.editor.showPlayheadPut();
    }

    juce::String describe() const override
    {
        const auto loop = looped ? getLoop (ruler.editor.getContext()) : std::nullopt;
        return loop.has_value()
                   ? juce::String (words::timelineEditor::readouts::loops (ruler.editor.describeRange (loop->getStart(), loop->getEnd())))
                   : juce::String();
    }

    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    // The loop's start and end with the pointer at a beat, snapped; and the range looped, once it is one.
    virtual std::pair<double, double> getLoopTo (double beat) const = 0;
    virtual void loop (BeatRange range) { loopRange (ruler.editor.getContext(), range); }

    TimelineRuler& ruler;
    const double anchor;
    double startAtPress = 0.0, endAtPress = 0.0; // the loop's, where there is one
    bool startGoesAlong = false;                 // where playback starts goes to the loop's start as the drag ends
    bool looped = false;                         // it has looped a range
};

// A loop from where the press was to the pointer; with Ctrl, the time drawn is the editor's to loop (timeDrawnOnRuler()).
struct TimelineRuler::MakeLoop : public LoopDrag
{
    MakeLoop (TimelineRuler& r, const juce::MouseEvent& e)
        : LoopDrag (r, e),
          withCtrl (e.mods.isCommandDown())
    {
        startGoesAlong = true;
    }

    void loop (BeatRange range) override
    {
        if (withCtrl)
            ruler.editor.timeDrawnOnRuler (range);
        else
            LoopDrag::loop (range);
    }

    const bool withCtrl;

    std::pair<double, double> getLoopTo (double beat) const override { return { std::min (anchor, beat), std::max (anchor, beat) }; }
};

struct TimelineRuler::MoveLoopStart : public LoopDrag
{
    using LoopDrag::LoopDrag;

    std::pair<double, double> getLoopTo (double beat) const override { return { std::min (beat, endAtPress), endAtPress }; }
};

struct TimelineRuler::MoveLoopEnd : public LoopDrag
{
    MoveLoopEnd (TimelineRuler& r, const juce::MouseEvent& e)
        : LoopDrag (r, e)
    {
        startGoesAlong = false; // its start stays, and so does the playhead, which may be paused elsewhere
    }

    std::pair<double, double> getLoopTo (double beat) const override { return { startAtPress, std::max (beat, startAtPress) }; }
};

// The whole loop, by whole steps of the grid from where it was, and not before the song's start.
struct TimelineRuler::MoveLoop : public LoopDrag
{
    using LoopDrag::LoopDrag;

    std::pair<double, double> getLoopTo (double beat) const override
    {
        const auto distance = std::max (beat - anchor, -startAtPress);
        return { startAtPress + distance, endAtPress + distance };
    }
};

//==============================================================================
TimelineRuler::TimelineRuler (TimelineEditor& e)
    : editor (e),
      numberFont (LookAndFeel::getNumberFont (TextSize::small))
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::timelineEditor::ruler::title);
    setDescription (rulerHint);
}

TimelineRuler::~TimelineRuler() = default;

//==============================================================================
juce::Rectangle<int> TimelineRuler::getStartMarker() const
{
    // The playhead's own box where it stands on a beat's column.
    if (! startShown.has_value())
        return {};

    return { editor.getView().beatToColumn (*startShown) - PlayheadTint::markerWidth / 2, getHeight() - PlayheadTint::markerHeight,
             PlayheadTint::markerWidth, PlayheadTint::markerHeight };
}

void TimelineRuler::setStartShown (std::optional<BeatPosition> start)
{
    if (start == startShown)
        return;

    repaint (getStartMarker());
    startShown = start;
    repaint (getStartMarker());
}

void TimelineRuler::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surfaceRaised);
    g.setColour (p.border);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);

    if (! editor.hasProject())
        return;

    paintLoop (g);

    // What it shows of the song as the editor keeps it (KeptSong.h): its bars, counted from the time origin, with their
    // numbers and the time signatures' flags where they have room (RulerBars.h). From a little before the area being drawn, so
    // that a number its edge cuts is drawn whole.
    constexpr int numberWidth = 48;
    const auto& view = editor.getView();
    const auto clip = g.getClipBounds();
    const auto origin = fromSongStart (editor.getTimeOrigin());
    const juce::Range<int> columns (clip.getX() - placeWidth, clip.getRight() + 1);
    const auto shownBars = layOutBars (columns);
    const auto& timelineGrid = editor.getTimelineGrid();
    const auto top = LoopTint::laneHeight, foot = getHeight() - 1;

    // Short ticks up from the foot for the other bars and the beats, where they are far enough apart, and nothing finer: the
    // grid under the ruler shows that. A numbered bar's tick comes with its number. A bar's and a beat's levels of the grid
    // (ui/theme/Materials.h: getGridInk()), on the ruler's ground.
    const auto barTick = p.textMuted.withAlpha (RulerTint::bar);
    const auto beatTick =
        getGridInk (getLook (*this), GridLineType::beat, p.surfaceRaised, barTick, p.textMuted.withAlpha (RulerTint::beat));

    timelineGrid.getTicks().forEach ({ view.xToBeat (clip.getX() - 1), view.xToBeat (clip.getRight() + 1) },
                                     [&] (BeatPosition beat, GridLineType type)
                                     {
                                         const auto isBar = type == GridLineType::bar;

                                         if (type == GridLineType::subdivision
                                             || (isBar && shownBars.isNumbered (timelineGrid.getBars().getBarAt (beat - origin))))
                                             return;

                                         const auto tick = isBar ? RulerTint::barTick : RulerTint::beatTick;
                                         g.setColour (isBar ? barTick : beatTick);
                                         g.fillRect (view.beatToColumn (beat), foot - tick, 1, tick);
                                     });

    // The numbered bars, each a tick from the loop's lane down to the foot with its number beside it.
    labelsPainted.clear();

    for (const auto& number : shownBars.getNumbers())
    {
        g.setColour (p.textMuted.withAlpha (RulerTint::numberTick));
        g.fillRect (number.column, top, 1, foot - top);

        if (! number.hasRoom)
            continue;

        auto& text = getBarNumber (number.bar);
        g.setColour (p.textMuted);
        text.draw (g, juce::Rectangle<float> (number.x, (float) top, (float) numberWidth, (float) (foot - top)),
                   juce::Justification::centredLeft, false);
        labelsPainted.push_back ({ text.getText(), number.x, number.pinned });
    }

    paintFlags (g, shownBars);

    // Where Stop goes back to, while the playhead is elsewhere: its marker, hollow, over the ticks.
    if (const auto marker = getStartMarker(); marker.intersects (clip))
    {
        const auto shape = makePlayheadMarker (marker.toFloat().reduced (PlayheadTint::hollow / 2.0f));
        g.setColour (p.surfaceRaised);
        g.fillPath (shape);
        g.setColour (p.focus);
        g.strokePath (shape, juce::PathStrokeType (PlayheadTint::hollow, juce::PathStrokeType::curved));
    }

    paintPlaceLabels (g, shownBars, columns, beatTick);

    // A long song scrolled through, or zoomed out of, keeps a few hundred at most: those it drew now.
    if (constexpr size_t mostKept = 256; barNumbers.size() > mostKept)
        std::erase_if (barNumbers, [&shownBars] (const auto& entry) { return ! shownBars.isNumbered (entry.first - 1); });
}

void TimelineRuler::paintLoop (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto& kept = editor.getKeptSong();
    const auto& view = editor.getView();

    // The loop's lane along the top, washed under the pointer, and the loop in it, over a wash of the part that loops, under
    // the ticks: song beats, not counted from the origin.
    if (laneHovered)
    {
        g.setColour (p.hover);
        g.fillRect (getLoopLane());
    }

    // A range's area in the ruler, its edges in the columns where the grid draws their beats (TimelineView::beatToColumn()),
    // near the ruler: zoomed in far, an edge out of view is so far that a float puts the one in view a few pixels off.
    const auto getAreaOf = [this, &view] (const BeatRange& range)
    {
        const auto nearRuler = [this] (int column) { return (float) juce::jlimit (-1, getWidth() + 1, column); };
        const auto start = nearRuler (view.beatToColumn (range.getStart())), end = nearRuler (view.beatToColumn (range.getEnd()));
        return juce::Rectangle<float> (start, 0.0f, end - start, (float) getHeight() - 1.0f);
    };

    if (const auto& loop = kept.getLoopShown(); loop.has_value() && ! loop->isEmpty())
    {
        // Red while Record punches into it, as Logic Pro's autopunch range is.
        const auto area = getAreaOf (*loop);
        const auto colour = kept.isPunchShown() ? p.danger : p.loop;
        g.setColour (colour.withAlpha (LoopTint::wash));
        g.fillRect (area);
        g.setColour (colour.withAlpha (LoopTint::bar));
        g.fillRect (area.withHeight ((float) LoopTint::laneHeight));
    }
    else if (const auto& aside = kept.getLoopSetAside(); aside.has_value() && ! aside->isEmpty())
    {
        // Looping is off: its outline alone, where a click loops it again.
        g.setColour (p.loop.withAlpha (LoopTint::bar));
        g.drawRect (getAreaOf (*aside).withHeight ((float) LoopTint::laneHeight), LoopTint::outline);
    }
}

void TimelineRuler::paintFlags (juce::Graphics& g, const RulerBars& shownBars)
{
    const auto& p = getPalette (*this);
    const auto top = (float) LoopTint::laneHeight, height = (float) getHeight() - 1.0f - top;
    const auto* moving =
        gesture != nullptr && ! gesture->isPending() ? dynamic_cast<const MoveTimeSignature*> (gesture->getDrag()) : nullptr;
    const auto isMoved = moving != nullptr && moving->target.has_value();

    for (const auto& flag : getFlagsOf (shownBars))
    {
        if (isMoved && isNear (flag.change.beat, moving->change.beat))
            continue; // where it would go, below

        if (flag.area.isEmpty())
        {
            // No room for it: a mark where it starts, over the bar's tick.
            g.setColour (p.textMuted);
            g.fillRect (juce::Rectangle<float> (flag.area.getX() - (float) RulerTint::numberGap, top, TimeSignatureTint::mark, height));
            continue;
        }

        const auto isHovered = hoveredFlag.has_value() && isNear (flag.change.beat, hoveredFlag->change.beat);
        paintFlag (g, flag.change.signature, flag.area,
                   p.textMuted.withAlpha (isHovered ? TimeSignatureTint::hoveredFill : TimeSignatureTint::fill));
    }

    // One being dragged, with a line where it would start, as a chord's or a section's drop has.
    if (isMoved)
    {
        const auto column = editor.getView().beatToColumn (*moving->target);
        const auto x = (float) (column + RulerTint::numberGap);
        g.setColour (p.accent);
        g.fillRect (juce::Rectangle<float> ((float) column - 1.0f, top, 3.0f, height + 1.0f));
        paintFlag (g, moving->change.signature, getFlagArea ({ x, x + getFlagWidth (moving->change.signature) }),
                   p.accent.withAlpha (TimeSignatureTint::hoveredFill));
    }
}

void TimelineRuler::paintFlag (juce::Graphics& g, TimeSignature signature, juce::Rectangle<float> area, juce::Colour fill)
{
    // Over the ticks it covers.
    const auto& p = getPalette (*this);
    g.setColour (p.surfaceRaised);
    g.fillRoundedRectangle (area, TimeSignatureTint::corner);
    g.setColour (fill);
    g.fillRoundedRectangle (area, TimeSignatureTint::corner);
    g.setColour (p.text);
    getFlagText (signature).draw (g, area, juce::Justification::centred, false);
}

void TimelineRuler::paintPlaceLabels (juce::Graphics& g, const RulerBars& shownBars, juce::Range<int> columns, juce::Colour tick)
{
    // Zoomed in, the beats' places ("5.2") in each bar whose beat is wide enough for its label, and then the sixteenths'
    // ("5.2.3"), each by a short tick, in the muted text colour; none under a flag or the number kept at the left, nor past the
    // end of a bar cut short. Decided bar by bar: a time signature that changes in view changes how wide its beats are.
    constexpr double longestBeat = 2.0; // a half note
    const auto& p = getPalette (*this);
    const auto& view = editor.getView();

    if (view.pixelsPerBeat * longestBeat < RulerTint::beatLabelSpacing)
        return;

    const auto& bars = editor.getTimelineGrid().getBars();
    const auto origin = fromSongStart (editor.getTimeOrigin());
    const auto columnOf = [&view, origin] (BeatPosition beat) { return view.beatToColumn (beat + origin); };
    const auto barAt = [&] (int column) { return std::max (0, bars.getBarAt (view.xToBeat (column) - origin)); };
    const auto firstBar = barAt (columns.getStart()), lastBar = barAt (columns.getEnd());
    const auto sixteenthsWide = view.pixelsPerBeat * sixteenthBeats >= RulerTint::sixteenthLabelSpacing;
    const auto top = LoopTint::laneHeight, foot = getHeight() - 1;

    for (auto bar = firstBar; bar <= lastBar; ++bar)
    {
        const auto barStart = bars.getBarStart (bar), nextBar = bars.getBarStart (bar + 1);
        const auto beatLength = bars.getBeatLength (barStart);

        if (view.pixelsPerBeat * beatLength.inBeats() < RulerTint::beatLabelSpacing)
            continue;

        const auto labelsSixteenths = sixteenthsWide && beatLength.inBeats() > sixteenthBeats;
        const auto step = labelsSixteenths ? BeatDuration::fromBeats (sixteenthBeats) : beatLength;
        const auto stepsPerBeat = std::max (1, (int) std::round (beatLength / step));
        const auto steps = (int) std::ceil ((nextBar - barStart) / step - 1.0e-6); // to where the bar ends, cut short or not

        for (int i = 1; i < steps; ++i)
        {
            const auto x = columnOf (barStart + step * (double) i);

            if (! columns.contains (x))
                continue;

            if (labelsSixteenths)
            {
                g.setColour (tick);
                g.fillRect (x, foot - RulerTint::beatTick, 1, RulerTint::beatTick);
            }

            auto& text = getPlaceLabel (bar, i / stepsPerBeat, labelsSixteenths ? i % stepsPerBeat : -1);
            const auto left = (float) (x + RulerTint::numberGap), right = left + text.getWidth();

            if (! shownBars.isClear ({ left, right }) || right > (float) columnOf (nextBar))
                continue;

            g.setColour (p.textMuted);
            text.draw (g, juce::Rectangle<float> (left, (float) top, (float) placeWidth, (float) (foot - top)),
                       juce::Justification::centredLeft, false);
            labelsPainted.push_back ({ text.getText(), left, false });
        }
    }

    if (constexpr size_t mostPlaces = 512; placeLabels.size() > mostPlaces)
        std::erase_if (placeLabels,
                       [firstBar, lastBar] (const auto& entry)
                       {
                           const auto placeBar = (int) (entry.first >> 16);
                           return placeBar < firstBar || placeBar > lastBar;
                       });
}

//==============================================================================
RulerBars TimelineRuler::layOutBars (juce::Range<int> columns) const
{
    return RulerBars ({ .bars = editor.getTimelineGrid().getBars(),
                        .origin = fromSongStart (editor.getTimeOrigin()),
                        .view = editor.getView(),
                        .shown = getShownTimeline (*this).getHorizontalRange(),
                        .columns = columns,
                        .hasFlags = editor.getKeptSong().getTempoMap().getBars().getTimeSignatures().size() > 1,
                        .getNumberWidth = [this] (int bar) { return getBarNumber (bar).getWidth(); },
                        .getFlagWidth = [this] (TimeSignature signature) { return getFlagWidth (signature); } });
}

float TimelineRuler::getFlagWidth (TimeSignature signature) const
{
    return std::ceil (getFlagText (signature).getWidth()) + 2.0f * TimeSignatureTint::padding;
}

juce::Rectangle<float> TimelineRuler::getFlagArea (juce::Range<float> x) const
{
    // In the middle under the loop's lane, over the foot's line.
    const auto top = (float) LoopTint::laneHeight, foot = (float) getHeight() - 1.0f;
    return { x.getStart(), std::round ((top + foot - TimeSignatureTint::height) / 2.0f), x.getLength(), TimeSignatureTint::height };
}

std::vector<TimelineRuler::Flag> TimelineRuler::getFlagsOf (const RulerBars& shownBars) const
{
    // The ruler's first is the song's in effect at its first bar (the piano roll's clip's start).
    const auto& song = editor.getKeptSong().getTempoMap().getBars();
    const auto origin = editor.getTimeOrigin();
    const auto first = song.findTimeSignatureAt (origin);
    std::vector<Flag> found;

    for (const auto& flag : shownBars.getFlags())
    {
        const auto& change = song.getTimeSignatures()[first + flag.index];
        found.push_back (
            { change, flag.bar, getFlagArea (flag.x), flag.pinned || (change.beat < origin && ! isNear (change.beat, origin)) });
    }

    return found;
}

std::vector<TimelineRuler::Flag> TimelineRuler::getFlags() const
{
    return editor.hasProject() ? getFlagsOf (layOutBars ({ 0, getWidth() })) : std::vector<Flag>();
}

std::optional<TimelineRuler::Flag> TimelineRuler::getFlagAt (juce::Point<float> position) const
{
    // As tall as the ruler is under the loop's lane, and a little wider than it is drawn.
    if (position.y < (float) LoopTint::laneHeight)
        return std::nullopt;

    for (const auto& flag : getFlags())
        if (const auto area = flag.area.expanded (TimeSignatureTint::room / 2.0f, 0.0f);
            ! flag.area.isEmpty() && position.x >= area.getX() && position.x < area.getRight())
            return flag;

    return std::nullopt;
}

bool TimelineRuler::canDrag (const Flag& flag)
{
    // The song's first stays at its start.
    return ! flag.startsEarlier && flag.change.beat > BeatPosition();
}

juce::String TimelineRuler::describeFlag (const Flag& flag) const
{
    namespace hints = words::timeSignatures::hints;
    const auto signature = formatTimeSignature (flag.change.signature);

    if (flag.startsEarlier)
        return hints::startsEarlier (signature, flag.bar + 1);

    if (! canDrag (flag))
        return hints::first (signature);

    // Of a bar the ruler shows: not of the one before a piano roll's first, which its menu has no number for either.
    const auto missing = flag.bar > 0 ? describeTimeMissingBefore (editor.getContext(), flag.change.beat) : juce::String();
    return missing.isEmpty() ? juce::String (hints::change (signature, flag.bar + 1))
                             : juce::String (hints::afterShortBar (signature, flag.bar + 1, missing));
}

juce::PopupMenu TimelineRuler::getFlagMenu (const Flag& flag)
{
    return makeTimeSignatureMenu (editor.getContext(), editor.getCommands(), flag.change.beat, flag.bar,
                                  typeTimeSignatureAt (flag.change.beat));
}

void TimelineRuler::showFlagMenu (const Flag& flag)
{
    // Hung from the flag, as a button's hangs from it.
    getFlagMenu (flag).showMenuAsync (
        juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (flag.area.toNearestInt())));
}

TypeTimeSignature TimelineRuler::typeTimeSignatureAt (BeatPosition place)
{
    return [safeThis = juce::Component::SafePointer<TimelineRuler> (this), place] (TimeSignature shown,
                                                                                   std::function<void (TimeSignature)> then)
    {
        if (safeThis == nullptr)
            return;

        // Over its flag, or beside the place, as a ruler's menu opened there.
        auto& ruler = *safeThis;
        const auto x = (float) (ruler.editor.getView().beatToColumn (place) + RulerTint::numberGap);
        auto area = ruler.getFlagArea ({ x, x });

        for (const auto& flag : ruler.getFlags())
            if (isNear (flag.change.beat, place) && ! flag.area.isEmpty())
                area = flag.area;

        ruler.timeSignatureField.open (area.toNearestInt(), shown, std::move (then));
    };
}

KeptText& TimelineRuler::getBarNumber (int bar) const
{
    auto found = barNumbers.find (bar + 1);

    if (found == barNumbers.end())
        found = barNumbers.try_emplace (bar + 1, numberFont, juce::String (bar + 1)).first;

    return found->second;
}

KeptText& TimelineRuler::getFlagText (TimeSignature signature) const
{
    const auto key = (signature.numerator << 8) | signature.denominator;
    auto found = flagTexts.find (key);

    if (found == flagTexts.end())
        found = flagTexts.try_emplace (key, numberFont, formatTimeSignature (signature)).first;

    return found->second;
}

KeptText& TimelineRuler::getPlaceLabel (int bar, int beat, int sixteenth)
{
    // By the place, so that a paint makes no text for a label it laid out before.
    const auto key = ((std::int64_t) bar << 16) | ((std::int64_t) beat << 8) | (std::int64_t) (sixteenth + 1);
    auto found = placeLabels.find (key);

    if (found == placeLabels.end())
        found =
            placeLabels.try_emplace (key, numberFont, sixteenth >= 0 ? formatBarPosition (bar, beat, sixteenth) : formatBarBeat (bar, beat))
                .first;

    return found->second;
}

juce::Rectangle<int> TimelineRuler::getLoopLane() const
{
    return getLocalBounds().removeFromTop (LoopTint::laneHeight);
}

double TimelineRuler::getBeatAt (const juce::MouseEvent& e) const
{
    return editor.snap (editor.getView().xToBeat (std::max (0.0f, e.position.x)), e.mods).inBeats();
}

TimelineRuler::Place TimelineRuler::getPlaceAt (const juce::MouseEvent& e) const
{
    // Ctrl+drag makes a loop anywhere, as FL Studio's does; in the lane, a press on the loop changes it.
    const auto inLane = getLoopLane().contains (e.getPosition());

    if (! editor.hasProject())
        return Place::belowLane;

    if (! inLane && ! e.mods.isCommandDown())
        return getFlagAt (e.position).has_value() ? Place::flag : Place::belowLane;

    const auto loop = getLoopToTake (editor.getContext());

    if (! loop.has_value() || ! inLane || e.mods.isCommandDown())
        return Place::newLoop;

    const auto& view = editor.getView();
    const auto startX = view.beatToX (loop->getStart()), endX = view.beatToX (loop->getEnd());
    const auto x = (double) e.position.x;

    if (std::abs (x - startX) <= LoopTint::edgeGrab)
        return Place::loopStart;

    if (std::abs (x - endX) <= LoopTint::edgeGrab)
        return Place::loopEnd;

    return x > startX && x < endX ? Place::loop : Place::newLoop;
}

void TimelineRuler::mouseMove (const juce::MouseEvent& e)
{
    // The loop's lane washed under the pointer, where a drag loops.
    if (const auto inLane = editor.hasProject() && getLoopLane().contains (e.getPosition()); inLane != laneHovered)
    {
        laneHovered = inLane;
        repaint (getLoopLane());
    }

    showHovered (e);

    switch (getPlaceAt (e))
    {
        case Place::flag:
            setMouseCursor (hoveredFlag.has_value() && canDrag (*hoveredFlag) ? juce::MouseCursor::DraggingHandCursor
                                                                              : juce::MouseCursor::PointingHandCursor);
            break;
        case Place::loopStart:
        case Place::loopEnd:
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            break;
        case Place::loop:
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            break;
        case Place::newLoop:
        case Place::belowLane:
            setMouseCursor (juce::MouseCursor::NormalCursor);
            break;
    }
}

void TimelineRuler::showHovered (const juce::MouseEvent& e)
{
    // A time signature's flag lit under the pointer, and what the hint bar says there: of the flag, of the hollow marker, or
    // else what the ruler does.
    const auto flag = editor.hasProject() ? getFlagAt (e.position) : std::nullopt;

    if (flag.has_value() != hoveredFlag.has_value() || (flag.has_value() && ! isNear (flag->change.beat, hoveredFlag->change.beat)))
        repaint();

    hoveredFlag = flag;
    setDescription (flag.has_value() ? describeFlag (*flag) : getStartMarker().contains (e.getPosition()) ? startHint : rulerHint);
}

void TimelineRuler::mouseExit (const juce::MouseEvent&)
{
    setDescription (rulerHint);

    if (hoveredFlag.has_value())
    {
        hoveredFlag.reset();
        repaint();
    }

    if (laneHovered)
    {
        laneHovered = false;
        repaint (getLoopLane());
    }
}

void TimelineRuler::mouseDown (const juce::MouseEvent& e)
{
    gesture = nullptr;
    pressedFlag = getPlaceAt (e) == Place::flag ? getFlagAt (e.position) : std::nullopt;

    if (e.mods.isPopupMenu())
    {
        if (pressedFlag.has_value())
            showFlagMenu (*pressedFlag);
        else
            editor.showRulerMenu (editor.getView().xToBeat (e.position.x));

        return;
    }

    beginDragAutoRepeat (TimelineEditor::autoRepeatInterval);
    gesture = std::make_unique<TimelineGesture>();

    if (e.mods.isCommandDown())
        gesture->selectionAtPress = SelectionAtPress::take (editor.getContext()); // which the time drawn may take the place of

    switch (getPlaceAt (e))
    {
        case Place::belowLane:
        {
            // A press below the loop's lane takes the playhead there, while a take records too, and a drag takes it along.
            auto playhead = std::make_unique<MovePlayhead> (editor);
            playhead->place (e);
            gesture->begin (std::move (playhead));
            return;
        }
        case Place::flag:
            if (canDrag (*pressedFlag))
                gesture->propose (std::make_unique<MoveTimeSignature> (*this, pressedFlag->change));

            return;
        case Place::newLoop:
            gesture->propose (std::make_unique<MakeLoop> (*this, e));
            return;
        case Place::loopStart:
            gesture->propose (std::make_unique<MoveLoopStart> (*this, e));
            return;
        case Place::loopEnd:
            gesture->propose (std::make_unique<MoveLoopEnd> (*this, e));
            return;
        case Place::loop:
            gesture->propose (std::make_unique<MoveLoop> (*this, e));
            return;
    }
}

void TimelineRuler::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || gesture == nullptr)
        return;

    // Past an edge of what shows of the ruler (its window, a pixel narrower), the time line scrolls along: from the press, a
    // loop's drag too.
    if (const auto* drag = gesture->getDrag())
        if (const auto directions = drag->getAutoScrollDirections())
            editor.autoScroll (e, getShownTimeline (*this).toNearestInt(), *directions,
                               [this] (const juce::MouseEvent* again)
                               {
                                   if (again != nullptr && gesture != nullptr)
                                   {
                                       gesture->move (*again);
                                       editor.setDragReadout (gesture->describe());
                                   }

                                   return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
                               });

    if (gesture->startIfFarEnough (e))
    {
        gesture->move (e);
        editor.setDragReadout (gesture->describe());
    }
}

void TimelineRuler::mouseUp (const juce::MouseEvent& e)
{
    // A click on a time signature's flag opens its menu, and one in the lane turns looping on or off, as Logic Pro's does; the
    // playhead let go, the song plays on from there if the press paused it.
    if (gesture != nullptr && gesture->isPending())
    {
        if (pressedFlag.has_value())
            showFlagMenu (*pressedFlag);
        else if (! e.mods.isCommandDown() && ! e.mods.isPopupMenu())
            toggleLoop (editor.getContext());
    }
    else if (gesture != nullptr)
    {
        gesture->finish (e);
    }

    gesture = nullptr;
    pressedFlag.reset();
    editor.setDragReadout ({});
    editor.getKeptSong().readTempoMap(); // a time signature it moved, shown at once
    editor.getKeptSong().readLoop();
    repaint();
}

bool TimelineRuler::cancelDrag()
{
    // Not dragged yet, a loop's press has changed nothing: the click that would turn looping on or off goes too.
    if (gesture == nullptr)
        return false;

    const auto cancelled = std::move (gesture);
    cancelled->cancel (editor.getContext());
    pressedFlag.reset();
    editor.setDragReadout ({});
    repaint();
    return true;
}

void TimelineRuler::showProject()
{
    gesture = nullptr;
    pressedFlag.reset();
    hoveredFlag.reset();
    timeSignatureField.close(); // what is typed in it was for the last one
}

void TimelineRuler::mouseDoubleClick (const juce::MouseEvent& e)
{
    // The whole song again: the clicks before it turned looping off and on.
    if (getLoopLane().contains (e.getPosition()))
        loopSong (editor.getContext());

    editor.getKeptSong().readLoop();
    repaint();
}

void TimelineRuler::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    editor.zoomAround (e.position.x, std::pow (zoomPerNotch, wheel.deltaY / wheelNotch));
}

//==============================================================================
// The playhead, in the focus colour so that it is easy to find: a marker at the foot of the ruler pointing down at where
// playback is, and a line from its point down over the time line (nothing above the marker). Clicks go through it to the
// ruler, which a drag along moves it. It sits on whole pixels, a pixel wider than its marker, and draws itself the part of a
// pixel further right that the playhead is (setOffset()), so that it glides rather than steps (docs/archive/performance-audit.md,
// section 16).
struct TimelineEditor::Playhead : public juce::Component
{
    Playhead()
    {
        setTitle (words::timelineEditor::titles::playhead);
        setInterceptsMouseClicks (false, false);
        setAlwaysOnTop (true);
    }

    // Fainter while it shows the notes being edited playing in a linked clip elsewhere, not the song's own position.
    void setLinked (bool shouldBeLinked)
    {
        if (linked != shouldBeLinked)
        {
            linked = shouldBeLinked;
            repaint();
        }
    }

    // How far right of its whole pixel it is drawn, from 0 to 1.
    void setOffset (float newOffset)
    {
        if (! juce::exactlyEqual (offset, newOffset))
        {
            offset = newOffset;
            repaint();
        }
    }

    bool linked = false;
    float offset = 0.0f;
    FrameLog* log = nullptr; // told when it is painted, as the frames' log times the paints

    void paint (juce::Graphics& g) override
    {
        const juce::Rectangle<float> marker (offset, 0.0f, (float) PlayheadTint::markerWidth, (float) PlayheadTint::markerHeight);
        const auto centre = marker.getCentreX(), tip = marker.getBottom();
        g.setColour (getPalette (*this).focus.withMultipliedAlpha (linked ? linkedPlayheadAlpha : 1.0f));
        g.fillPath (makePlayheadMarker (marker));

        // The line, from the point down.
        g.fillRect (juce::Rectangle<float> (centre - PlayheadTint::lineWidth / 2.0f, tip - 1.0f, PlayheadTint::lineWidth,
                                            (float) getHeight() - tip + 1.0f));

        if (log != nullptr)
            log->painted (juce::Time::getMillisecondCounterHiRes());
    }
};

// Hears every mouse press and release in the editor and its children, for onUsed and the tools that spring
// back. A listener of its own: the editor listening to itself would also get every other mouse event twice,
// the mouse wheel's included.
struct TimelineEditor::UseListener : public juce::MouseListener
{
    explicit UseListener (TimelineEditor& e)
        : editor (e)
    {
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        editor.toolChoice.mouseWentDown();
        editor.pressedOn = e.eventComponent;
        editor.loopAtPress = getLoopState (editor.timelineContext); // which no press changes before it is a drag or a click
        editor.holdsTimeline = editor.timelineParts.holds (e.eventComponent);

        if (editor.onUsed != nullptr)
            editor.onUsed();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        editor.holdsTimeline = false;
        editor.letGoOfHeldDrag();

        if (const auto back = editor.toolChoice.mouseWentUp())
            editor.setTool (*back);

        editor.mouseWasLetGo (e);
    }

    TimelineEditor& editor;
};

//==============================================================================
TimelineEditor::TimelineEditor (CommandBridge& bridge, ProjectContext& context, GridOwner owner)
    : snapButton (words::timelineEditor::titles::snap, Icon::magnet),
      gridButton (words::timelineEditor::titles::grid),
      followPlaybackButton (words::timelineEditor::titles::followPlayback, Icon::follow),
      commands (bridge),
      gridOwner (owner),
      timelineContext (context),
      playhead (std::make_unique<Playhead>()),
      useListener (std::make_unique<UseListener> (*this))
{
    // The editor itself takes the keys it is given (a view's key, or a panel hiding with the keys in it).
    setWantsKeyboardFocus (true);

    // The row's controls (getToolRow()), which its area shows in its tab row. Their commands act on the editor in use, which a
    // press in the row makes this one first (UseListener). A click leaves the keys where they were, so that Space still plays
    // rather than pressing the button again; Tab still reaches them.
    toolRow.setTitle (words::timelineEditor::titles::tools);
    setButtonIntent (snapButton, ButtonIntent::toggle);
    snapButton.setToggleable (true); // so that a screen reader says whether it is on
    snapButton.onClick = [this] { commands.invoke ("grid.snap"); };
    gridButton.onClick = [this] { showGridMenu(); };
    setButtonIntent (followPlaybackButton, ButtonIntent::toggle);
    followPlaybackButton.setToggleable (true);
    followPlaybackButton.onClick = [this]
    {
        // Paused by a scroll while the song plays: following again, from the playhead. Otherwise on or off.
        if (playheadFollow.isOn() && playheadFollow.isPaused() && isPlaying (timelineContext))
            centreOnPlayhead();
        else
            commands.invoke ("view.followPlayback");

        updateFollowButton();
    };

    toolRow.add ({ .control = &snapButton,
                   .getWidth = [] { return ToolRowTint::button; },
                   .addToMenu = [this] (juce::PopupMenu& menu) { addCommandItems (menu, commands, { "grid.snap" }); },
                   .priority = snapPriority });
    toolRow.add (
        { .control = &gridButton,
          .getWidth = [this] { return gridButton.getIdealWidth(); },
          .addToMenu = [this] (juce::PopupMenu& menu)
          { menu.addSubMenu (words::timelineEditor::grid::withStep (describeGridStep (getGridStep())), makeGridMenu(), hasProject()); },
          .priority = gridPriority,
          .gapBefore = ToolRowTint::gap });

    // The tools, one button each, those the editor uses; the commands set them, so the keys and the buttons agree.
    for (const auto toolToShow : allTools)
    {
        auto* button = toolButtons.add (new IconButton (toolToShow == Tool::smart
                                                            ? getToolName (toolToShow)
                                                            : juce::String (words::timelineEditor::toolTitle (getToolName (toolToShow))),
                                                        getToolIcon (toolToShow)));
        setButtonIntent (*button, ButtonIntent::pick);
        button->setRadioGroupId (1);
        button->setClickingTogglesState (true);
        button->setToggleState (toolToShow == toolChoice.get(), juce::dontSendNotification);
        button->onClick = [this, toolToShow] { commands.invoke (getToolCommandID (toolToShow)); };
        button->setComponentID (getToolCommandID (toolToShow)); // what lessons point at (Lessons::Step::target)
        toolRow.add (
            { .control = button,
              .getWidth = [] { return ToolRowTint::button; },
              .addToMenu = [this, toolToShow] (juce::PopupMenu& menu) { addCommandItem (menu, commands, getToolCommandID (toolToShow)); },
              .priority = getToolPriority (toolToShow),
              .gapBefore = toolToShow == allTools[0] ? ToolRowTint::groupGap : ToolRowTint::gap,
              .isWanted = [this, toolToShow] { return isShownInRow (toolToShow); },
              .isInUse = [this, toolToShow] { return getTool() == toolToShow; } });
    }

    // Follow.
    toolRow.add ({ .control = &followPlaybackButton,
                   .getWidth = [] { return ToolRowTint::button; },
                   .addToMenu = [this] (juce::PopupMenu& menu) { addCommandItems (menu, commands, { "view.followPlayback" }); },
                   .priority = followPriority,
                   .gapBefore = ToolRowTint::groupGap });

    for (auto* button : std::initializer_list<juce::Button*> { &snapButton, &gridButton, &followPlaybackButton })
        button->setMouseClickGrabsKeyboardFocus (false);

    for (auto* button : toolButtons)
        button->setMouseClickGrabsKeyboardFocus (false);

    for (auto* button : std::initializer_list<IconButton*> { &snapButton, &followPlaybackButton })
        button->setQuiet (true);

    for (auto* button : toolButtons)
        button->setQuiet (true);

    followPlaybackButton.setClickingTogglesState (false); // its state follows the editor's (updateFollowButton())

    // The vertical scroll bar hides while everything fits; the horizontal one always shows (the time line goes on).
    for (auto* scrollBar : { &horizontalScrollBar, &verticalScrollBar })
    {
        scrollBar->addListener (this);
        scrollBar->setAutoHide (scrollBar == &verticalScrollBar);
    }

    addTimelinePart (ruler);

    for (auto* c : std::initializer_list<juce::Component*> { &horizontalScrollBar, &verticalScrollBar, playhead.get() })
        addAndMakeVisible (c);

    verticalScrollBar.addComponentListener (this);

    snapButton.setEnabled (false); // until a project is open
    gridButton.setEnabled (false);
    followPlaybackButton.setEnabled (false);
    updateGridControls();
    updateFollowButton();
    addMouseListener (useListener.get(), true);
    toolRow.addMouseListener (useListener.get(), true); // a press in the row makes this the editor in use, as one in the editor
    playhead->log = &frameLog;
}

TimelineEditor::~TimelineEditor()
{
    toolRow.removeMouseListener (useListener.get());
    removeMouseListener (useListener.get());
    verticalScrollBar.removeComponentListener (this);
    horizontalScrollBar.removeListener (this);
    verticalScrollBar.removeListener (this);
}

void TimelineEditor::addTimelinePart (juce::Component& part)
{
    addAndMakeVisible (timelineParts.add (part));
}

void TimelineEditor::placeTimelinePart (juce::Component& part, juce::Rectangle<int> area)
{
    timelineParts.place (part, area);
}

void TimelineEditor::updateViewStep()
{
    // The screen's pixels for each of the editor's: the display's scale (on Windows, its monitor's), Phazite's own over it,
    // and any transform the editor is in.
    const auto* peer = getPeer();
    const auto scale = (peer != nullptr ? peer->getPlatformScaleFactor() : 1.0)
                       * (double) juce::Component::getApproximateScaleFactorForComponent (this)
                       * (double) juce::Desktop::getInstance().getGlobalScaleFactor();

    if (const auto step = EditorView::getWholeStep (scale); editorView.setStep (step))
        timelineParts.setOverhang (step);
}

void TimelineEditor::componentVisibilityChanged (juce::Component& component)
{
    if (&component != &verticalScrollBar)
        return;

    // The time line takes the scroll bar's room, or gives it back. Laying out sets the bar's range again, which can
    // show or hide it once more (it showed while the rows had no room yet, say): then it lays out again. Whether the
    // bar is needed doesn't depend on its own room, so this settles at once.
    if (layingOutForScrollBar)
    {
        scrollBarChangedMeanwhile = true;
        return;
    }

    const juce::ScopedValueSetter<bool> layingOut (layingOutForScrollBar, true);

    for (int pass = 0; pass < 3; ++pass)
    {
        scrollBarChangedMeanwhile = false;
        resized();

        if (! scrollBarChangedMeanwhile)
            break;
    }
}

void TimelineEditor::showProject()
{
    keptSong.readTempoMap(); // before what works out the grid, whichever is told of the project first
    const auto open = timelineContext.hasProject();
    editorView.reset();
    timelineGrid.setSettings (loadGridSettings (timelineContext, gridOwner));
    snapButton.setEnabled (open);
    gridButton.setEnabled (open);
    followPlaybackButton.setEnabled (open);

    playheadFollow.setFrameBeat (std::nullopt);
    playheadFollow.setHoldsPlayhead (false);
    frameLog = FrameLog();
    zoomHistory.clear();
    handScrolls.dropRowsAim(); // scrolls by hand on their way were the last project's
    handScrolls.dropZoomAim();
    letGoOfHeldDrag(); // and a drag held at an edge, the last project's
    ruler.showProject();
    updateGridControls();
    updateFollowButton();
    setViewStart ({});

    // At each frame of the display from now on (showFrame()), so that the playhead moves from the first frame after Play;
    // a frame does nothing while the song is stopped, and the window's own painting wakes the message thread at each one
    // anyway. A few times a second, the timer notices what changed elsewhere.
    playheadFrames =
        open ? juce::VBlankAttachment (this, [this] (double seconds) { showDisplayFrame (seconds); }) : juce::VBlankAttachment();

    if (open)
        startTimerHz (5);
    else
        stopTimer();

    keptSong.readLoop();
}

//==============================================================================
void TimelineEditor::setViewStart (BeatPosition start)
{
    // Put there: a scroll by hand on its way there or elsewhere is dropped.
    handScrolls.dropViewAim();
    placeView (start, true);
}

void TimelineEditor::placeView (BeatPosition start, bool readContent)
{
    // On a whole step, which only following the playhead continuously (followPlayhead()) and a scroll by hand that glides
    // (advanceScrolls()) move the time line's parts by a part of, after this; within what the view stays within, at a zoom
    // that fits its width now (a wider editor, another clip).
    updateViewStep();
    setSubPixel (0.0f);
    applyZoomLimits();
    editorView.setStart (keepInBounds (start));
    ruler.repaint();
    timelineChanged();
    updatePlayhead();
    keepGridButtonRight();

    // The scroll bar, for the content's end as it is now, unless the view moves at every frame (a scroll by hand on its way,
    // the playhead followed continuously): where the content ends is asked of the whole song (its clips, sections and
    // chords: 0.39 ms for House Groove, most of what a move of the view took, 2026-11-16), and the editor's tick asks it
    // a few times a second anyway (timerCallback()).
    if (readContent)
        updateScrollBar();
    else
        showViewInScrollBar();
}

//==============================================================================
void TimelineEditor::setScrollingAtFrames (bool atFrames)
{
    handScrolls.setAtFrames (atFrames);

    if (! atFrames)
    {
        finishScrolls();
        letGoOfHeldDrag(); // each report scrolls from now on
    }
}

void TimelineEditor::showDisplayFrame (double seconds)
{
    // The display's own frames say that they come, which scrolls by hand wait for from now on (scrollViewTo()).
    handScrolls.displayFrameCame();
    showFrame (seconds);
}

void TimelineEditor::scrollViewTo (BeatPosition start, bool gliding)
{
    updateViewStep();
    const auto target = editorView.getWholeStart (keepInBounds (start));

    // Without frames to wait for, or where nothing shows, now.
    if (! handScrolls.isAtFrames() || ! isShowing())
    {
        setViewStart (target);
        return;
    }

    // There already, on a whole step: nothing is on its way. Where the system shows less motion, a glide arrives at the next
    // frame, as a drag's scroll does.
    if (target == getView().start && juce::exactlyEqual (timelineParts.getShift(), 0.0f))
        handScrolls.dropViewAim();
    else
        handScrolls.aimView (target, gliding && ! isMotionReduced (*this));

    showViewInScrollBar(); // its thumb where the view is going, under the pointer that drags it
}

void TimelineEditor::scrollRowsTo (int y)
{
    if (handScrolls.isAtFrames() && isShowing())
        handScrolls.aimRows (y);
    else
        verticalScrollBarMoved (y);
}

void TimelineEditor::zoomViewTo (BeatRange range)
{
    if (handScrolls.isAtFrames() && isShowing())
        handScrolls.aimZoom (range);
    else
        zoomTo (range);
}

void TimelineEditor::finishScrolls()
{
    if (const auto zoomed = handScrolls.takeZoomTarget())
        zoomTo (*zoomed); // which drops the scroll

    if (const auto rows = handScrolls.takeRowsTarget())
        verticalScrollBarMoved (*rows);

    if (const auto there = handScrolls.takeViewTarget())
        placeView (*there, false);
}

void TimelineEditor::advanceScrolls (double seconds)
{
    const auto elapsed = handScrolls.takeFrameTime (seconds);

    // The zoom and the rows as the mouse's last report left them, and the view too unless it glides; all of it where nothing
    // shows.
    if (! isShowing() || ! handScrolls.getViewTarget().has_value() || ! handScrolls.glides())
    {
        finishScrolls();
        return;
    }

    if (const auto zoomed = handScrolls.takeZoomTarget())
        zoomTo (*zoomed); // which drops the scroll

    if (const auto rows = handScrolls.takeRowsTarget())
        verticalScrollBarMoved (*rows);

    if (! handScrolls.getViewTarget().has_value())
        return;

    // The view's place in the song's pixels, the part of a step it is shifted by counted in, a share of the way nearer.
    const auto& view = getView();
    const auto target = handScrolls.getViewTarget()->inBeats() * view.pixelsPerBeat;
    const auto from = view.start.inBeats() * view.pixelsPerBeat + (double) timelineParts.getShift();
    const auto next = TimelineScrolls::glide (from, target, elapsed);

    if (! next.has_value())
    {
        finishScrolls(); // there, on its whole step
        return;
    }

    // The view by whole steps, which what it draws lines up with, and the rest as a shift of what draws the song, as
    // following the playhead continuously (followPlayhead()): the last step passed, the shift always left of it.
    const auto step = editorView.getStep();
    const auto whole = std::floor (*next / step) * step;

    if (const auto start = editorView.getWholeStart (BeatPosition::fromBeats (whole / view.pixelsPerBeat)); start != view.start)
        placeView (start, false);

    setSubPixel ((float) juce::jlimit (0.0, (double) step, *next - view.start.inBeats() * view.pixelsPerBeat));
    updatePlayhead();
}

void TimelineEditor::setTimeOrigin (BeatPosition newOrigin)
{
    editorView.setOrigin (newOrigin);
    updateGridControls(); // the grid's size can depend on where bars start
    setViewStart (getScrollTarget());
}

void TimelineEditor::applyZoomLimits()
{
    // As far in as the editor goes, and out as far as shows what the view stays within across its width, if anything.
    auto limits = getZoomLimits();

    if (const auto bounds = getViewBounds(); bounds.has_value() && bounds->getLength() > BeatDuration())
    {
        const auto all = std::max (1, getTimelineArea().getWidth()) / bounds->getLength().inBeats();
        limits = limits.withStart (std::min (limits.getEnd(), std::max (limits.getStart(), all)));
    }

    if (editorView.setZoomLimits (limits.getStart(), limits.getEnd()))
        updateGridControls(); // an adaptive grid's size changes with the zoom
}

BeatPosition TimelineEditor::keepInBounds (BeatPosition start) const
{
    const auto bounds = getViewBounds();

    if (! bounds.has_value())
        return start;

    const auto shown = BeatDuration::fromBeats (std::max (1, getTimelineArea().getWidth()) / getView().pixelsPerBeat);
    return BeatPosition::max (BeatPosition::min (start, bounds->getEnd() - shown), bounds->getStart());
}

void TimelineEditor::keepViewWithinBounds()
{
    const auto zoomBefore = getView().pixelsPerBeat;
    applyZoomLimits();
    const auto start = getScrollTarget();

    if (! juce::exactlyEqual (zoomBefore, getView().pixelsPerBeat) || keepInBounds (start) != start)
        setViewStart (start);
}

void TimelineEditor::zoomAround (double x, double factor)
{
    applyZoomLimits();
    const auto& view = getView();
    const auto goesOn = zoomAnchor.has_value() && juce::exactlyEqual (zoomAnchor->x, x) && zoomAnchor->start == view.start
                        && juce::exactlyEqual (zoomAnchor->pixelsPerBeat, view.pixelsPerBeat);
    const auto anchor = goesOn ? zoomAnchor->beat : view.xToBeat (x);
    editorView.zoomAbout (anchor, x, factor);
    setViewStart (getView().start);
    zoomAnchor = ZoomAnchor { x, anchor, getView().start, getView().pixelsPerBeat };
    updateGridControls(); // an adaptive grid's size changes with the zoom
}

void TimelineEditor::zoom (double factor)
{
    const auto width = getTimelineArea().getWidth();
    auto x = width / 2.0;

    if (const auto shownX = getView().beatToX (getShownPlayheadBeat()); shownX >= 0.0 && shownX <= width)
        x = shownX;

    zoomAround (x, factor);
}

void TimelineEditor::zoomTo (BeatRange range)
{
    if (range.getLength() <= BeatDuration())
        return;

    handScrolls.dropZoomAim(); // one on its way (zoomViewTo()) gives way to this
    applyZoomLimits();
    editorView.fitRange (range.getLength(), getTimelineArea().getWidth());
    setViewStart (range.getStart());
    updateGridControls();
}

void TimelineEditor::rememberZoom()
{
    zoomHistory.remember ({ getView().pixelsPerBeat, getView().start });
}

void TimelineEditor::zoomToSelection()
{
    const auto selected = getSelectedRange();

    if (! selected.has_value() || selected->getLength() <= BeatDuration())
        return;

    rememberZoom();
    const auto margin = selected->getLength() * zoomToSelectionMargin;
    zoomTo ({ selected->getStart() - margin, selected->getEnd() + margin });
}

void TimelineEditor::zoomBack()
{
    if (const auto previous = zoomHistory.takeLatest())
    {
        applyZoomLimits();
        editorView.setPixelsPerBeat (previous->pixelsPerBeat);
        setViewStart (previous->start);
        updateGridControls();
    }
}

void TimelineEditor::zoomToFit()
{
    // The content fills the width but for a margin at the right; or what the view stays within, all of the width.
    const auto bounds = getViewBounds();
    const auto content = bounds.value_or (getContentRange());

    if (content.getLength() <= BeatDuration())
        return;

    rememberZoom(); // for Zoom Back
    applyZoomLimits();
    editorView.fitRange (content.getLength(), std::max (1, getTimelineArea().getWidth() - (bounds.has_value() ? 0 : Space::l)));
    setViewStart (content.getStart());
    updateGridControls();
}

void TimelineEditor::setScrollingContinuously (bool shouldScroll)
{
    playheadFollow.setContinuous (shouldScroll);
    shownFollow = -1; // Follow's tooltip says how the view follows
    updateFollowButton();
}

void TimelineEditor::setFollowingPlayback (bool shouldFollow)
{
    playheadFollow.setOn (shouldFollow);
    updateFollowButton();
}

void TimelineEditor::pauseFollowing()
{
    if (isPlaying (timelineContext))
        playheadFollow.pause();

    updateFollowButton();
}

void TimelineEditor::centreOnPlayhead()
{
    playheadFollow.resume();
    updateFollowButton();
    setViewStart (getShownPlayheadBeat() - BeatDuration::fromBeats (getTimelineArea().getWidth() / 2.0 / getView().pixelsPerBeat));
}

void TimelineEditor::movePlayheadTo (BeatPosition beat)
{
    // Playback starts there from now on, and Space comes back there when it stops.
    phazite::movePlayhead (timelineContext, beat);
    showPlayheadPut();
}

void TimelineEditor::showPlayheadPut()
{
    // The view follows it again. It shows there at once, not where the last frame heard it.
    playheadFollow.resume();
    updateFollowButton();
    playheadFollow.setFrameBeat (std::nullopt);
    updatePlayhead();
}

void TimelineEditor::turnPageToPlayhead()
{
    showPlayheadPut();

    // Followed as the song plays, the next frame takes the view there (followPlayhead()).
    if (! playheadFollow.wouldFollow (isPlaying (timelineContext)))
        if (const auto page = PlayheadFollow::turnPage (getPlayheadBeat(), getView(), getTimelineArea().getWidth()))
            setViewStart (*page);
}

void TimelineEditor::updateFollowButton()
{
    // Paused only while the song plays: a scroll paused it.
    const auto state = playheadFollow.getButtonState (timelineContext.hasProject() && isPlaying (timelineContext));

    if (std::exchange (shownFollow, state) == state)
        return;

    followPlaybackButton.setToggleState (state == 1, juce::dontSendNotification);
    followPlaybackButton.setAttention (state == 2);

    namespace followWords = words::timelineEditor::follow;
    const juce::String text = state == 0                      ? followWords::off
                              : state != 1                    ? followWords::paused
                              : playheadFollow.isContinuous() ? followWords::continuous
                                                              : followWords::pages;
    followPlaybackButton.setTooltip (withShortcut (commands, text, "view.followPlayback"));
}

BeatPosition TimelineEditor::getPlayheadBeat() const
{
    return phazite::getPlayheadBeat (timelineContext);
}

BeatPosition TimelineEditor::getShownPlayheadBeat() const
{
    return playheadFollow.getFrameBeat().value_or (getPlayheadBeat());
}

bool TimelineEditor::isPlayheadShowingLinkedClip() const
{
    return playhead->linked;
}

void TimelineEditor::updatePlayhead()
{
    if (! timelineContext.hasProject())
    {
        playhead->setVisible (false);
        ruler.setStartShown (std::nullopt);
        return;
    }

    // Where Stop goes back to, while the playhead is elsewhere: as the song plays, and paused on its way. Stopped there, the
    // song can stand on the nearest sample, a little off the beat.
    const auto start = getPlayStart (timelineContext);
    const auto away = isPlaying (timelineContext) || std::abs ((getPlayheadBeat() - start).inBeats()) > 0.001;
    ruler.setStartShown (away ? std::optional (start) : std::nullopt);

    // At the song's position (while it plays, the beat heard at the frame shown), or where a linked clip's playing shows in
    // this editor's notes, where the time line's parts draw it: the part of a pixel they are moved left by, left of the view's
    // place for it. Between pixels, so that it glides at any zoom, but on the whole pixel the view scrolls under it, while it
    // does, which takes the song there.
    const auto& view = getView();
    const auto area = getTimelineArea();
    const auto songBeat = getShownPlayheadBeat().inBeats();
    const auto linkedBeat = getLinkedPlayheadBeat (songBeat);
    const auto x = (linkedBeat.value_or (songBeat) - view.start.inBeats()) * view.pixelsPerBeat - timelineParts.getShift();
    playheadX = playheadFollow.holdsPlayhead() ? std::round (x) : x;
    const auto isInView = playheadX >= -1.0 && playheadX <= area.getWidth() + 1.0;
    playhead->setLinked (linkedBeat.has_value());
    playhead->setVisible (isInView);

    // The marker's point at the foot of the ruler, the line under it.
    if (isInView)
    {
        const auto left = std::floor (playheadX);
        const auto top = timelineParts.getArea (ruler).getBottom() - PlayheadTint::markerHeight;
        playhead->setBounds (area.getX() + (int) left - PlayheadTint::markerWidth / 2, top, PlayheadTint::markerWidth + 1,
                             area.getBottom() - top);
        playhead->setOffset ((float) (playheadX - left));
    }

    playheadShown();
}

void TimelineEditor::updateScrollBar()
{
    keptSong.contentAsked (getContentRange().getEnd().inBeats());
    showViewInScrollBar();
}

void TimelineEditor::showViewInScrollBar()
{
    // From the time origin, the content plus some room after it, and as far as the view goes (TimelineScrolls::getTimelineEnd()):
    // a view followed past the content's end grows the time line now and then, not at every frame, which redrew the overview's
    // picture at every frame, its marks shrinking and creeping as they went.
    // Where the view is going, while a scroll by hand is on its way (scrollViewTo()): the thumb stays under the pointer that
    // drags it, and the view comes after.
    const auto pixelsPerBeat = getView().pixelsPerBeat;
    const auto visibleBeats = std::max (1, getTimelineArea().getWidth()) / pixelsPerBeat;
    // Where the view stays within, that: the overview spans it.
    const auto start = getScrollTarget().inBeats();
    const auto bounds = getViewBounds();
    const auto origin = bounds.has_value() ? std::min (bounds->getStart().inBeats(), start) : getTimeOrigin().inBeats();
    const auto total = bounds.has_value() ? std::max (bounds->getEnd().inBeats(), start + visibleBeats)
                                          : TimelineScrolls::getTimelineEnd (keptSong.getContentEnd(), start + visibleBeats, origin);
    const auto limitsBefore = horizontalScrollBar.getRangeLimit(), shownBefore = horizontalScrollBar.getCurrentRange();
    horizontalScrollBar.setRangeLimits (origin, total, juce::dontSendNotification);
    horizontalScrollBar.setCurrentRange (start, visibleBeats, juce::dontSendNotification);
    horizontalScrollBar.setSingleStepSize (TimelineScrolls::pixelsPerNotch / pixelsPerBeat);

    // Its thumb, where the part in view is now: only as it moves, the view's steps on its way to a place leaving it there.
    if (overview != nullptr
        && (limitsBefore != horizontalScrollBar.getRangeLimit() || shownBefore != horizontalScrollBar.getCurrentRange()))
        overview->repaint();
}

double TimelineEditor::getWheelNotches (float wheelDelta)
{
    return wheelDelta / wheelNotch;
}

int TimelineEditor::takeWheelSteps (float wheelDelta, double stepsPerNotch, double& rest)
{
    const auto steps = getWheelNotches (wheelDelta) * stepsPerNotch + rest;
    const auto whole = std::trunc (steps);
    rest = steps - whole;
    return (int) whole;
}

bool TimelineEditor::keyPressed (const juce::KeyPress& key)
{
    forgetLostPress();

    if (key != juce::KeyPress::escapeKey || ! toolChoice.isMouseDown())
        return false;

    // What was selected comes back as the pointer's, which changed it: no more brought into view than the drag's own change was.
    const SongSelection::ByPointer byPointer (timelineContext.getSongSelection());

    if (! ruler.cancelDrag() && ! cancelDrag())
        return false;

    // The loop too: a drag on the ruler changes it, and with FL Studio's keymap one that selects a time range does.
    if (getLoopState (timelineContext) != loopAtPress)
        setLoopState (timelineContext, loopAtPress);

    keptSong.readLoop();
    letGoOfHeldDrag(); // the view stays where the drag scrolled it
    return true;
}

void TimelineEditor::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    if (scaleFactor > 0.0f && std::isfinite (scaleFactor))
        zoomAround (e.position.x - (float) getTimelineArea().getX(), scaleFactor);
}

void TimelineEditor::zoomByWheel (float x, float wheelDelta)
{
    zoomAround (x, std::pow (zoomPerNotch, getWheelNotches (wheelDelta)));
}

void TimelineEditor::scrollByWheel (float wheelDelta)
{
    // By whole steps, from where the view is going, should the turn before's scroll be on its way still (scrollViewTo()).
    pauseFollowing();
    const auto whole = handScrolls.takeWheelPixels (getWheelNotches (wheelDelta), editorView.getStep());
    scrollViewTo (getScrollTarget() + BeatDuration::fromBeats (whole / getView().pixelsPerBeat));
}

void TimelineEditor::autoScroll (const juce::MouseEvent& e, juce::Rectangle<int> area, ScrollDirections directions,
                                 HeldDragCallback placeAgain)
{
    const auto alongTime = directions != ScrollDirections::upAndDown;
    const auto acrossRows = directions != ScrollDirections::sideways;

    // While the display's frames come, the frames scroll (scrollHeldDrag()): a report says only how fast, from where the pointer
    // is, and what to place again once a frame has scrolled. Away from the edges, nothing more.
    if (handScrolls.isAtFrames() && isShowing())
    {
        const auto speed = TimelineScrolls::getDragScrollSpeeds (e.getPosition(), area, alongTime, acrossRows);

        if (juce::exactlyEqual (speed.x, 0.0) && juce::exactlyEqual (speed.y, 0.0))
        {
            letGoOfHeldDrag();
            return;
        }

        handScrolls.holdAtEdge (speed);
        heldDrag.emplace (e);
        heldDragComponent = e.eventComponent;
        placeHeldDrag = std::move (placeAgain);
        return;
    }

    if (handScrolls.isHeldAtEdge())
        letGoOfHeldDrag(); // the frames stopped coming: each report scrolls from now on

    const auto pixels = handScrolls.takeDragScroll (e, area, editorView.getStep(), alongTime, acrossRows);

    if (! juce::exactlyEqual (pixels.x, 0.0))
    {
        const auto before = getView().start.inBeats();
        setViewStart (getView().xToBeat (pixels.x));

        if (! juce::exactlyEqual (getView().start.inBeats(), before))
            pauseFollowing();
    }

    if (! juce::exactlyEqual (pixels.y, 0.0))
        scrollVerticallyBy ((int) pixels.y);
}

void TimelineEditor::scrollHeldDrag (double seconds)
{
    // Its component gone, or blocked by a modal component over it (the settings' card, the window's hold), which takes its drags
    // as it takes the mouse's; the mouse up (a release the editor didn't hear of), nothing shown, or the drag no longer running
    // (one that stopped itself, its items gone): it holds nothing more.
    if (! heldDrag.has_value() || heldDragComponent == nullptr || heldDragComponent->isCurrentlyBlockedByAnotherModalComponent()
        || ! timelineContext.hasProject() || ! isShowing() || ! isMouseButtonDown (true) || placeHeldDrag == nullptr
        || ! HeldDragCallback (placeHeldDrag) (nullptr))
    {
        letGoOfHeldDrag();
        return;
    }

    // As far as the frame's time takes it at the edge's speed; then what is dragged, placed again from the mouse's last report
    // in the view this frame shows. From copies: what it places may end the drag (Escape's, another project's), which lets go
    // of what is held; and once it stops itself, nothing more.
    if (scrollAtEdge (handScrolls.takeEdgeScroll (seconds, editorView.getStep())))
    {
        const auto place = placeHeldDrag;
        const auto report = *heldDrag;

        if (! place (&report))
            letGoOfHeldDrag();
    }
}

bool TimelineEditor::scrollAtEdge (juce::Point<double> pixels)
{
    auto moved = false;

    // The view as a scroll by hand puts it at a frame (finishScrolls()), and the rows.
    if (! juce::exactlyEqual (pixels.x, 0.0))
    {
        const auto before = getView().start;
        handScrolls.dropViewAim();
        placeView (getView().xToBeat (pixels.x), false);

        if (getView().start != before)
        {
            moved = true;
            pauseFollowing();
        }
    }

    if (! juce::exactlyEqual (pixels.y, 0.0))
        moved = scrollVerticallyBy ((int) pixels.y) || moved;

    return moved;
}

void TimelineEditor::letGoOfHeldDrag()
{
    handScrolls.letGoOfEdge();
    heldDrag.reset();
    heldDragComponent = nullptr;
    placeHeldDrag = nullptr;
}

//==============================================================================
GridStep TimelineEditor::getGridStep() const
{
    if (! timelineContext.hasProject())
        return { GridSettings::beatLevel, getGrid().triplets };

    return timelineGrid.getStep();
}

BeatDuration TimelineEditor::getGridStepAt (BeatPosition place) const
{
    return timelineContext.hasProject() ? timelineGrid.getLines().getStepLengthAt (place) : BeatDuration::fromBeats (1.0);
}

BeatPosition TimelineEditor::getNextGridLine (BeatPosition place) const
{
    return timelineContext.hasProject() ? timelineGrid.getLines().getNextLine (place) : place + BeatDuration::fromBeats (1.0);
}

BeatDuration TimelineEditor::getGridMove (BeatPosition from, int direction) const
{
    return timelineContext.hasProject() ? timelineGrid.getLines().getStepFrom (from, direction) - from
                                        : BeatDuration::fromBeats (direction);
}

bool TimelineEditor::snaps (juce::ModifierKeys mods) const
{
    return timelineContext.hasProject() && timelineGrid.snaps (mods);
}

BeatPosition TimelineEditor::snap (BeatPosition beat, juce::ModifierKeys mods) const
{
    return timelineContext.hasProject() ? timelineGrid.snap (beat, mods) : beat;
}

BeatPosition TimelineEditor::snapDown (BeatPosition beat, juce::ModifierKeys mods) const
{
    return timelineContext.hasProject() ? timelineGrid.snapDown (beat, mods) : beat;
}

BeatDuration TimelineEditor::snapMove (BeatPosition from, BeatDuration distance, juce::ModifierKeys mods) const
{
    // As the line at or before it would move, which is on the grid before and after: the grid's steps there, whatever the
    // grid counts them from (a bar's start, for steps that don't fill a bar).
    const auto line = snapDown (from, mods);
    return snap (line + distance, mods) - line;
}

void TimelineEditor::keepGridButtonRight()
{
    // It names the step where the view starts, which moving the view past a change of the time signature changes.
    if (gridStepShown != std::optional (getGridStep()))
        updateGridControls();
}

void TimelineEditor::setGrid (const GridSettings& newGrid)
{
    timelineGrid.setSettings (newGrid);
    saveGridSettings (timelineContext, gridOwner, newGrid);
    updateGridControls();
    gridChanged();
}

void TimelineEditor::updateGridControls()
{
    gridStepShown = getGridStep();
    snapButton.setToggleState (getGrid().snap, juce::dontSendNotification);
    const auto before = gridButton.getIdealWidth();
    namespace gridWords = words::timelineEditor::grid;
    const auto size = timelineContext.hasProject() ? describeGridStep (getGridStep()) : juce::String (words::timelineEditor::titles::grid);
    const auto adaptive = getGrid().adaptive;
    gridButton.setText (size, adaptive ? juce::String (gridWords::adaptiveWord) : juce::String(),
                        adaptive ? juce::String (gridWords::adapting (size)) : size);

    // The row lays out again when the button's text needs another width ("Beat" to "1/4 beat").
    if (gridButton.getIdealWidth() != before)
        toolRow.update();
}

juce::PopupMenu TimelineEditor::makeGridMenu()
{
    juce::PopupMenu menu;
    addCommandItems (menu, commands, { "grid.snap" });
    menu.addSeparator();
    addCommandItems (menu, commands, { "grid.adaptive", "grid.finer", "grid.coarser", "grid.triplets" });
    menu.addSectionHeader (words::timelineEditor::grid::fixedSize);
    const auto& settings = getGrid();

    for (auto level = GridSettings::minFixedLevel; level <= GridSettings::maxFixedLevel; ++level)
    {
        menu.addItem (describeGridStep ({ level, settings.triplets }), true, ! settings.adaptive && settings.fixedLevel == level,
                      [safeThis = juce::Component::SafePointer<TimelineEditor> (this), level]
                      {
                          if (safeThis == nullptr)
                              return;

                          auto newGrid = safeThis->getGrid();
                          newGrid.adaptive = false;
                          newGrid.fixedLevel = level;
                          safeThis->setGrid (newGrid);
                      });
    }

    return menu;
}

void TimelineEditor::showGridMenu()
{
    if (timelineContext.hasProject())
        makeGridMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gridButton));
}

//==============================================================================
void TimelineEditor::forgetLostPress()
{
    // What the mouse went down on left the editor under it (a lane that showed for its automation alone, as the Delete Tool
    // took its last point): JUCE tells its release to no one, and the press is over here.
    if (! toolChoice.isMouseDown())
        return;

    if (const auto* pressed = pressedOn.getComponent();
        pressed != nullptr && (pressed == this || isParentOf (pressed) || pressed == &toolRow || toolRow.isParentOf (pressed)))
        return;

    holdsTimeline = false;
    letGoOfHeldDrag();

    if (const auto back = toolChoice.mouseWentUp())
        setTool (*back);
}

void TimelineEditor::setTool (Tool newTool)
{
    forgetLostPress();

    if (! canUseTool (newTool) || usesSmartToolFor (newTool))
        newTool = Tool::smart;

    if (const auto chosen = toolChoice.choose (newTool))
        applyTool (*chosen);
}

bool TimelineEditor::isShownInRow (Tool tool) const
{
    return canUseTool (tool) && ! usesSmartToolFor (tool) && (tool != Tool::zoom || getTool() == Tool::zoom);
}

void TimelineEditor::applyTool (Tool chosen)
{
    for (size_t i = 0; i < std::size (allTools); ++i)
        toolButtons[(int) i]->setToggleState (allTools[i] == chosen, juce::dontSendNotification);

    toolRow.update(); // the Zoom Tool's button comes, or goes
    toolChanged();
}

void TimelineEditor::pressTool (Tool newTool)
{
    forgetLostPress();
    toolChoice.keyPressed();
    setTool (newTool);
}

void TimelineEditor::releaseTool()
{
    forgetLostPress();

    if (const auto back = toolChoice.keyReleased())
        setTool (*back);
}

void TimelineEditor::setActive (bool isNowActive)
{
    // Its area marks its tab while it is (AppShell::setActiveEditor(), ViewArea::markEditorInUse()).
    active = isNowActive;
}

void TimelineEditor::paintEditorBackground (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void TimelineEditor::refreshShortcutTexts()
{
    namespace tooltipWords = words::timelineEditor::tooltips;
    snapButton.setTooltip (withShortcut (commands, tooltipWords::snap, "grid.snap"));
    gridButton.setTooltip (tooltipWords::grid (words::timelineEditor::grid::adaptiveWord));
    shownFollow = -1; // its tooltip names its key
    updateFollowButton();

    for (size_t i = 0; i < std::size (allTools); ++i)
        toolButtons[(int) i]->setTooltip (
            withShortcut (commands, tooltipWords::tool (toolButtons[(int) i]->getTitle(), describeToolHere (allTools[i])),
                          getToolCommandID (allTools[i])));
}

void TimelineEditor::showRulerMenu (BeatPosition where)
{
    juce::PopupMenu menu;
    addCommandItems (menu, commands, { "transport.loop", "transport.loopSong", "transport.punch" });
    menu.addSeparator();
    addTimeSignatureItem (menu, where);
    menu.showMenuAsync (juce::PopupMenu::Options());
}

void TimelineEditor::addTimeSignatureItem (juce::PopupMenu& menu, BeatPosition where)
{
    menu.addSubMenu (words::timeSignatures::menu::addHere,
                     makeTimeSignatureFromBarMenu (timelineContext, where, ruler.typeTimeSignatureAt (where)), hasProject());
}

void TimelineEditor::timeDrawnOnRuler (BeatRange range)
{
    loopRange (timelineContext, range);
}

juce::String TimelineEditor::describePlace (BeatPosition place) const
{
    // Counted as the ruler counts bars: from the time origin (the piano roll's clip's start).
    return formatBarPosition (timelineGrid.getBars(), BeatPosition() + (place - getTimeOrigin()));
}

juce::String TimelineEditor::describeLength (BeatPosition start, BeatPosition end) const
{
    return words::timelineEditor::lengths::howLong (
        formatSongLength (timelineGrid.getBars(), BeatPosition() + (start - getTimeOrigin()), end - start));
}

juce::String TimelineEditor::describeSpan (BeatPosition start, BeatPosition end) const
{
    return words::timelineEditor::lengths::span (describePlace (start), describeLength (start, end));
}

juce::String TimelineEditor::describeRange (BeatPosition start, BeatPosition end) const
{
    return words::timelineEditor::lengths::range (describePlace (start), describePlace (end), describeLength (start, end));
}

//==============================================================================
void TimelineEditor::scrollBarMoved (juce::ScrollBar* scrollBar, double newRangeStart)
{
    // Moved by the user (the editor moves it without telling itself).
    if (scrollBar == &horizontalScrollBar)
    {
        pauseFollowing();
        scrollViewTo (BeatPosition::fromBeats (newRangeStart));
    }
    else
    {
        scrollRowsTo (juce::roundToInt (newRangeStart));
    }
}

void TimelineEditor::timerCallback()
{
    if (! timelineContext.hasProject())
        return;

    // No frame of the display since the last tick (a display asleep, a window that shows nowhere): scrolls by hand stop
    // waiting for one, and what waits goes now.
    if (handScrolls.tickFoundNoFrame())
        finishScrolls();

    // While playing where it shows, the playhead moves at each frame of the display (showFrame()); this notices moves made
    // elsewhere a few times a second. An editor that doesn't show draws nothing (docs/archive/performance-audit.md, U5 and section 8).
    if (! isShowing())
        return;

    // Where the content ends, which is asked of the whole song (0.39 ms for House Groove, 2026-11-16), only once the editor was
    // told of a change of the song since it was asked (KeptSong::isContentDue()): what else it depends on (the clips an editor
    // shows, where its bars count from) asks it again as that changes (updateScrollBar()).
    if (keptSong.isContentDue() && keptSong.contentAsked (getContentRange().getEnd().inBeats()))
        showViewInScrollBar();

    followPlayhead();
    keepGridButtonRight(); // a time signature may have changed
    updateFollowButton();  // playback that started follows again, and stopped ends a pause
}

void TimelineEditor::followPlayhead()
{
    forgetLostPress();

    // Playback started: the view follows again, if a scroll paused it.
    const auto playing = isPlaying (timelineContext);
    playheadFollow.notePlaying (playing);
    playheadFollow.setHoldsPlayhead (false);
    updateViewStep();  // the window may have gone to a display of another scale
    auto shift = 0.0f; // the part of a step what draws the song moves by, scrolling continuously

    // Turn the page when the playhead passes the right edge, or jumps back out of view (at a loop's end), or scroll it to
    // the middle, unless the user scrolled away while it played. While the mouse holds the time line down (dragging what is
    // in view; a press anywhere else in the editor, a track's mute, a piano key, doesn't), the view stays where it is, the
    // part of a pixel too, rather than stepping to a whole pixel and back as the press comes and goes. The playhead followed
    // is the one shown: the piano roll's, where a clip linked to its notes plays.
    const auto follows = playheadFollow.wouldFollow (playing);

    if (handScrolls.getViewTarget().has_value())
    {
        shift = timelineParts.getShift(); // a scroll by hand is on its way (advanceScrolls()): the view is its own until it is there
    }
    else if (follows && (horizontalScrollBar.isMouseButtonDown() || holdsTimeline))
    {
        shift = timelineParts.getShift();
    }
    else if (follows)
    {
        const auto songBeat = getShownPlayheadBeat();
        const auto linkedBeat = getLinkedPlayheadBeat (songBeat.inBeats());
        const auto beat = linkedBeat.has_value() ? BeatPosition::fromBeats (*linkedBeat) : songBeat;
        const auto width = getTimelineArea().getWidth();

        if (playheadFollow.isContinuous())
        {
            // The view moves under the playhead, which stays put in the middle, the song shifted by the rest of a step
            // (PlayheadFollow::placeContinuously(): the parts are a step wider than their windows for it, addTimelinePart()).
            const auto place = PlayheadFollow::placeContinuously (beat, editorView, width);

            // Held at an end of what the view stays within (getViewBounds()), the playhead goes on through the view.
            const auto atAnEnd = keepInBounds (place.start) != place.start;

            if (place.start != getView().start)
                placeView (place.start, false); // at each frame that takes the song a step on

            if (! atAnEnd)
            {
                playheadFollow.setHoldsPlayhead (place.holdsPlayhead);
                shift = place.shift;
            }
            else
            {
                playheadFollow.setHoldsPlayhead (false); // it glides between pixels, the view still
            }
        }
        else if (const auto page = PlayheadFollow::turnPage (beat, getView(), width))
        {
            setViewStart (*page);
        }
    }
    else if (timelineParts.getShift() >= 0.5f * (float) editorView.getStep())
    {
        // Stopped, or no longer following: on whole steps again, the nearer of the two, so that what shows moves by half a step
        // at most.
        setViewStart (getView().xToBeat ((double) editorView.getStep()));
    }

    setSubPixel (shift);
    updatePlayhead();
}

void TimelineEditor::setSubPixel (float shift)
{
    timelineParts.setShift (shift);
}

void TimelineEditor::showFrame (double seconds)
{
    handScrolls.frameShown();

    // A drag held at an edge scrolls by the frame's share, and what it drags goes where the pointer is in the view this frame
    // shows, before the song's changes are told (the next paragraph), so that the frame shows both.
    if (handScrolls.isHeldAtEdge())
        scrollHeldDrag (seconds);

    // And so does what is held over the editor to be dropped.
    if (timelineContext.hasProject() && isShowing())
        scrollHeldDrop (seconds);

    // While the mouse is down in a press or a drag of the editor's own (on any of its parts: the lanes, the strips, the headers,
    // the ruler, which are its children), what changed in the song since the views were told last is told now rather than
    // after the frame: the drag's own step (one past an edge, which scrolled the view first and then moved what it drags)
    // shows in this frame, with what the song's writers write after it (the freeze keeper's unfreeze: tellChangesNow()). Only
    // then: the selection and the time range tell of their changes by posted messages of their own, and the automation writer
    // writes at the next turn, so a frame told the song's change alone would show an edit apart from what follows it (a track
    // added by a key, the one selected before still selected). A drag re-reads its selection and range by hand; outside one
    // the changes come by the posted message, back to back with the selection's.
    if (timelineContext.hasProject() && isShowing() && isMouseButtonDown (true))
        timelineContext.tellChangesNow();

    // What the mouse's reports since the last frame asked of the view, once for them all.
    if (timelineContext.hasProject())
        advanceScrolls (seconds);

    const auto playing = timelineContext.hasProject() && isShowing() && isPlaying (timelineContext);

    // Stopped, or hidden: the playhead where playback went back to, and the frames since it started into the log.
    if (! playing)
    {
        if (playheadFollow.getFrameBeat().has_value())
        {
            playheadFollow.setFrameBeat (std::nullopt);
            followPlayhead();
            writeFrameLog();
        }

        return;
    }

    // The beat heard at the frame's own time, not at the moment the message thread gets to it, which changes with what else
    // it does (docs/archive/performance-audit.md, section 16).
    const auto taken = juce::Time::getMillisecondCounterHiRes();
    const auto milliseconds = seconds * 1000.0;
    const auto& view = getView();
    const auto startBefore = view.start;
    const auto xBefore = playheadX;
    const auto shiftBefore = timelineParts.getShift();
    playheadFollow.setFrameBeat (getHeardPlayheadBeat (timelineContext, milliseconds));
    followPlayhead();

    // Where the song shows under the playhead's line: the view's start and the line's place, and the part of a pixel the song
    // is shifted by while it scrolls continuously.
    const auto shift = timelineParts.getShift();
    const auto moved =
        playhead->isVisible()
        && (view.start != startBefore || ! juce::exactlyEqual (playheadX, xBefore) || ! juce::exactlyEqual (shift, shiftBefore));
    frameLog.frame (milliseconds, taken, playheadFollow.getFrameBeat()->inBeats(),
                    view.start.inBeats() * view.pixelsPerBeat + playheadX + shift, moved);
}

void TimelineEditor::writeFrameLog()
{
    // A second of frames or more; less tells nothing.
    if (frameLog.getFrames() >= 60)
        juce::Logger::writeToLog (frameLog.takeSummary (getTitle(), ! playheadFollow.isOn()         ? "not following the playhead"
                                                                    : playheadFollow.isContinuous() ? "scrolling continuously"
                                                                                                    : "turning pages"));

    frameLog = FrameLog();
}

//==============================================================================
void paintGridLines (juce::Graphics& g, const TimelineEditor& editor, juce::Rectangle<int> area)
{
    if (! editor.hasProject())
        return;

    const auto& p = getPalette (editor);
    const auto& view = editor.getView();

    // Each level's line (ui/theme/Materials.h: getGridInk()), over the lanes' ground.
    const auto look = getLook (editor);
    const auto barColour = p.border.interpolatedWith (p.textMuted, 0.3f);
    const auto beatColour = getGridInk (look, GridLineType::beat, p.background, barColour, p.border);
    const auto subdivisionColour =
        getGridInk (look, GridLineType::subdivision, p.background, barColour, p.border.withMultipliedAlpha (0.5f));

    // Those of its lines that are drawn (TimelineGrid.h), over the bars as it keeps them (KeptSong.h).
    editor.getTimelineGrid().getDrawnLines().forEach (
        { view.xToBeat (area.getX() - 1), view.xToBeat (area.getRight() + 1) },
        [&] (BeatPosition beat, GridLineType lineType)
        {
            g.setColour (lineType == GridLineType::bar ? barColour : (lineType == GridLineType::beat ? beatColour : subdivisionColour));
            g.fillRect (view.beatToColumn (beat), area.getY(), 1, area.getHeight());
        });
}

//==============================================================================
void addTimelineCommands (CommandRegistry& registry, std::function<TimelineEditor*()> getActiveEditor)
{
    // Each command acts on the editor used last, if there is one with a project.
    const auto withEditor = [getActiveEditor] (std::function<void (TimelineEditor&)> action)
    {
        return [getActiveEditor, action]
        {
            if (auto* editor = getActiveEditor())
                action (*editor);
        };
    };

    const auto hasEdit = [getActiveEditor]
    {
        auto* editor = getActiveEditor();
        return editor != nullptr && editor->hasProject();
    };

    const auto ticked = [getActiveEditor] (std::function<bool (const TimelineEditor&)> isOn)
    {
        return [getActiveEditor, isOn]
        {
            auto* editor = getActiveEditor();
            return editor != nullptr && isOn (*editor);
        };
    };

    const auto changeGrid = [withEditor] (std::function<void (GridSettings&)> change)
    {
        return withEditor (
            [change] (TimelineEditor& editor)
            {
                auto grid = editor.getGrid();
                change (grid);
                editor.setGrid (grid);
            });
    };

    registry.add ({ .id = "view.zoomIn",
                    .name = words::commands::view::zoomIn::name,
                    .category = categories::view,
                    .description = words::commands::view::zoomIn::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::zoomIn::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.zoom (zoomStep); }),
                    .isEnabled = hasEdit,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "view.zoomOut",
                    .name = words::commands::view::zoomOut::name,
                    .category = categories::view,
                    .description = words::commands::view::zoomOut::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::zoomOut::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.zoom (1.0 / zoomStep); }),
                    .isEnabled = hasEdit,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "view.zoomToFit",
                    .name = words::commands::view::zoomToFit::name,
                    .category = categories::view,
                    .description = words::commands::view::zoomToFit::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::zoomToFit::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.zoomToFit(); }),
                    .isEnabled = hasEdit });

    registry.add ({ .id = "view.zoomToSelection",
                    .name = words::commands::view::zoomToSelection::name,
                    .category = categories::view,
                    .description = words::commands::view::zoomToSelection::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::zoomToSelection::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.zoomToSelection(); }),
                    .isEnabled = ticked ([] (const TimelineEditor& editor)
                                         { return editor.hasProject() && editor.getSelectedRange().has_value(); }) });

    registry.add ({ .id = "view.zoomBack",
                    .name = words::commands::view::zoomBack::name,
                    .category = categories::view,
                    .description = words::commands::view::zoomBack::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::zoomBack::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.zoomBack(); }),
                    .isEnabled = ticked ([] (const TimelineEditor& editor) { return editor.getZoomHistory().canGoBack(); }) });

    registry.add ({ .id = "view.centreOnPlayhead",
                    .name = words::commands::view::centreOnPlayhead::name,
                    .category = categories::view,
                    .description = words::commands::view::centreOnPlayhead::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::centreOnPlayhead::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.centreOnPlayhead(); }),
                    .isEnabled = hasEdit });

    registry.add ({ .id = "view.followPlayback",
                    .name = words::commands::view::followPlayback::name,
                    .category = categories::view,
                    .description = words::commands::view::followPlayback::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::followPlayback::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.setFollowingPlayback (! editor.getFollow().isOn()); }),
                    .isTicked = ticked ([] (const TimelineEditor& editor) { return editor.getFollow().isOn(); }) });

    registry.add ({ .id = "grid.snap",
                    .name = words::commands::grid::snap::name,
                    .category = categories::grid,
                    .description = words::commands::grid::snap::description,
                    .synonyms = phazite::splitSynonyms (words::commands::grid::snap::synonyms),
                    .perform = changeGrid ([] (GridSettings& grid) { grid.snap = ! grid.snap; }),
                    .isEnabled = hasEdit,
                    .isTicked = ticked ([] (const TimelineEditor& editor) { return editor.getGrid().snap; }) });

    registry.add ({ .id = "grid.adaptive",
                    .name = words::commands::grid::adaptive::name,
                    .category = categories::grid,
                    .description = words::commands::grid::adaptive::description,
                    .synonyms = phazite::splitSynonyms (words::commands::grid::adaptive::synonyms),
                    .perform = withEditor (
                        [] (TimelineEditor& editor)
                        {
                            auto grid = editor.getGrid();

                            // A fixed grid starts at the size the adaptive one had.
                            if (grid.adaptive)
                                grid.fixedLevel =
                                    juce::jlimit (GridSettings::minFixedLevel, GridSettings::maxFixedLevel, editor.getGridStep().level);

                            grid.adaptive = ! grid.adaptive;
                            editor.setGrid (grid);
                        }),
                    .isEnabled = hasEdit,
                    .isTicked = ticked ([] (const TimelineEditor& editor) { return editor.getGrid().adaptive; }) });

    registry.add ({ .id = "grid.finer",
                    .name = words::commands::grid::finer::name,
                    .category = categories::grid,
                    .description = words::commands::grid::finer::description,
                    .synonyms = phazite::splitSynonyms (words::commands::grid::finer::synonyms),
                    .perform = changeGrid ([] (GridSettings& grid) { grid.makeFiner(); }),
                    .isEnabled = hasEdit,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "grid.coarser",
                    .name = words::commands::grid::coarser::name,
                    .category = categories::grid,
                    .description = words::commands::grid::coarser::description,
                    .synonyms = phazite::splitSynonyms (words::commands::grid::coarser::synonyms),
                    .perform = changeGrid ([] (GridSettings& grid) { grid.makeCoarser(); }),
                    .isEnabled = hasEdit,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "grid.triplets",
                    .name = words::commands::grid::triplets::name,
                    .category = categories::grid,
                    .description = words::commands::grid::triplets::description,
                    .synonyms = phazite::splitSynonyms (words::commands::grid::triplets::synonyms),
                    .perform = changeGrid ([] (GridSettings& grid) { grid.triplets = ! grid.triplets; }),
                    .isEnabled = hasEdit,
                    .isTicked = ticked ([] (const TimelineEditor& editor) { return editor.getGrid().triplets; }) });

    // The tools, with FL Studio's letters in the keymaps (Esc for the Smart Tool), and in Phazite's also the
    // digits 1 to 9 in the tools' order, which never play notes. Their keys spring back (pressTool()).
    for (const auto toolToAdd : allTools)
    {
        registry.add ({ .id = getToolCommandID (toolToAdd),
                        .name = getToolCommandName (toolToAdd),
                        .category = categories::tool,
                        .description = describeTool (toolToAdd),
                        .synonyms = getToolSynonyms (toolToAdd),
                        .perform = withEditor ([toolToAdd] (TimelineEditor& editor) { editor.pressTool (toolToAdd); }),
                        .isEnabled =
                            [getActiveEditor, toolToAdd]
                        {
                            auto* editor = getActiveEditor();
                            return editor != nullptr && editor->canUseTool (toolToAdd);
                        },
                        .isTicked = ticked ([toolToAdd] (const TimelineEditor& editor) { return editor.getTool() == toolToAdd; }),
                        .keyReleased = withEditor ([] (TimelineEditor& editor) { editor.releaseTool(); }) });
    }

    // Nudging and quantizing act on what is selected in the editor: clips or a time range in the playlist,
    // notes in the piano roll.
    const auto getUndoTarget = [getActiveEditor]
    {
        auto* editor = getActiveEditor();
        return editor != nullptr ? editor->getContext().getSongHistory() : nullptr;
    };

    const auto canNudge = ticked ([] (const TimelineEditor& editor) { return editor.canNudgeSelection(); });

    registry.add ({ .id = "edit.nudgeLeft",
                    .name = words::commands::edit::nudgeLeft::name,
                    .category = categories::edit,
                    .description = words::commands::edit::nudgeLeft::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::nudgeLeft::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.nudgeSelection (-1); }),
                    .isEnabled = canNudge,
                    .undoTarget = getUndoTarget,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "edit.nudgeRight",
                    .name = words::commands::edit::nudgeRight::name,
                    .category = categories::edit,
                    .description = words::commands::edit::nudgeRight::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::nudgeRight::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.nudgeSelection (1); }),
                    .isEnabled = canNudge,
                    .undoTarget = getUndoTarget,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "edit.quantize",
                    .name = words::commands::edit::quantize::name,
                    .category = categories::edit,
                    .description = words::commands::edit::quantize::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::quantize::synonyms),
                    .perform = withEditor ([] (TimelineEditor& editor) { editor.quantizeSelection(); }),
                    .isEnabled = ticked ([] (const TimelineEditor& editor) { return editor.canQuantizeSelection(); }),
                    .undoTarget = getUndoTarget,
                    .currentName = [getActiveEditor]
                    {
                        auto* editor = getActiveEditor();
                        return editor != nullptr ? editor->getQuantizeName() : juce::String();
                    } });
}
} // namespace phazite::ui
