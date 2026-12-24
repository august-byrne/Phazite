// SPDX-License-Identifier: AGPL-3.0-or-later
// What the playlist's drags in its lanes do (PlaylistDrags.h).
#include "PlaylistDrags.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TimelineModel.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::playlistDrags;

std::unique_ptr<TimelineDrag> Playlist::Gesture::makeCandidate (Playlist& playlist) const
{
    if (playlist.getTool() == Tool::select || selectsClips)
        return std::make_unique<SelectClips> (playlist);

    if (playlist.getTool() == Tool::zoom)
        return std::make_unique<ZoomToRange> (playlist);

    if (crossfade.has_value())
        return std::make_unique<DrawCrossfade> (playlist, *crossfade);

    if (! clip.isValid() || ! zone.has_value() || *zone == ClipZone::selectRange)
        return std::make_unique<SelectRange> (playlist);

    switch (*zone)
    {
        case ClipZone::trimStart:
        case ClipZone::trimEnd:
            return std::make_unique<TrimClip> (playlist, *zone == ClipZone::trimStart);

        case ClipZone::fadeIn:
        case ClipZone::fadeOut:
            return std::make_unique<FadeClip> (playlist, *zone == ClipZone::fadeIn);

        case ClipZone::move:
        case ClipZone::selectRange:
        default:
            return std::make_unique<MoveClips> (playlist);
    }
}

//==============================================================================
BeatPosition Playlist::Gesture::LanesDrag::getBeatAt (const juce::MouseEvent& e) const
{
    return playlist.getView().xToBeat (e.position.x);
}

int Playlist::Gesture::LanesDrag::getRowAt (const juce::MouseEvent& e) const
{
    return playlist.getRowAt (juce::jlimit (0, playlist.lanes->getHeight() - 1, e.y));
}

juce::Point<int> Playlist::Gesture::LanesDrag::getStart() const
{
    return gesture.getStart (playlist.getView(), playlist.scrollY, playlist.pinnedHeight); // the pinned band doesn't scroll up and down
}

bool Playlist::Gesture::LanesDrag::isClearOfPress (BeatDuration pointed) const
{
    return std::abs (pointed.inBeats()) * playlist.getView().pixelsPerBeat > SnapTint::reach + 0.5; // the half for what sums round
}

//==============================================================================
Playlist::Gesture::MoveClips::MoveClips (Playlist& p)
    : LanesDrag (p),
      clip (gesture.clip)
{
}

Playlist::Gesture::MoveClips::MoveClips (Playlist& p, ClipID placed, BeatPosition at)
    : LanesDrag (p),
      clip (placed),
      anchorStart (at)
{
    moving.push_back ({ placed, at, gesture.startRow });
}

bool Playlist::Gesture::MoveClips::start (const juce::MouseEvent& e)
{
    // The clip under the mouse goes with the rest of the selection.
    auto& songSelection = playlist.selection;
    pressed = clip;
    waitedForClick = gesture.clickOnMouseUp;
    tracksBefore = songSelection.getTracks();
    clipsBefore = songSelection.getClips();
    sectionsBefore = songSelection.getSections();

    if (! songSelection.isSelected (clip))
        songSelection.add (clip);

    const auto clips = songSelection.getClips();
    aliases = e.mods.isCommandDown() && e.mods.isShiftDown();
    copies = e.mods.isCommandDown();
    const auto many = clips.size() > 1;
    stepIsTheDrags = ! gesture.hasStep();
    gesture.beginStep (playlist.context, aliases  ? (many ? words::steps::makeAliases : words::steps::makeAlias)
                                         : copies ? (many ? words::steps::copyClips : words::steps::copyClip)
                                                  : (many ? words::steps::moveClips : words::steps::moveClip));
    setMovingClips (clips);
    return true;
}

bool Playlist::Gesture::MoveClips::move (const juce::MouseEvent& e)
{
    auto& projectContext = playlist.context;
    const auto& shownRows = playlist.rows;

    // The clips move by the grid's steps from where they were, so that a clip off the grid stays as far off it, and a drag to
    // another track alone moves none in time (TimelineEditor::snapMove()); they go together only as far as the earliest and the
    // latest can start within the song, so that they keep their distances at either end (keepClipsMoveInSong()). Near another
    // clip's start or end they go there instead, but for a drag to another track whose pointer only slipped sideways.
    const auto pointed = getBeatAt (e) - gesture.startBeat;
    auto delta = playlist.snapMove (anchorStart, pointed, e.mods);
    const auto onlyToAnotherTrack = delta == BeatDuration() && getRowAt (e) != gesture.startRow;
    const auto caught = onlyToAnotherTrack ? std::nullopt : findCaught (pointed, delta, e.mods);

    if (caught.has_value())
        delta = caught->delta;

    if (! moving.empty())
    {
        auto earliest = moving.front().start, latest = earliest;

        for (const auto& m : moving)
        {
            earliest = BeatPosition::min (earliest, m.start);
            latest = BeatPosition::max (latest, m.start);
        }

        delta = keepClipsMoveInSong (delta, earliest, latest);
    }

    playlist.showCaughtEdge (caught.has_value() && delta == caught->delta ? std::optional (caught->edge) : std::nullopt);

    // Up or down by whole rows, as long as every clip lands on a track that can hold it: not a folder or the master's
    // row, and of its kind (audio and notes don't share a track: model/arrangement/PlaylistModel.h, canPlaceClips()). Where
    // they can't go, they stay on the rows they can, and the hint bar says why. A clip in a collapsed folder has no row to go
    // from: with one among them they all move in time alone, each on its track.
    refusal.clear();

    if (std::any_of (moving.begin(), moving.end(), [] (const auto& m) { return m.row < 0; }))
    {
        if (const auto row = getRowAt (e); row >= 0 && row != gesture.startRow)
            refusal = words::inCollapsedFolder;
    }
    else if (const auto row = getRowAt (e); row >= 0 && gesture.startRow >= 0)
    {
        const auto offset = row - gesture.startRow;
        std::map<int, std::vector<ClipID>> byTarget;
        std::vector<ClipID> leaving;
        auto fits = true;

        // What leaves the tracks it is on: the clips moved, or a copy drag's copies once made; not the originals a copy drag
        // holds until then, which stay where they are (a copy of audio went beside notes, 2026-11-14).
        for (const auto& m : moving)
        {
            if (! originalsStay())
                leaving.push_back (m.clip);

            const auto target = m.row + offset;
            fits = fits && juce::isPositiveAndBelow (target, (int) shownRows.size());
            byTarget[target].push_back (m.clip);
        }

        for (const auto& [target, clips] : byTarget)
        {
            if (! fits)
                break;

            refusal = whyClipsCantGo (projectContext, shownRows[(size_t) target].track.id, clips, leaving);
            fits = refusal.isEmpty();
        }

        if (fits)
            rowOffset = offset;
    }

    // Copies are made as the drag first takes them somewhere: until then, nothing changes. Back where they began, they go
    // again, rather than lying on their originals, playing twice, until the mouse goes up (known bug 21 until 2026-11-14).
    if (copies && copying && delta == BeatDuration() && rowOffset == 0)
    {
        removeCopies();
        moved = {};
        return true;
    }

    if (copies && ! copying)
    {
        if (delta == BeatDuration() && rowOffset == 0)
            return true;

        copyMovingClips();
    }

    for (const auto& m : moving)
        if (m.row < 0)
            moveClip (projectContext, m.clip, m.start + delta, m.place.track);
        else if (const auto row = m.row + rowOffset; juce::isPositiveAndBelow (row, (int) shownRows.size()))
            moveClip (projectContext, m.clip, m.start + delta, shownRows[(size_t) row].track.id);

    moved = delta;
    return true;
}

void Playlist::Gesture::MoveClips::finish (const juce::MouseEvent& e)
{
    if (moved == BeatDuration() && rowOffset == 0)
    {
        endMoveThatWentNowhere (e.mods);
        return;
    }

    if (rowOffset != 0)
        return;

    // Clips moved or copied along their tracks take the automation under them, once, in the drag's undo step; clips moved to
    // other tracks leave it, as their devices are others.
    std::vector<ClipPlace> places;

    for (const auto& m : moving)
        places.push_back (m.place);

    moveAutomationWithClips (playlist.context, places, moved, copying);
    playlist.readLanesPoints(); // its own edit, shown at once
}

juce::String Playlist::Gesture::MoveClips::describe() const
{
    // Where the clip under the pointer starts now, and its track while clips move between tracks.
    const auto shown = getClip (playlist.context, clip);

    if (! shown.has_value())
        return {};

    const auto track = getTrackRow (playlist.context, shown->track);
    const auto place = playlist.describePlace (shown->range.getStart());

    if (track.has_value() && rowOffset != 0)
        return refusal.isEmpty() ? juce::String (words::readouts::startsAtOn (place, track->name))
                                 : juce::String (words::readouts::startsAtOnRefused (place, track->name, refusal));

    return refusal.isEmpty() ? juce::String (words::readouts::startsAt (place))
                             : juce::String (words::readouts::startsAtRefused (place, refusal));
}

std::optional<Playlist::Gesture::MoveClips::Caught> Playlist::Gesture::MoveClips::findCaught (BeatDuration pointed, BeatDuration onGrid,
                                                                                              juce::ModifierKeys mods) const
{
    if (! isClearOfPress (pointed))
        return {};

    // Its end where the pointer takes the clip, and where the grid does, not as far on as it is now: audio that keeps its speed
    // lasts more beats or fewer among tempo changes.
    const auto start = anchorStart + pointed, startOnGrid = anchorStart + onGrid;
    const auto endThere = getClipEndFrom (playlist.context, clip, start), endOnGrid = getClipEndFrom (playlist.context, clip, startOnGrid);

    if (! endThere.has_value() || ! endOnGrid.has_value())
        return {};

    // What moves with it doesn't count. The originals of copies do, before the copies are made as after, since they stay.
    const auto end = *endThere;
    std::vector<ClipID> clips;

    if (! originalsStay())
        for (const auto& m : moving)
            clips.push_back (m.clip);

    const auto atStart = playlist.findClipEdge (start, startOnGrid, clips, mods);
    const auto atEnd = playlist.findClipEdge (end, *endOnGrid, clips, mods);
    const auto away = [] (BeatPosition a, BeatPosition b) { return std::abs ((a - b).inBeats()); };

    if (atStart.has_value() && (! atEnd.has_value() || away (*atStart, start) <= away (*atEnd, end)))
        return Caught { *atStart, *atStart - anchorStart };

    if (atEnd.has_value())
        if (const auto from = getClipStartToEndAt (playlist.context, clip, *atEnd))
            return Caught { *atEnd, *from - anchorStart };

    return {};
}

void Playlist::Gesture::MoveClips::setMovingClips (const std::vector<ClipID>& clips)
{
    const auto anchor = getClip (playlist.context, clip);
    anchorStart = anchor.has_value() ? anchor->range.getStart() : gesture.startBeat;
    moving.clear();

    for (const auto id : clips)
        if (const auto m = getClip (playlist.context, id))
            moving.push_back ({ id, m->range.getStart(), playlist.getRowOf (m->track), { m->track, m->range } });
}

void Playlist::Gesture::MoveClips::copyMovingClips()
{
    // Copies of the clips where they are, which are what is selected and moves from here on.
    auto& songSelection = playlist.selection;
    std::vector<ClipID> clips;

    for (const auto& m : moving)
        clips.push_back (m.clip);

    const auto anchorIndex = (size_t) (std::find (clips.begin(), clips.end(), clip) - clips.begin());
    clipsBeforeCopies = songSelection.getClips();
    clips = copyClips (playlist.context, clips, aliases);
    clip = anchorIndex < clips.size() ? clips[anchorIndex] : ClipID();
    copying = true;

    songSelection.clear();

    for (const auto c : clips)
        songSelection.add (c);

    setMovingClips (clips);
}

void Playlist::Gesture::MoveClips::removeCopies()
{
    // In the drag's step, which a drag that ends where it began takes back whole; the originals move again from here on.
    auto& songSelection = playlist.selection;
    std::vector<ClipID> copied;

    for (const auto& m : moving)
        copied.push_back (m.clip);

    deleteClips (playlist.context, copied, false);
    copying = false;
    clip = pressed;
    songSelection.clear();

    for (const auto c : clipsBeforeCopies)
        songSelection.add (c);

    setMovingClips (clipsBeforeCopies);
}

void Playlist::Gesture::MoveClips::endMoveThatWentNowhere (const juce::ModifierKeys& mods)
{
    // The clips are where they began: a step the drag began is taken back, leaving nothing to undo or redo, and copies made
    // on the way go, which would lie on their originals and play twice.
    auto& songSelection = playlist.selection;

    if (stepIsTheDrags)
    {
        gesture.rollBack();
    }
    else if (copying)
    {
        std::vector<ClipID> copied;

        for (const auto& m : moving)
            copied.push_back (m.clip);

        deleteClips (playlist.context, copied, false);
    }

    if (copying)
    {
        songSelection.clear();

        for (const auto c : clipsBeforeCopies)
            songSelection.add (c);
    }

    // A Ctrl+click or a Shift+click whose pointer slipped still toggles the clip, as its click would. A plain press on a
    // selected clip that became a drag leaves the selection as it was: a drag by less than half a grid step moves nothing,
    // and isn't a click that selects the clip alone.
    if (waitedForClick && (mods.isCommandDown() || mods.isShiftDown()) && getClip (playlist.context, pressed).has_value())
    {
        songSelection.clear();

        for (const auto track : tracksBefore)
            songSelection.add (track);

        for (const auto c : clipsBefore)
            songSelection.add (c);

        for (const auto section : sectionsBefore)
            songSelection.add (section);

        playlist.clipClicked (pressed, mods);
    }
}

//==============================================================================
Playlist::Gesture::TrimClip::TrimClip (Playlist& p, bool trimsStart)
    : LanesDrag (p),
      clip (gesture.clip),
      atStart (trimsStart)
{
}

bool Playlist::Gesture::TrimClip::start (const juce::MouseEvent&)
{
    gesture.beginStep (playlist.context, atStart ? words::steps::trimStart : words::steps::trimEnd);
    return true;
}

bool Playlist::Gesture::TrimClip::move (const juce::MouseEvent& e)
{
    // On the grid, or on another clip's start or end near the pointer.
    const auto pointer = getBeatAt (e), onGrid = playlist.snap (pointer, e.mods);
    const auto edge =
        isClearOfPress (pointer - gesture.startBeat) ? playlist.findClipEdge (pointer, onGrid, { clip }, e.mods) : std::nullopt;
    const auto place = edge.value_or (onGrid);

    if (atStart)
        trimClipStart (playlist.context, clip, place);
    else
        trimClipEnd (playlist.context, clip, place);

    // Shown where the clip came as far: its audio, or what is in it, may end before.
    const auto shown = getClip (playlist.context, clip);
    const auto reached =
        shown.has_value() && std::abs (((atStart ? shown->range.getStart() : shown->range.getEnd()) - place).inBeats()) < 1.0e-6;
    playlist.showCaughtEdge (reached ? edge : std::nullopt);
    return true;
}

juce::String Playlist::Gesture::TrimClip::describe() const
{
    // The edge trimmed, with the clip's length.
    const auto shown = getClip (playlist.context, clip);

    if (! shown.has_value())
        return {};

    const auto start = shown->range.getStart(), end = shown->range.getEnd();
    return atStart ? juce::String (words::readouts::trimmedStart (playlist.describeSpan (start, end)))
                   : juce::String (words::readouts::trimmedEnd (playlist.describePlace (end), playlist.describeLength (start, end)));
}

//==============================================================================
Playlist::Gesture::FadeClip::FadeClip (Playlist& p, bool fadesIn)
    : LanesDrag (p),
      clip (gesture.clip),
      fadeIn (fadesIn)
{
}

bool Playlist::Gesture::FadeClip::start (const juce::MouseEvent&)
{
    gesture.beginStep (playlist.context, fadeIn ? words::steps::fadeIn : words::steps::fadeOut);
    return true;
}

bool Playlist::Gesture::FadeClip::move (const juce::MouseEvent& e)
{
    fadeClipTo (playlist.context, clip, fadeIn, getBeatAt (e));
    return true;
}

//==============================================================================
bool Playlist::Gesture::SelectRange::start (const juce::MouseEvent&)
{
    playlist.selection.clear();
    return true;
}

bool Playlist::Gesture::SelectRange::move (const juce::MouseEvent& e)
{
    // From where the drag started to the pointer, across the rows between them.
    const auto lastRow = (int) playlist.rows.size() - 1;
    const auto from = playlist.snap (gesture.startBeat, e.mods), to = playlist.snap (getBeatAt (e), e.mods);
    const auto rowAtPointer = getRowAt (e);
    const auto row = rowAtPointer >= 0 ? rowAtPointer : lastRow; // below the last row: up to it

    if (lastRow >= 0 && from != to)
        playlist.selectRange (from, to, gesture.startRow >= 0 ? gesture.startRow : lastRow, row);

    return true;
}

void Playlist::Gesture::SelectRange::finish (const juce::MouseEvent&)
{
    if (playlist.range.isEmpty() || ! playlist.getCommands().getKeymap().selectionLoops)
        return;

    playlist.loopSelectedRange(); // before the range's own message, which may come later

    if (startAtLoop (playlist.context))
        playlist.showPlayheadPut();
}

juce::String Playlist::Gesture::SelectRange::describe() const
{
    const auto& selected = playlist.shownRange;
    return selected.has_value()
               ? juce::String (words::readouts::selects (playlist.describeRange (selected->getStart(), selected->getEnd())))
               : juce::String();
}

//==============================================================================
Playlist::Gesture::DrawCrossfade::DrawCrossfade (Playlist& p, const CrossfadeSpot& where)
    : LanesDrag (p),
      spot (where)
{
}

bool Playlist::Gesture::DrawCrossfade::start (const juce::MouseEvent&)
{
    gesture.beginStep (playlist.context, words::steps::crossfade);
    return true;
}

bool Playlist::Gesture::DrawCrossfade::move (const juce::MouseEvent& e)
{
    setCrossfade (playlist.context, spot, getBeatAt (e));
    return true;
}

//==============================================================================
Playlist::Gesture::SlipClip::SlipClip (Playlist& p, ClipID slipped)
    : LanesDrag (p),
      clip (slipped),
      startOffset (getSlipOffset (p.context, slipped))
{
}

bool Playlist::Gesture::SlipClip::move (const juce::MouseEvent& e)
{
    // What is inside follows the mouse; the clip stays where it is.
    slipClip (playlist.context, clip, startOffset, playlist.snap (gesture.startBeat, e.mods), playlist.snap (getBeatAt (e), e.mods));
    return true;
}

//==============================================================================
Playlist::Gesture::PaintClips::PaintClips (Playlist& p, BeatPosition nextStart)
    : LanesDrag (p),
      nextPaintStart (nextStart)
{
}

bool Playlist::Gesture::PaintClips::move (const juce::MouseEvent& e)
{
    const auto beat = getBeatAt (e);

    while (beat >= nextPaintStart)
    {
        const auto placed = getClip (playlist.context, playlist.placeClip (gesture.startRow, nextPaintStart, false));

        if (! placed.has_value())
            break;

        playlist.selection.add (placed->id);
        nextPaintStart = placed->range.getEnd();
    }

    return true;
}

//==============================================================================
Playlist::Gesture::MuteOrDeleteClips::MuteOrDeleteClips (Playlist& p, bool deletes)
    : LanesDrag (p),
      deleteThem (deletes)
{
}

bool Playlist::Gesture::MuteOrDeleteClips::move (const juce::MouseEvent& e)
{
    const auto* hit = playlist.getClipAt (e.getPosition());

    // Each clip once per drag, however long the mouse stays on it.
    if (hit == nullptr || ! passed.doOnce (hit->id))
        return true;

    if (deleteThem)
        deleteClips (playlist.context, { hit->id }, false);
    else
        toggleClipsMuted (playlist.context, { hit->id });

    return true;
}

//==============================================================================
bool Playlist::Gesture::SelectClips::start (const juce::MouseEvent& e)
{
    if (e.mods.isCommandDown())
        clipsBefore = playlist.selection.getClips();

    return true;
}

bool Playlist::Gesture::SelectClips::move (const juce::MouseEvent& e)
{
    auto& songSelection = playlist.selection;
    playlist.rubberBand = juce::Rectangle<int> (getStart(), e.getPosition());
    playlist.range.clear();
    playlist.readRange(); // shown at once
    songSelection.clear();

    if (e.mods.isCommandDown())
        for (const auto c : clipsBefore)
            songSelection.add (c);

    // Every clip there, those scrolled out of view too.
    for (const auto& shown : playlist.shownClips)
        if (playlist.getClipBounds (shown).intersects (playlist.rubberBand))
            songSelection.add (shown.id);

    playlist.lanes->repaint();
    return true;
}

//==============================================================================
bool Playlist::Gesture::ZoomToRange::move (const juce::MouseEvent& e)
{
    playlist.rubberBand = juce::Rectangle<int> (getStart(), e.getPosition()).withY (0).withHeight (playlist.lanes->getHeight());
    playlist.lanes->repaint();
    return true;
}

void Playlist::Gesture::ZoomToRange::finish (const juce::MouseEvent&)
{
    // Zoom to the dragged time.
    const auto& band = playlist.rubberBand;

    if (band.getWidth() <= TimelineGesture::dragThreshold)
        return;

    playlist.rememberZoom(); // for Zoom Back
    playlist.zoomTo ({ playlist.getView().xToBeat (band.getX()), playlist.getView().xToBeat (band.getRight()) });
}

//==============================================================================
Playlist::Gesture::PanView::PanView (Playlist& p)
    : LanesDrag (p),
      viewStart (p.getView().start)
{
}

bool Playlist::Gesture::PanView::move (const juce::MouseEvent& e)
{
    // The song moves with the pointer, sideways and up and down; while it plays, following pauses, as a scroll pauses it. At
    // the display's next frame, straight there (TimelineEditor::scrollViewTo()): what is held stays under the pointer.
    playlist.pauseFollowing();
    playlist.scrollViewTo (viewStart - BeatDuration::fromBeats (e.getDistanceFromDragStartX() / playlist.getView().pixelsPerBeat), false);
    playlist.scrollRowsTo (gesture.startScrollY - e.getDistanceFromDragStartY());
    return true;
}

void Playlist::Gesture::PanView::cancel()
{
    playlist.setViewStart (viewStart);
    playlist.setScrollY (gesture.startScrollY);
}
} // namespace phazite::ui
