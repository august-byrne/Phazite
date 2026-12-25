// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlaylistModel.h"
#include "internal/AudioClips.h"
#include "internal/AudioWork.h"
#include "internal/Clips.h"
#include "internal/Import.h"
#include "internal/Sections.h"
#include "internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksOutside.h"
#include "model/base/internal/TracksValue.h"
#include "model/chords/internal/Chords.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/NoteElements.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-arrangement.h>
#include <algorithm>
#include <numeric>
#include <optional>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    SongSection makeSongSection (const Section& section)
    {
        return { section.id, section.name, section.range, section.colour, section.tip, section.energy };
    }

    // A track of the song's that holds clips (Schema.h: trackKind): a track, not a folder or the master.
    bool holdsClips (const Song& song, TrackID id)
    {
        return getTrackKind (song, id) == TrackValue::Kind::track;
    }

    // Whether a track in a folder, at any depth, holds clips: a look for each until the first that does.
    bool hasClipsInside (const Song& song, TrackID folder)
    {
        const auto* list = getTracksValue (song).findList (folder);
        return list != nullptr
               && std::any_of (list->begin(), list->end(),
                               [&song] (TrackID id) { return hasClips (song, id) || hasClipsInside (song, id); });
    }

    // A track's row; its color is its row's in the palette unless it has its own. The master's is gray. Without the colors
    // of the folders it is in, which getPlaylistRows() knows from the folders before it. The track found once (one look in
    // the tracks' area: Tracks.h, findTrack()), its fields read from its value, its folders by their IDs up the area's map,
    // its view and its frozen switch by a look in their values (Tracks.h: getTrackView(), getTrackSwitches()): a row is made
    // at every paint of the audio clip editor and every event of a drag.
    TrackRow makeRow (const Song& song, TrackID id, int index)
    {
        TrackRow row;
        row.id = id;
        const auto track = findTrack (song, id);

        if (! track)
            return row;

        const auto view = getTrackView (song, id);
        row.collapsed = view.collapsed.value_or (false); // the master's: its lanes are thin rows

        if (track->isMaster())
        {
            row.name = words::names::master;
            row.colour = TrackColourKey::gray;
            row.kind = TrackType::master;
            return row;
        }

        row.name = getTrackName (song, *track);
        row.colour = getTrackColour (track->colour, index);
        row.kind = track->isFolder() ? TrackType::folder : TrackType::track;
        const auto& tracks = getTracksValue (song);

        for (const auto* folder = tracks.tracks.find (track->parent.getRaw()); folder != nullptr;
             folder = tracks.tracks.find (folder->parent.getRaw()))
            ++row.depth;

        const auto kind = track->kind;

        row.pinned = view.pinned.value_or (false);
        row.savedHeight = view.height;
        row.hasInstrument = kind != TrackValue::Kind::folder && hasInstrument (song, id);
        row.takesInOnly = takesInOnly (song, *track);
        row.hasClipsInside = kind == TrackValue::Kind::folder && hasClipsInside (song, id);
        row.frozen = getTrackSwitches (song).frozen.find (id.getRaw()) != nullptr;
        return row;
    }

    ClipInfo makeInfo (const Song& song, const ClipValue& clip)
    {
        ClipInfo info;
        info.id = clip.id;
        info.track = clip.track;
        info.kind = clip.isAudio() ? ClipType::audio : ClipType::midi;
        info.name = getClipName (song, clip);
        const auto trackName = getTrackName (song, info.track);
        info.namedAfterTrack = info.name == trackName;
        info.namedLikeTrack = areNamesAlike (info.name, trackName);
        info.range = getLiveClipRange (song, clip);
        info.muted = clip.muted;
        info.linked = clip.link != 0;

        if (clip.isAudio())
        {
            // Its fades as they play, as parts of its length.
            const auto position = getPlayedPosition (song, clip.id);

            if (const auto length = position.end - position.start; length > 0.0)
            {
                const auto [fadeIn, fadeOut] = getFittedFades (song, clip.id);
                info.fadeIn = fadeIn / length;
                info.fadeOut = fadeOut / length;
            }

            info.fadeInCurve = getFadeCurve (clip.fadeIn);
            info.fadeOutCurve = getFadeCurve (clip.fadeOut);
            info.followsTempo = clip.sound.tempo > 0.0;

            if (clip.takes > 1)
            {
                info.takes = clip.takes;
                info.take = clip.take;
            }
        }

        return info;
    }

    // Whether two audio clips, the second starting and ending later, overlap only where the first fades out and the
    // second fades in: a crossfade. Their fades are parts of their lengths, so with a little leeway for rounding.
    bool isCrossfade (const ClipInfo& first, const ClipInfo& second)
    {
        if (first.kind != ClipType::audio || second.kind != ClipType::audio || second.range.getStart() <= first.range.getStart()
            || second.range.getEnd() <= first.range.getEnd())
            return false;

        const auto overlap = (first.range.getEnd() - second.range.getStart()).inBeats();
        const auto leeway = 1.0e-6 + overlap * 1.0e-3;
        return first.fadeOut * first.range.getLength().inBeats() + leeway >= overlap
               && second.fadeIn * second.range.getLength().inBeats() + leeway >= overlap;
    }
} // namespace

//==============================================================================
std::vector<TrackRow> getPlaylistRows (const ProjectContext& context)
{
    std::vector<TrackRow> rows;
    auto* song = findSong (context);

    if (song == nullptr)
        return rows;

    const auto ids = getTrackIDs (*song);
    std::vector<TrackColourKey> folders; // the colours of the folders the row goes in, by depth: each folder comes before its tracks

    for (size_t i = 0; i < ids.size(); ++i)
    {
        if (isHiddenInCollapsedFolder (*song, ids[i]))
            continue;

        auto row = makeRow (*song, ids[i], (int) i);
        folders.resize ((size_t) row.depth);
        row.folderColours = folders;

        if (row.kind == TrackType::folder)
            folders.push_back (row.colour);

        rows.push_back (std::move (row));
    }

    return rows;
}

std::optional<TrackRow> getTrackRow (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (song == nullptr || ! hasTrack (*song, id))
        return {};

    const auto indexOf = [song] (TrackID track) { return getTrackPlace (*song, track).index; };
    auto row = makeRow (*song, id, indexOf (id));

    for (auto folder = getParentFolder (*song, id); folder.isValid(); folder = getParentFolder (*song, folder))
        row.folderColours.insert (row.folderColours.begin(), getTrackColour (*song, folder, indexOf (folder)));

    return row;
}

std::optional<TrackRow> getMasterRow (const ProjectContext& context)
{
    auto* song = findSong (context);
    const auto master = song != nullptr ? getMasterID (*song) : TrackID();

    if (! master.isValid() || getLanes (*song, master).empty())
        return {};

    return makeRow (*song, master, -1);
}

std::vector<TrackID> getAllPlaylistTracks (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getTrackIDs (*song) : std::vector<TrackID>();
}

bool takesInOnly (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && takesInOnly (*song, id);
}

bool hasClipsInside (const ProjectContext& context, TrackID folder)
{
    auto* song = findSong (context);
    return song != nullptr && hasClipsInside (*song, folder);
}

bool isInside (const ProjectContext& context, TrackID track, TrackID folder)
{
    auto* song = findSong (context);

    if (song == nullptr || track == folder || ! hasTrack (*song, folder))
        return false;

    for (auto parent = getParentFolder (*song, track); parent.isValid(); parent = getParentFolder (*song, parent))
        if (parent == folder)
            return true;

    return false;
}

FolderSummary getFolderSummary (const ProjectContext& context, TrackID folder)
{
    FolderSummary summary;
    auto* song = findSong (context);

    if (song == nullptr || ! hasTrack (*song, folder))
        return summary;

    for (const auto id : getAllPlaylistTracks (context))
    {
        if (! isInside (context, id, folder) || ! canHoldClips (context, id) || takesInOnly (*song, id))
            continue;

        const auto colour = getTrackRow (context, id).value_or (TrackRow()).colour;

        for (const auto& clip : getClips (context, id))
            summary.clips.push_back ({ clip.range, colour, summary.lanes, clip.muted });

        ++summary.lanes;
    }

    return summary;
}

void setCollapsed (ProjectContext& context, TrackID id, bool collapsed)
{
    if (auto* song = findSong (context))
        setCollapsed (*song, id, collapsed);
}

void setSavedTrackHeight (ProjectContext& context, TrackID id, int height)
{
    if (auto* song = findSong (context))
        setSavedTrackHeight (*song, id, height);
}

bool isAnyRowExpanded (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr && isAnyRowExpanded (*song);
}

void renameTrack (ProjectContext& context, TrackID id, const juce::String& name)
{
    if (auto* song = findSong (context))
        renameTrack (*song, id, name);
}

void setTrackColours (ProjectContext& context, const std::vector<TrackID>& ids, TrackColourKey colour)
{
    if (auto* song = findSong (context))
        setTrackColours (*song, ids, colour);
}

bool canMoveTracksTo (const ProjectContext& context, const std::vector<TrackID>& moving, TrackID target, TrackDrop drop)
{
    auto* song = findSong (context);
    return song != nullptr && canMoveTracksTo (*song, moving, target, drop);
}

void moveTracksTo (ProjectContext& context, const std::vector<TrackID>& moving, TrackID target, TrackDrop drop)
{
    if (auto* song = findSong (context))
        moveTracksTo (*song, moving, target, drop);
}

TrackID addTrackAtEnd (ProjectContext& context, bool folder)
{
    auto* song = findSong (context);
    return song != nullptr ? addTrackAtEnd (*song, folder, &getSelection (context)) : TrackID();
}

//==============================================================================
bool ClipInfo::operator== (const ClipInfo& other) const noexcept
{
    return id == other.id && track == other.track && kind == other.kind && name == other.name && namedAfterTrack == other.namedAfterTrack
           && namedLikeTrack == other.namedLikeTrack && range == other.range && muted == other.muted && linked == other.linked
           && followsTempo == other.followsTempo && takes == other.takes && take == other.take && juce::exactlyEqual (fadeIn, other.fadeIn)
           && juce::exactlyEqual (fadeOut, other.fadeOut) && fadeInCurve == other.fadeInCurve && fadeOutCurve == other.fadeOutCurve;
}

std::vector<ClipInfo> getClips (const ProjectContext& context, TrackID id)
{
    std::vector<ClipInfo> clips;
    auto* song = findSong (context);

    if (song != nullptr && holdsClips (*song, id))
        for (const auto& clip : getClipValues (*song, id))
            clips.push_back (makeInfo (*song, clip));

    // From the earliest, whatever order the track's element holds them in.
    std::stable_sort (clips.begin(), clips.end(),
                      [] (const ClipInfo& a, const ClipInfo& b) { return a.range.getStart() < b.range.getStart(); });
    return clips;
}

std::optional<ClipInfo> getClip (const ProjectContext& context, ClipID id)
{
    if (auto* song = findSong (context))
        if (const auto clip = getClipValue (*song, id))
            return makeInfo (*song, *clip);

    return {};
}

std::vector<ClipID> getLinkedClips (const ProjectContext& context, ClipID id)
{
    auto* song = findSong (context);
    return song != nullptr ? getAliasClips (*song, id) : std::vector<ClipID>();
}

juce::String whyClipsCantGo (const ProjectContext& context, TrackID id, const std::vector<ClipID>& clips,
                             const std::vector<ClipID>& leaving)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return {};

    if (! holdsClips (*song, id))
    {
        const auto kind = getTrackKind (*song, id);
        return kind == TrackValue::Kind::master   ? words::noClips::onMaster
               : kind == TrackValue::Kind::folder ? words::noClips::onFolder
                                                  : words::noClips::onRow;
    }

    auto anyMidi = false, anyAudio = false;

    for (const auto clip : clips)
    {
        anyMidi = anyMidi || isMidiClip (*song, clip);
        anyAudio = anyAudio || isAudioClip (*song, clip);
    }

    if (anyMidi && anyAudio)
        return words::noClips::audioAndNotes;

    if (anyMidi && ! canTrackHold (*song, id, true, leaving))
        return words::noClips::notesOnAudio;

    if (anyAudio && ! canTrackHold (*song, id, false, leaving))
        return hasInstrument (*song, id) ? words::noClips::audioWithInstrument : words::noClips::audioOnNotes;

    return {};
}

bool canPlaceClips (const ProjectContext& context, TrackID id, const std::vector<ClipID>& clips, const std::vector<ClipID>& leaving)
{
    auto* song = findSong (context);
    return song != nullptr && holdsClips (*song, id) && whyClipsCantGo (context, id, clips, leaving).isEmpty();
}

bool canHoldClips (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);
    return song != nullptr && holdsClips (*song, id);
}

std::vector<ClipSubRow> getClipSubRows (const std::vector<ClipInfo>& clips)
{
    const auto count = clips.size();
    std::vector<ClipSubRow> subRows (count);

    // The clips each one overlaps, which can't share its sub-row: those that start after it, up to its end. Clips that
    // overlap by less than a thousandth of a beat only touch: a loop as long as its beats ends there, however its
    // length from its audio rounds, and a copy of it placed on its end doesn't overlap it.
    constexpr auto touching = BeatDuration::fromBeats (1.0e-3);
    std::vector<size_t> byStart (count);
    std::iota (byStart.begin(), byStart.end(), size_t());
    std::stable_sort (byStart.begin(), byStart.end(),
                      [&clips] (size_t a, size_t b) { return clips[a].range.getStart() < clips[b].range.getStart(); });
    std::vector<std::vector<size_t>> overlapping (count);

    for (size_t i = 0; i < count; ++i)
    {
        const auto& first = clips[byStart[i]];
        const auto end = first.range.getEnd() - touching;

        for (auto j = i + 1; j < count && clips[byStart[j]].range.getStart() < end; ++j)
        {
            if (const auto& second = clips[byStart[j]]; ! second.range.isEmpty() && ! isCrossfade (first, second))
            {
                overlapping[byStart[i]].push_back (byStart[j]);
                overlapping[byStart[j]].push_back (byStart[i]);
            }
        }
    }

    // The oldest first, each in the highest sub-row that none of the clips it overlaps took before it.
    std::vector<size_t> byAge (count);
    std::iota (byAge.begin(), byAge.end(), size_t());
    std::sort (byAge.begin(), byAge.end(), [&clips] (size_t a, size_t b) { return clips[a].id < clips[b].id; });
    std::vector<int> index (count, -1);

    for (const auto i : byAge)
    {
        std::vector<bool> taken;

        for (const auto other : overlapping[i])
        {
            if (const auto otherIndex = index[other]; otherIndex >= 0)
            {
                taken.resize (std::max (taken.size(), (size_t) otherIndex + 1));
                taken[(size_t) otherIndex] = true;
            }
        }

        index[i] = (int) (std::find (taken.begin(), taken.end(), false) - taken.begin());
    }

    // Clips that overlap, directly or through others, share the row out into as many sub-rows as they take.
    std::vector<bool> reached (count, false);

    for (size_t i = 0; i < count; ++i)
    {
        if (reached[i])
            continue;

        std::vector<size_t> group { i };
        reached[i] = true;
        auto taken = 0;

        for (size_t member = 0; member < group.size(); ++member)
        {
            taken = std::max (taken, index[group[member]] + 1);

            for (const auto other : overlapping[group[member]])
            {
                if (! reached[other])
                {
                    reached[other] = true;
                    group.push_back (other);
                }
            }
        }

        for (const auto member : group)
            subRows[member] = { index[member], taken };
    }

    return subRows;
}

float getFadeGain (FadeCurve curve, float alpha)
{
    return engine::getFadeGain (toEngineFade (curve), alpha);
}

std::vector<NoteShape> getNoteShapes (const ProjectContext& context, ClipID id)
{
    std::vector<NoteShape> shapes;
    auto* song = findSong (context);
    const auto clip = song != nullptr ? getClipValue (*song, id) : std::nullopt;

    if (! clip.has_value() || ! clip->isMidi())
        return shapes;

    // The notes are in the clip's content, which can start before the clip does.
    const auto contentOffset = -clip->offset.inBeats();

    forEachNote (getClipNotesValue (*song, id),
                 [&] (const NoteValues& note)
                 {
                     const auto start = contentOffset + note.start.inBeats();
                     shapes.push_back ({ note.pitch, start, start + note.length.inBeats() });
                 });

    return shapes;
}

//==============================================================================
ClipID placeClip (ProjectContext& context, TrackID trackID, BeatPosition start, ClipID lastUsed)
{
    auto* song = findSong (context);
    return song != nullptr && holdsClips (*song, trackID) ? placeClip (*song, trackID, start, lastUsed) : ClipID();
}

void moveClip (ProjectContext& context, ClipID id, BeatPosition start, TrackID trackID)
{
    if (auto* song = findSong (context); song != nullptr && holdsClips (*song, trackID))
        moveClip (*song, id, start, trackID);
}

std::optional<BeatPosition> getClipEndFrom (const ProjectContext& context, ClipID id, BeatPosition start)
{
    const auto* song = findSong (context);
    return song != nullptr ? getClipEndFrom (*song, id, start) : std::nullopt;
}

std::optional<BeatPosition> getClipStartToEndAt (const ProjectContext& context, ClipID id, BeatPosition end)
{
    const auto* song = findSong (context);
    return song != nullptr ? getClipStartToEndAt (*song, id, end) : std::nullopt;
}

BeatDuration keepClipsMoveInSong (BeatDuration distance, BeatPosition earliestStart, BeatPosition latestStart)
{
    // Within a clip's start's range (Schema.h: clipStart; SongText.h: keepDistanceDescribed()).
    return keepDistanceDescribed (distance, earliestStart, latestStart, schema::clipStart);
}

void trimClipStart (ProjectContext& context, ClipID id, BeatPosition start)
{
    if (auto* song = findSong (context))
        trimClipStart (*song, id, start);
}

void trimClipEnd (ProjectContext& context, ClipID id, BeatPosition end)
{
    if (auto* song = findSong (context))
        trimClipEnd (*song, id, end);
}

void fadeClipTo (ProjectContext& context, ClipID id, bool fadeIn, BeatPosition at)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isAudioClip (*song, id))
        return;

    const auto time = toSeconds (*song, at);
    const auto position = getPlayedPosition (*song, id);
    setClipFade (*song, id, fadeIn, fadeIn ? time - position.start : position.end - time);
}

double getClipFadeSeconds (const ProjectContext& context, ClipID id, bool fadeIn)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isAudioClip (*song, id))
        return 0.0;

    const auto [in, out] = getFittedFades (*song, id);
    return fadeIn ? in : out;
}

void setFadeCurve (ProjectContext& context, ClipID id, bool fadeIn, FadeCurve curve)
{
    if (auto* song = findSong (context))
        setFadeCurve (*song, id, fadeIn, curve);
}

double getSlipOffset (const ProjectContext& context, ClipID id)
{
    auto* song = findSong (context);
    return song != nullptr && getClipTrack (*song, id).isValid() ? getClipStartOffset (*song, id) : 0.0;
}

void slipClip (ProjectContext& context, ClipID id, double startOffset, BeatPosition from, BeatPosition to)
{
    if (auto* song = findSong (context))
        slipClip (*song, id, startOffset, toSeconds (*song, to) - toSeconds (*song, from));
}

std::vector<ClipID> splitClips (ProjectContext& context, const std::vector<ClipID>& ids, BeatPosition at)
{
    auto* song = findSong (context);
    return song != nullptr ? splitClips (*song, ids, at) : std::vector<ClipID>();
}

std::vector<ClipID> copyClips (ProjectContext& context, const std::vector<ClipID>& ids, bool asAliases)
{
    auto* song = findSong (context);
    return song != nullptr ? copyClips (*song, ids, asAliases) : std::vector<ClipID>();
}

void deleteClips (ProjectContext& context, const std::vector<ClipID>& ids, bool closeGap)
{
    if (auto* song = findSong (context))
        deleteClips (*song, ids, closeGap);
}

void toggleClipsMuted (ProjectContext& context, const std::vector<ClipID>& ids)
{
    if (auto* song = findSong (context))
        toggleClipsMuted (*song, ids);
}

void nudgeClips (ProjectContext& context, const std::vector<ClipID>& ids, BeatDuration step)
{
    if (auto* song = findSong (context))
        nudgeClips (*song, ids, step);
}

void quantizeClips (ProjectContext& context, const std::vector<ClipID>& ids, const GridLines& grid)
{
    if (auto* song = findSong (context))
        quantizeClips (*song, ids, grid);
}

void renameClips (ProjectContext& context, const std::vector<ClipID>& ids, const juce::String& name)
{
    if (auto* song = findSong (context))
        renameClips (*song, ids, name);
}

void moveAutomationWithClips (ProjectContext& context, const std::vector<ClipPlace>& places, BeatDuration distance, bool copied)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return;

    std::vector<AutomationStretch> stretches;

    for (const auto& place : places)
        if (hasTrack (*song, place.track))
            stretches.push_back ({ place.track, place.range });

    moveAutomation (*song, stretches, distance, copied);
}

ClipID addMidiClipAt (ProjectContext& context, TrackID trackID, BeatPosition start)
{
    auto* song = findSong (context);
    return song != nullptr && holdsClips (*song, trackID) ? addMidiClipAt (*song, trackID, start, &getSelection (context)) : ClipID();
}

std::vector<CrossfadeSpot> getCrossfadeSpots (const ProjectContext& context, TrackID trackID, BeatDuration gap)
{
    std::vector<CrossfadeSpot> spots;
    auto* song = findSong (context);

    if (song == nullptr || ! holdsClips (*song, trackID))
        return spots;

    // Where each audio clip plays, worked out once: it reads the clip's file and the song's tempo, which every pair of clips
    // asked again made a mouse move over a track of a dozen clips take a frame's time (docs/archive/performance-audit.md, section 16).
    struct Placed
    {
        ClipID id;
        PlayedPosition position;
        BeatPosition start, end;
    };

    std::vector<Placed> audio;

    for (const auto& clip : getClipValues (*song, trackID))
    {
        if (clip.isAudio())
        {
            const auto position = getPlayedPosition (*song, clip.id);
            audio.push_back ({ clip.id, position, toBeats (*song, position.start), toBeats (*song, position.end) });
        }
    }

    for (const auto& first : audio)
    {
        for (const auto& second : audio)
        {
            // The second starts after the first, where it ends or inside it (a crossfade already), and ends later.
            const auto &one = first.position, &two = second.position;

            if (first.id == second.id || two.start <= one.start || two.end <= one.end || second.start > first.end + gap)
                continue;

            spots.push_back ({ first.id, second.id, toBeats (*song, (one.end + two.start) / 2.0) });
        }
    }

    return spots;
}

void setCrossfade (ProjectContext& context, const CrossfadeSpot& spot, BeatPosition pointer)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isAudioClip (*song, spot.first) || ! isAudioClip (*song, spot.second))
        return;

    // As long as twice the distance from the boundary to the pointer: the boundary stays in the middle.
    const auto boundary = toSeconds (*song, spot.boundary);
    const auto distance = toSeconds (*song, pointer) - boundary;
    setCrossfade (*song, spot.first, spot.second, boundary, 2.0 * std::abs (distance));
}

//==============================================================================
bool canImport (const ProjectContext& context, const juce::File& file)
{
    return findSong (context) != nullptr && isClipFile (getFileKind (file));
}

bool importsOnto (const ProjectContext& context, const juce::File& file, TrackID track)
{
    auto* song = findSong (context);
    const auto kind = getFileKind (file);
    return song != nullptr && isClipFile (kind) && canTrackHold (*song, track, kind == FileKind::midi);
}

std::vector<ClipID> importFiles (ProjectContext& context, const juce::StringArray& paths, TrackID target, BeatPosition start)
{
    auto* song = findSong (context);
    return song != nullptr ? importFiles (*song, paths, target, start) : std::vector<ClipID>();
}

bool importFilesInBackground (ProjectContext& context, const juce::StringArray& paths, TrackID target, BeatPosition start,
                              std::function<void (const std::vector<ClipID>&)> added)
{
    auto* song = findSong (context);
    auto job = song != nullptr ? makeImportJob (*song, paths, target, start, std::move (added)) : nullptr;

    if (job == nullptr)
        return false;

    getAudioWork (context).add (std::move (job));
    return true;
}

std::vector<SongSection> getSongSections (const ProjectContext& context)
{
    std::vector<SongSection> sections;

    if (auto* song = findSong (context))
        for (const auto& section : getSections (*song))
            sections.push_back (makeSongSection (section));

    return sections;
}

std::optional<SongSection> getSongSection (const ProjectContext& context, SectionID id)
{
    if (auto* song = findSong (context))
        if (const auto section = getSection (*song, id))
            return makeSongSection (*section);

    return {};
}

SectionID addSectionAt (ProjectContext& context, BeatPosition beat)
{
    auto* song = findSong (context);
    return song != nullptr ? addSectionAt (*song, beat, &getSelection (context)) : SectionID();
}

void renameSection (ProjectContext& context, SectionID id, const juce::String& name)
{
    if (auto* song = findSong (context))
        renameSection (*song, id, name);
}

void setSectionColour (ProjectContext& context, SectionID id, TrackColourKey colour)
{
    if (auto* song = findSong (context))
        setSectionColour (*song, id, colour);
}

std::vector<BeatPosition> getSectionBoundaries (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getSectionBoundaries (*song) : std::vector<BeatPosition>();
}

void moveSection (ProjectContext& context, SectionID id, BeatPosition destination)
{
    if (auto* song = findSong (context))
        moveSection (*song, id, destination);
}

SectionID copySection (ProjectContext& context, SectionID id, BeatPosition destination, bool asAliases)
{
    auto* song = findSong (context);
    return song != nullptr ? copySection (*song, id, destination, asAliases) : SectionID();
}

void resizeSection (ProjectContext& context, SectionID id, BeatDuration newLength, bool moveRest)
{
    if (auto* song = findSong (context))
        resizeSection (*song, id, newLength, moveRest);
}

BeatPosition getPlayStartBeat (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getPlayStartBeat (*song) : BeatPosition();
}

BeatPosition getTimelineEnd (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return {};

    // The latest clip's end, a section's or a chord's.
    auto end = BeatPosition::max (getClipsEnd (*song), getSectionsEnd (*song));

    for (const auto& chord : getLaneChords (*song))
        end = BeatPosition::max (end, chord.range.getEnd());

    return end;
}
} // namespace phazite
