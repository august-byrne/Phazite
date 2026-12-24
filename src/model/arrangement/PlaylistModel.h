// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist as the UI shows it (docs/design.md, section 6), by IDs and plain values: the tracks' rows, the clips on
// them and what the playlist draws of them, the edits its tools make, and what is dropped on it. Each function takes
// the open project's context, and gives nothing, or does nothing, for an ID of something that is gone. Edits are undo
// steps of their own where the model's functions they call are (Tracks.h, Clips.h); while a gesture is open
// (SongGesture.h), its edits join its one step.
#pragma once

#include "PlaylistValues.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/TrackColours.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <vector>

namespace phazite
{
class GridLines; // GridSettings.h
class ProjectContext;

//==============================================================================
// The tracks, top to bottom as the playlist shows them: tracks and folders (Tracks.h), with the tracks in collapsed
// folders left out.
enum class TrackType
{
    track,
    folder,
    master // the master's track, which holds no clips: the playlist shows it for its automation lanes (getMasterRow())
};

struct TrackRow
{
    TrackID id {};
    juce::String name {};
    TrackColourKey colour {}; // its own, or else its row's in the palette (TrackColours.h; the window draws its look's hue)
    TrackType kind = TrackType::track;
    int depth = 0;                                // how many folders it is in
    std::vector<TrackColourKey> folderColours {}; // those folders' colours, the outermost first
    bool pinned = false;                          // it stays in view while the others scroll
    bool collapsed = false;                       // a thin row, a folder whose tracks are hidden, or the master with thin lanes
    std::optional<int> savedHeight;               // as the project keeps it, in pixels (view state); the playlist keeps it in range
    bool hasInstrument = false;                   // a double-click on it adds a MIDI clip
    bool takesInOnly = false;                     // it only plays what others play into it and send to it (Mixer.h: takesInOnly())
    bool hasClipsInside = false;                  // a folder's: a track in it, at any depth, holds clips, which its row sums up
    bool frozen = false;                          // it plays a file of its sound (model/mixer/FreezeModel.h): its clips look frosted

    // Every field compared: two reads of a row that didn't change are equal, so a view that keeps the one it showed shows it
    // again only when it differs.
    bool operator== (const TrackRow&) const = default;
};

std::vector<TrackRow> getPlaylistRows (const ProjectContext&);
std::vector<TrackID> getAllPlaylistTracks (const ProjectContext&);    // those in collapsed folders too
std::optional<TrackRow> getTrackRow (const ProjectContext&, TrackID); // any of them, shown or not

// The master's row, in gray, which the playlist shows under the tracks while it has automation lanes
// (model/automation/AutomationModel.h, as Ableton Live shows its main track); nothing while it has none.
std::optional<TrackRow> getMasterRow (const ProjectContext&);

// Whether a track only plays what others play into it and send to it (TrackRow::takesInOnly), and whether a folder has clips
// inside (TrackRow::hasClipsInside), without its row read whole.
bool takesInOnly (const ProjectContext&, TrackID);
bool hasClipsInside (const ProjectContext&, TrackID folder);

// Whether a track is inside a folder, at any depth.
bool isInside (const ProjectContext&, TrackID track, TrackID folder);

// What a folder's row shows of the tracks inside it, at any depth, since it holds no clips of its own (docs/design.md,
// section 6): their clips, each where it is in the song, in its track's colour, on a thin lane of its track's, the tracks
// that hold clips one under another in the playlist's order. An empty track has its lane too, so that its first clip moves no
// other's; one that only takes in others (takesInOnly()) has none.
struct FolderClip
{
    BeatRange range {};
    TrackColourKey colour {};
    int lane = 0; // its track's place among the folder's lanes, from 0 at the top
    bool muted = false;
};

struct FolderSummary
{
    std::vector<FolderClip> clips;
    int lanes = 0;
};

FolderSummary getFolderSummary (const ProjectContext&, TrackID folder);

// View state, written without undo steps (Tracks.h). Whether any row or automation lane is expanded, which the command
// Collapse All (track.collapseAll) collapses, or else expands them all.
void setCollapsed (ProjectContext&, TrackID, bool);
void setSavedTrackHeight (ProjectContext&, TrackID, int height);
bool isAnyRowExpanded (const ProjectContext&);

// Track edits, each one undo step (Tracks.h): a name (an empty one: called by its instrument or its number again); a color;
// tracks moved, in their order in the playlist, where a drag drops them (PlaylistValues.h: TrackDrop), a folder with its
// tracks, nothing moving where a folder would go into itself (canMoveTracksTo() tells); and a track or folder added after
// the last, and selected.
void renameTrack (ProjectContext&, TrackID, const juce::String& name);
void setTrackColours (ProjectContext&, const std::vector<TrackID>&, TrackColourKey);
bool canMoveTracksTo (const ProjectContext&, const std::vector<TrackID>& moving, TrackID target, TrackDrop);
void moveTracksTo (ProjectContext&, const std::vector<TrackID>& moving, TrackID target, TrackDrop);
TrackID addTrackAtEnd (ProjectContext&, bool folder);

//==============================================================================
// The clips on a track, and what the playlist draws of them.
enum class ClipType
{
    midi,
    audio
};

struct ClipInfo
{
    ClipID id {};
    TrackID track {};
    ClipType kind = ClipType::midi;
    juce::String name {};
    bool namedAfterTrack = false; // its name is its track's, as a new MIDI clip's is (the inspector's Name says so)
    bool namedLikeTrack = false;  // its name is its track's or alike (areNamesAlike()): the track's header says it already
    BeatRange range {};           // where it is in the song
    bool muted = false;
    bool linked = false;       // an alias: what it plays is another clip's too
    bool followsTempo = false; // an audio clip that stretches with the song's tempo (AudioClipModel.h)
    int takes = 0, take = 0;   // an audio clip recorded round a looped range: its takes, and the one it plays, from 1 (RecordingModel.h)

    // An audio clip's fades, each as a part of the clip's length (0 to 1), and their shapes (PlaylistValues.h).
    double fadeIn = 0.0, fadeOut = 0.0;
    FadeCurve fadeInCurve {}, fadeOutCurve {};

    // Every field compared, as TrackRow's. Written out, not defaulted: a defaulted one would compare the fades with a
    // floating-point ==, which GCC's -Wfloat-equal refuses. What a MIDI clip's notes or an audio clip's sound are is no part
    // of it (getNoteShapes(), and the clip's own changes: ProjectContext.h, SongChanges::changedClips).
    bool operator== (const ClipInfo&) const noexcept;
};

std::vector<ClipInfo> getClips (const ProjectContext&, TrackID); // left to right
std::optional<ClipInfo> getClip (const ProjectContext&, ClipID);
bool canHoldClips (const ProjectContext&, TrackID); // a track, not a folder

// Whether clips can go on a track together, as a drag moves them there: audio and notes don't share a track
// (docs/design/building-blocks.md). A track that holds clips, the clips all of one kind, and the track's other clips, but for
// those named in leaving (the rest of what the drag moves), of that kind too; audio only on a track without an instrument,
// which would silence it. And why not, for the hint bar ("An audio clip can't go on a track with an instrument"), or nothing
// where they can.
bool canPlaceClips (const ProjectContext&, TrackID, const std::vector<ClipID>& clips, const std::vector<ClipID>& leaving = {});
juce::String whyClipsCantGo (const ProjectContext&, TrackID, const std::vector<ClipID>& clips, const std::vector<ClipID>& leaving = {});

// The clips linked to a clip, its aliases, which play the same notes, the clip itself first; the clip alone while it has
// none, and none while it isn't in the song.
std::vector<ClipID> getLinkedClips (const ProjectContext&, ClipID);

// Clips on a track that overlap play together (mixed, as in FL Studio and REAPER), so the playlist shows them one under
// another in their track's row, as REAPER offsets overlapping items, rather than one over another, where they are hard
// to tell apart and to grab (docs/design.md, section 6). For a track's clips (getClips()), in their order: each one's
// sub-row, from the top, and how many sub-rows the clips it overlaps, directly or through others, share the row out
// into; a clip that overlaps none (or less than a thousandth of a beat: they touch) has the whole row. Clips made
// earlier (the song's IDs grow as items are made) take the higher sub-rows, so a clip being dragged never moves those
// made before it. Two audio clips that overlap only in a crossfade, the first fading out and the second in over
// all of it (setCrossfade()), share a sub-row.
struct ClipSubRow
{
    int index = 0, count = 1;

    constexpr bool operator== (const ClipSubRow&) const noexcept = default;
};

std::vector<ClipSubRow> getClipSubRows (const std::vector<ClipInfo>&);

// A fade's gain at a point through it, from 0 (its start) to 1 (its end), as Phazite's engine plays it.
float getFadeGain (FadeCurve, float alpha);

// A MIDI clip's notes as the playlist draws them: each one's pitch, and where it starts and ends, in beats from the
// clip's start (outside the clip for notes it doesn't play).
struct NoteShape
{
    int pitch = 60;
    double start = 0.0, end = 0.0;
};

std::vector<NoteShape> getNoteShapes (const ProjectContext&, ClipID);

//==============================================================================
// The tools' edits of clips (Clips.h).

// The clip that Draw and Paint place, a copy of the last one used, or else a new MIDI clip on a track with an
// instrument, starting there. Returns it, or an empty ID if nothing could be placed.
ClipID placeClip (ProjectContext&, TrackID, BeatPosition start, ClipID lastUsed);

void moveClip (ProjectContext&, ClipID, BeatPosition start, TrackID);
// Where a clip would end, moved to start at a beat, and where it would start to end at one (Clips.h).
std::optional<BeatPosition> getClipEndFrom (const ProjectContext&, ClipID, BeatPosition start);
std::optional<BeatPosition> getClipStartToEndAt (const ProjectContext&, ClipID, BeatPosition end);

// How far clips moved together go, by the earliest and the latest of their starts: the distance given, as far as each can
// start within the song (from its start to its last beat), so that they keep their distances rather than pile up at an end. The
// one rule of every edit that moves clips together: a drag, a nudge, a duplicate and a paste.
BeatDuration keepClipsMoveInSong (BeatDuration distance, BeatPosition earliestStart, BeatPosition latestStart);

void trimClipStart (ProjectContext&, ClipID, BeatPosition);
void trimClipEnd (ProjectContext&, ClipID, BeatPosition);

// An audio clip's fade, from its start (fadeIn) or end to a place in the song; and how long it is as it plays, in seconds.
void fadeClipTo (ProjectContext&, ClipID, bool fadeIn, BeatPosition);
double getClipFadeSeconds (const ProjectContext&, ClipID, bool fadeIn);

// An audio clip's fade's shape: its own undo step ("Change Fade Shape"), unless a gesture is open, whose step it joins (as
// a drag of the fade's bend does).
void setFadeCurve (ProjectContext&, ClipID, bool fadeIn, FadeCurve);

// Slip: what is inside a clip moves by the time between two places, from its offset when the drag began (in seconds:
// getSlipOffset()), while the clip stays where it is.
double getSlipOffset (const ProjectContext&, ClipID);
void slipClip (ProjectContext&, ClipID, double startOffset, BeatPosition from, BeatPosition to);

std::vector<ClipID> splitClips (ProjectContext&, const std::vector<ClipID>&, BeatPosition); // returns the right halves
std::vector<ClipID> copyClips (ProjectContext&, const std::vector<ClipID>&, bool asAliases);
void deleteClips (ProjectContext&, const std::vector<ClipID>&, bool closeGap);
void toggleClipsMuted (ProjectContext&, const std::vector<ClipID>&);
void nudgeClips (ProjectContext&, const std::vector<ClipID>&, BeatDuration); // with the automation under them

// Each clip to start at the line of an editor's grid nearest to its start; the automation under it stays where it is.
void quantizeClips (ProjectContext&, const std::vector<ClipID>&, const GridLines&);

// A step of its own, "Rename Clip" ("Rename Clips" for several): the clips, and their aliases, which play what they play,
// take the name, which the playlist shows over them unless it is like their track's (ClipInfo::namedLikeTrack). An empty name,
// or a clip's track's, leaves the clip called after its track (ClipInfo::namedAfterTrack).
void renameClips (ProjectContext&, const std::vector<ClipID>&, const juce::String& name);

// Automation goes with the clips above it (docs/design.md, section 10): after a drag moved or copied clips along their
// tracks by a distance, the automation of each track's parameters under where they were goes the same way, in place of
// what is where it lands. Each clip as it was before the drag: its track and where it was. Joins the caller's step.
struct ClipPlace
{
    TrackID track {};
    BeatRange range {};
};

void moveAutomationWithClips (ProjectContext&, const std::vector<ClipPlace>&, BeatDuration distance, bool copied);

// A new, empty MIDI clip a bar long on a track, selected. Returns it, or an empty ID.
ClipID addMidiClipAt (ProjectContext&, TrackID, BeatPosition start);

// Crossfades: where two audio clips on a track meet (they touch, or overlap in a crossfade already), the boundary
// between them; a drag from there crossfades them, as long as twice the distance from the boundary to the pointer.
// Clips a little apart (gap: a pixel of the time line, say) count as touching.
struct CrossfadeSpot
{
    ClipID first {}, second {};
    BeatPosition boundary {};
};

std::vector<CrossfadeSpot> getCrossfadeSpots (const ProjectContext&, TrackID, BeatDuration gap);
void setCrossfade (ProjectContext&, const CrossfadeSpot&, BeatPosition pointer);

//==============================================================================
// Files dropped on the playlist, or placed from the browser (Import.h): audio and MIDI files, onto a track that suits
// them or onto new tracks, starting at a place in the song. Returns the clips added.
bool canImport (const ProjectContext&, const juce::File&);

// Whether a file dropped on a track goes on it, rather than on a new track below it: an audio or MIDI file on a track that
// suits it (audio and notes don't share a track; a folder and the master hold no clips).
bool importsOnto (const ProjectContext&, const juce::File&, TrackID);

// At once, on the calling thread: for tests, and what Phazite makes itself.
std::vector<ClipID> importFiles (ProjectContext&, const juce::StringArray& paths, TrackID target, BeatPosition start);

// What the user drops or places: the files read in the background (each audio file's copy into the project, with its look
// at a file of the same name there), the window usable meanwhile, then added as one undo step, as importFiles() adds them,
// and added called with the clips (model/arrangement/internal/AudioWork.h says how it shows its progress and when it changes
// nothing). Whether any of the files can be imported, so that it started.
bool importFilesInBackground (ProjectContext&, const juce::StringArray& paths, TrackID target, BeatPosition start,
                              std::function<void (const std::vector<ClipID>&)> added = nullptr);

// The song's sections (Sections.h), in its order, as the playlist draws them in its time bar and behind the tracks.
struct SongSection
{
    SectionID id {};
    juce::String name {};
    BeatRange range {};
    TrackColourKey colour {}; // its own, or its role's
    juce::String tip;         // a one-line suggestion of what to put in it, for the hint bar
    float energy = 0.5f;      // how intense it is, from 0 to 1, as the inspector shows it
};

std::vector<SongSection> getSongSections (const ProjectContext&);
std::optional<SongSection> getSongSection (const ProjectContext&, SectionID);

// Edits of sections, each one undo step (Sections.h). A section added where the user asks for one, selected alone
// (an empty ID if there is no room); renamed (an empty name or the same one changes nothing); or given another color.
SectionID addSectionAt (ProjectContext&, BeatPosition);
void renameSection (ProjectContext&, SectionID, const juce::String& name);
void setSectionColour (ProjectContext&, SectionID, TrackColourKey);

// Edits of a section and everything in it, on every track. The destinations are section boundaries: the start of each
// section and the end of the last, places in the song as it is before the edit. A copy is returned; with asAliases, its
// clips are copied as aliases. Resizing makes it at least a beat long; with moveRest, what comes after it moves along.
std::vector<BeatPosition> getSectionBoundaries (const ProjectContext&);
void moveSection (ProjectContext&, SectionID, BeatPosition destination);
SectionID copySection (ProjectContext&, SectionID, BeatPosition destination, bool asAliases);
void resizeSection (ProjectContext&, SectionID, BeatDuration newLength, bool moveRest);

// Where Space plays from (Playback.h), and how far the time line goes: everything on it, sections and chords included
// (not the song's end, which sections don't make longer), so that an outline can be scrolled to.
BeatPosition getPlayStartBeat (const ProjectContext&);
BeatPosition getTimelineEnd (const ProjectContext&);
} // namespace phazite
