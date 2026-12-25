// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Arrangement.h"
#include "internal/Clips.h"
#include "internal/Sections.h"
#include "internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/chords/internal/Chords.h"
#include "model/commands/internal/Undo.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-arrangement.h>

#include <algorithm>
#include <initializer_list>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    // Positions this close count as the same: rounding between beats and seconds leaves differences this small.
    const auto tinyBeats = BeatDuration::fromBeats (1.0e-6);

    void splitContentAt (Song& song, BeatPosition beat)
    {
        splitClips (song, getAllClips (song), beat);
    }

    // Where a clip starts for an edit that has split the clips at its edges (splitContentAt()) to move what lies after one:
    // its start, or the edge it starts just before, where Split left it whole, as what lies of it before the edge is too
    // short for a clip (Clips.h: isLongEnoughForClip()). It goes with what is after the edge, where the rest of it is.
    BeatPosition getStartAmong (const Song& song, const ClipValue& clip, std::initializer_list<BeatPosition> edges)
    {
        const auto range = getLiveClipRange (song, clip);
        auto start = clip.start;

        // The last such edge, where it lies across several: the rest of it is after that one.
        for (const auto edge : edges)
            if (range.getStart() < edge && edge < range.getEnd() && ! isLongEnoughForClip (song, clip, range.getStart(), edge))
                start = BeatPosition::max (start, edge);

        return start;
    }

    // Whether a clip lies in a range whose edges the clips were split at: wholly, or but for what Split left of it past an
    // edge, too short for a clip.
    bool liesIn (const Song& song, const ClipValue& clip, BeatRange clipRange, BeatRange range)
    {
        if (clipRange.getStart() >= range.getStart() - tinyBeats && clipRange.getEnd() <= range.getEnd() + tinyBeats)
            return true;

        return clipRange.overlaps (range) && ! isLongEnoughForClip (song, clip, clipRange.getStart(), range.getStart())
               && ! isLongEnoughForClip (song, clip, range.getEnd(), clipRange.getEnd());
    }

    // Whether the song holds anything after a beat: a clip, a section or a chord of the lane's that ends later.
    bool goesOnAfter (const Song& song, BeatPosition beat)
    {
        const auto chords = getLaneChords (song);
        return getClipsEnd (song) > beat + tinyBeats || getSectionsEnd (song) > beat + tinyBeats
               || std::any_of (chords.begin(), chords.end(),
                               [beat] (const PlacedChord& chord) { return chord.range.getEnd() > beat + tinyBeats; });
    }

    // Moves a clip of the song later on its track (earlier if negative), playing what it did.
    void moveLater (Song& song, ClipID clip, BeatDuration beats)
    {
        if (const auto value = getClipValue (song, clip))
            moveClipStart (song, clip, value->start + beats);
    }
} // namespace

//==============================================================================
void insertTime (Song& song, BeatPosition at, BeatDuration length)
{
    if (length <= BeatDuration())
        return;

    // Split what crosses the time, then move every clip from it on (one left whole that starts just before it too:
    // getStartAmong()): clips move before the tempo changes after them, since they follow the beat.
    splitContentAt (song, at);

    for (const auto clip : getAllClips (song))
        if (const auto value = getClipValue (song, clip); value.has_value() && getStartAmong (song, *value, { at }) >= at - tinyBeats)
            moveLater (song, clip, length);

    insertAutomationTime (song, at, length);
    insertSectionTime (song, at, length);
    insertLaneTime (song, at, length);
    insertTempoMapTime (song, at, length);
}

void removeTime (Song& song, BeatRange range)
{
    if (range.getLength() <= tinyBeats)
        return;

    for (const auto track : getTrackIDs (song))
    {
        clearClipsIn (song, track, range); // trims and splits the clips that reach into it

        // Tiny pieces that rounding leaves behind go too: those shorter than a tenth of a millisecond.
        for (const auto clip : getClips (song, track))
            if (toSeconds (song, getClipRange (song, clip).getEnd()) - toSeconds (song, getClipRange (song, clip).getStart()) < 0.0001)
                deleteClips (song, { clip }, false);

        for (const auto clip : getClips (song, track))
            if (getClipRange (song, clip).getStart() > range.getCentre())
                moveLater (song, clip, BeatDuration::fromBeats (-range.getLength().inBeats()));
    }

    removeAutomationTime (song, range);
    removeSectionTime (song, range);
    removeLaneTime (song, range);

    // Tempo changes last, after what is placed on them.
    removeTempoMapTime (song, range);
}

void moveTime (Song& song, BeatRange range, BeatPosition destination)
{
    const auto start = range.getStart(), end = range.getEnd();
    const auto length = range.getLength();
    const auto later = destination >= end - tinyBeats;

    if (length <= tinyBeats || (destination > start + tinyBeats && destination < end - tinyBeats))
        return; // nothing to move, or a destination inside the range

    if (std::abs ((destination - (later ? end : start)).inBeats()) < tinyBeats.inBeats())
        return; // already there

    // What changes is the stretch from the range to the destination: the range moves to the far end of
    // it, and what lies between moves the other way, by the range's length.
    const auto changedStart = later ? start : destination;
    const auto changedEnd = later ? destination : end;
    const auto rangeShift = later ? destination - end : destination - start;
    const auto otherShift = later ? BeatDuration() - length : length;

    const auto isInChanged = [=] (BeatPosition beat) { return beat >= changedStart - tinyBeats && beat < changedEnd - tinyBeats; };
    const auto isInRange = [=] (BeatPosition beat) { return beat >= start - tinyBeats && beat < end - tinyBeats; };
    const auto newPosition = [=] (BeatPosition beat) { return beat + (isInRange (beat) ? rangeShift : otherShift); };

    // The time signatures go with the music, in a song that has several.
    const auto signatures = getTimeSignaturesMoved (song, range, destination, goesOnAfter (song, changedEnd));

    // Each clip then lies wholly in the range, between it and the destination, or outside both; but for one left whole
    // across an edge, too little of it on one side for a clip, which goes by where the rest of it is (getStartAmong()).
    for (const auto beat : { start, end, destination })
        splitContentAt (song, beat);

    // Where everything goes is worked out before anything moves, so nothing moves twice.
    struct ClipMove
    {
        ClipID clip;
        TrackID track;
        BeatPosition start;
    };

    std::vector<ClipMove> moves;

    for (const auto& clip : getClipValues (song))
        if (const auto from = getStartAmong (song, clip, { start, end, destination }); isInChanged (from))
            moves.push_back ({ clip.id, clip.track, clip.start + (newPosition (from) - from) });

    // Automation keeps its shape where the edges are; the points in the stretch are put back where their beats go.
    addAutomationEdges (song, { start, end, destination });
    const BeatRange changed (changedStart, changedEnd);
    auto points = getAutomationPointsIn (song, changed);

    for (const auto& move : moves)
        moveClip (song, move.clip, move.start, move.track);

    for (auto& [parameter, point] : points)
        point.beat = newPosition (point.beat);

    removeAutomationPointsIn (song, changed);
    addAutomationPoints (song, points);

    moveSectionTime (song, range, destination);
    moveLaneTime (song, range, destination);
    setTimeSignatureChanges (song, signatures);
}

void copyTime (Song& song, BeatRange range, BeatPosition destination, bool asAliases)
{
    const auto start = range.getStart(), end = range.getEnd();
    const auto length = range.getLength();

    if (length <= tinyBeats || (destination > start + tinyBeats && destination < end - tinyBeats))
        return;

    splitContentAt (song, start);
    splitContentAt (song, end);

    // What lies in the range, by how far into it each thing starts.
    struct Source
    {
        ClipID clip;
        TrackID track;
        BeatDuration offset;
    };

    std::vector<Source> sources;

    for (const auto& clip : getClipValues (song))
        if (const auto clipRange = getLiveClipRange (song, clip); liesIn (song, clip, clipRange, range))
            sources.push_back ({ clip.id, clip.track, clipRange.getStart() - start });

    addAutomationEdges (song, { start, end, destination });
    auto points = getAutomationPointsIn (song, range);
    const auto sections = copySections (song, range);
    const auto chords = copyLaneChords (song, range);
    const auto signatures = getTimeSignaturesCopied (song, range, destination, goesOnAfter (song, destination));

    insertTime (song, destination, length);
    setTimeSignatureChanges (song, signatures);
    pasteSections (song, sections, destination);
    pasteLaneChords (song, chords, destination);

    for (const auto& source : sources)
        if (const auto copies = copyClips (song, { source.clip }, asAliases); ! copies.empty())
            moveClip (song, copies.front(), destination + source.offset, source.track);

    for (auto& [parameter, point] : points)
        point.beat = destination + (point.beat - start);

    addAutomationPoints (song, points);
}

void completeBarBefore (Song& song, BeatPosition change)
{
    const auto missing = getTimeMissingBefore (song, change);

    if (missing <= tinyBeats)
        return;

    const UndoStep step (song, words::steps::completeBar);
    insertTime (song, change, missing);
}
} // namespace phazite
