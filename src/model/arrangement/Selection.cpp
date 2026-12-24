// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Selection.h"
#include "AudioClipModel.h"
#include "internal/Arrangement.h"
#include "internal/AudioClips.h"
#include "internal/Clips.h"
#include "internal/Sections.h"
#include "internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongHistory.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/transport/internal/Playback.h"

#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/model-commands.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;
namespace categories = ::phazite::text::model::commands::categories;

//==============================================================================
RangeSelection::RangeSelection (const Selection& s)
    : selection (s)
{
}

void RangeSelection::set (BeatRange newRange, const std::vector<TrackID>& newTracks)
{
    range = newRange;
    tracks = newTracks;
    sendChangeMessage();
}

void RangeSelection::clear()
{
    if (tracks.empty())
        return;

    range = {};
    tracks.clear();
    sendChangeMessage();
}

bool RangeSelection::isEmpty() const
{
    return range.getLength() <= BeatDuration() || getTracks().empty();
}

std::vector<TrackID> RangeSelection::getTracks() const
{
    std::vector<TrackID> there;

    if (auto* song = selection.getSong())
        for (const auto track : tracks)
            if (hasTrack (*song, track))
                there.push_back (track);

    return there;
}

namespace
{
    // RangeSelection::setInUndoStep()'s part of an undo step: redone, it sets the range again; undone, it puts back the range
    // there was. It holds the range weakly, since a range can go before its song's undo history does (tests declare the
    // range after the song).
    class RangeChange final : public SongHistory::Change
    {
    public:
        RangeChange (RangeSelection& selection, BeatRange newRange, const std::vector<TrackID>& newTracks)
            : target (&selection),
              before (selection.getRange()),
              after (newRange),
              tracksBefore (selection.getTracks()),
              tracksAfter (newTracks)
        {
        }

        void putBack() override { apply (before, tracksBefore); }
        void putForward() override { apply (after, tracksAfter); }

        std::size_t getSizeInBytes() const noexcept override
        {
            return sizeof (*this) + (tracksBefore.capacity() + tracksAfter.capacity()) * sizeof (TrackID);
        }

    private:
        juce::WeakReference<RangeSelection> target;
        BeatRange before {}, after {};
        std::vector<TrackID> tracksBefore {}, tracksAfter {};

        void apply (BeatRange newRange, const std::vector<TrackID>& ids)
        {
            if (auto* selection = target.get())
                selection->set (newRange, ids);
        }
    };
} // namespace

void RangeSelection::setInUndoStep (Song& song, BeatRange newRange, const std::vector<TrackID>& newTracks)
{
    auto& history = song.getHistory();
    jassert (! history.isMoving()); // nothing changes the song while an undo or a redo is under way

    if (history.isMoving())
        return;

    auto change = std::make_unique<RangeChange> (*this, newRange, newTracks);
    change->putForward();
    history.record (std::move (change));
}

//==============================================================================
void deleteSelection (Selection& selection, const RangeSelection& range, bool closeGap)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return;

    if (const auto notes = getSelectedNotes (selection); ! notes.empty())
    {
        deleteNotes (*song, notes);
        return;
    }

    if (const auto points = getSelectedPoints (selection))
    {
        deletePoints (*song, points->parameter, points->indices);
        selection.deselectAll(); // their indices name other points now
        return;
    }

    if (! range.isEmpty())
    {
        deleteTimeRange (*song, range.getRange(), range.getTracks(), closeGap);
        return;
    }

    // Sections go with what is in them, and the rest of the song closes up.
    if (const auto sections = getSelectedSections (selection); ! sections.empty())
    {
        deleteSections (*song, getIDs (sections));
        return;
    }

    if (const auto clips = getSelectedClips (selection); ! clips.empty())
    {
        deleteClips (*song, clips, closeGap);
        return;
    }

    if (! closeGap)
        deleteTracks (*song, getSelectedOutermostTracks (selection), &selection);
}

void duplicateSelection (Selection& selection, RangeSelection& range, bool asAliases)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return;

    // Notes: the copies go right after them, and are selected instead.
    if (const auto notes = getSelectedNotes (selection); ! notes.empty() && ! asAliases)
    {
        selectNotes (selection, duplicateNotes (*song, notes, describeSelection (selection, range, SelectionVerb::duplicate)));
        return;
    }

    // Automation points: the copies go right after them (a beat after one point alone), and are selected instead.
    if (const auto points = getSelectedPoints (selection); points.has_value() && ! asAliases)
    {
        const auto copies = duplicatePoints (*song, points->parameter, points->indices, BeatDuration::fromBeats (1.0));
        selectPoints (selection, points->parameter, copies);
        return;
    }

    // A time range, before sections, clips and tracks (the order Delete and the command's name take): what lies in
    // it goes again right after it, on its tracks, and the copy becomes the range in the same undo step, so that
    // Duplicate again repeats it and Undo puts the range back. What else is selected stays, as Delete leaves it.
    if (! range.isEmpty() && ! asAliases)
    {
        const auto tracks = range.getTracks();
        const auto copied = duplicateTimeRange (*song, range.getRange(), tracks);
        range.setInUndoStep (*song, copied, tracks);
        return;
    }

    // Sections, with what is in them, and clips go right after themselves.
    if (const auto sections = getSelectedSections (selection); ! sections.empty())
    {
        duplicateSections (*song, getIDs (sections), asAliases, &selection);
        return;
    }

    if (const auto clips = getSelectedClips (selection); ! clips.empty())
    {
        duplicateClips (*song, clips, asAliases, &selection);
        return;
    }

    if (! asAliases)
        duplicateTracks (*song, getSelectedOutermostTracks (selection), &selection);
}

void splitSelection (const Selection& selection, const RangeSelection& range)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return;

    if (! range.isEmpty())
        splitClipsAtEdges (*song, range.getTracks(), range.getRange());
    else
        splitClips (*song, getSelectedClips (selection), getPlayheadBeat (*song));
}

void selectAllClipsOrTracks (Selection& selection, RangeSelection& range)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return;

    // Every track while tracks are selected; otherwise every clip, track by track, each track's in time order as the playlist
    // shows them, or every track if there are none.
    std::vector<ClipID> clips;

    if (! hasSelectedTracks (selection))
    {
        for (const auto track : getTrackIDs (*song))
        {
            auto onTrack = getClips (*song, track);
            std::stable_sort (onTrack.begin(), onTrack.end(), [song] (ClipID a, ClipID b)
                              { return getClipRange (*song, a).getStart() < getClipRange (*song, b).getStart(); });
            clips.insert (clips.end(), onTrack.begin(), onTrack.end());
        }
    }

    range.clear();
    selection.deselectAll();

    if (clips.empty())
        for (const auto track : getTrackIDs (*song))
            selection.addToSelection (track);

    for (const auto clip : clips)
        selection.addToSelection (clip);
}

void clearSelection (Selection& selection, RangeSelection& range)
{
    range.clear();
    selection.deselectAll();
}

void toggleSelectionMuted (const Selection& selection)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return;

    if (const auto notes = getSelectedNotes (selection); ! notes.empty())
        toggleNotesMuted (*song, notes);
    else
        toggleClipsMuted (*song, getSelectedClips (selection));
}

bool isSelectionMuted (const Selection& selection)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return false;

    if (const auto notes = getSelectedNotes (selection); ! notes.empty())
        return areAllNotesMuted (*song, notes);

    return areAllClipsMuted (*song, getSelectedClips (selection));
}

bool canDeleteSelection (const Selection& selection, const RangeSelection& range)
{
    return hasSelectedNotes (selection) || getSelectedPoints (selection).has_value() || ! range.isEmpty() || hasSelectedSections (selection)
           || hasSelectedClips (selection) || hasSelectedTracks (selection);
}

bool doesDeleteReadPlugins (const Selection& selection, const RangeSelection& range)
{
    // Delete and Duplicate act on tracks only when nothing they come to first is selected (deleteSelection()'s order), and
    // only tracks among those take devices along: notes, points, a time range, sections and clips hold no plug-in's state.
    auto* song = selection.getSong();

    if (song == nullptr || hasSelectedNotes (selection) || getSelectedPoints (selection).has_value() || ! range.isEmpty()
        || hasSelectedSections (selection) || hasSelectedClips (selection))
        return false;

    std::set<TrackID> taken; // the tracks it acts on, with those in their folders

    for (const auto track : getSelectedOutermostTracks (selection))
    {
        auto tracks = getTracksInFolder (*song, track);
        tracks.push_back (track);
        taken.insert (tracks.begin(), tracks.end());
    }

    for (const auto id : taken)
        if (holdsPlugin (*song, id))
            return true;

    // And the tracks of the pads of their drum samplers, which a delete takes along.
    for (const auto id : getTrackIDs (*song))
        if (const auto pad = getPlayedPad (*song, id); pad.has_value() && ! taken.contains (id))
            if (taken.contains (getDeviceChannel (*song, pad->first)) && holdsPlugin (*song, id))
                return true;

    return false;
}

bool hasSelectedRangeOrClips (const Selection& selection, const RangeSelection& range)
{
    return ! range.isEmpty() || hasSelectedClips (selection);
}

bool canDuplicateAsAliases (const Selection& selection)
{
    return hasSelectedClips (selection) || hasSelectedSections (selection);
}

bool canMuteSelection (const Selection& selection)
{
    return hasSelectedNotes (selection) || hasSelectedClips (selection);
}

bool isAnythingSelected (const Selection& selection, const RangeSelection& range)
{
    return selection.getNumObjectsSelected() > 0 || ! range.isEmpty();
}

namespace
{
    // A verb's names in the strings table: alone, of a range, and of how many of each kind of thing are selected.
    struct VerbNames
    {
        text::Text plain, range;
        text::Built (*notes) (text::Count);
        text::Built (*points) (text::Count);
        text::Built (*sections) (text::Count);
        text::Built (*clips) (text::Count);
        text::Built (*tracks) (text::Count);
    };

    VerbNames getVerbNames (SelectionVerb verb)
    {
        switch (verb)
        {
            case SelectionVerb::cut:
            {
                namespace names = words::selection::cut;
                return { names::plain, names::range, names::notes, names::points, names::sections, names::clips, names::tracks };
            }
            case SelectionVerb::copy:
            {
                namespace names = words::selection::copy;
                return { names::plain, names::range, names::notes, names::points, names::sections, names::clips, names::tracks };
            }
            case SelectionVerb::remove:
            {
                namespace names = words::selection::remove;
                return { names::plain, names::range, names::notes, names::points, names::sections, names::clips, names::tracks };
            }
            case SelectionVerb::duplicate:
                break;
        }

        namespace names = words::selection::duplicate;
        return { names::plain, names::range, names::notes, names::points, names::sections, names::clips, names::tracks };
    }
} // namespace

juce::String describeSelection (const Selection& selection, const RangeSelection& range, SelectionVerb verb)
{
    const auto names = getVerbNames (verb);

    if (const auto notes = getSelectedNotes (selection).size(); notes > 0)
        return names.notes (notes);

    if (const auto points = getSelectedPoints (selection))
        return names.points (points->indices.size());

    if (! range.isEmpty())
        return names.range;

    if (const auto sections = getSelectedSections (selection).size(); sections > 0)
        return names.sections (sections);

    if (const auto clips = getSelectedClips (selection).size(); clips > 0)
        return names.clips (clips);

    if (const auto tracks = getSelectedTracks (selection).size(); tracks > 0)
        return names.tracks (tracks);

    return names.plain;
}

void addSelectionCommands (CommandRegistry& registry, Selection& selection, RangeSelection& range, ProjectContext* context)
{
    const auto undoTarget = undoTargetOf (selection);
    const auto hasSong = [&selection] { return selection.getSong() != nullptr; };

    registry.add ({ .id = "edit.delete",
                    .name = words::commands::edit::deleteCommand::name,
                    .category = categories::edit,
                    .description = words::commands::edit::deleteCommand::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::deleteCommand::synonyms),
                    .perform = [&selection, &range] { deleteSelection (selection, range, false); },
                    .isEnabled = [&selection, &range] { return canDeleteSelection (selection, range); },
                    .undoTarget = undoTarget,
                    .currentName = [&selection, &range] { return describeSelection (selection, range, SelectionVerb::remove); },
                    .readsPluginStates = [&selection, &range] { return doesDeleteReadPlugins (selection, range); },
                    .assistant = AssistantTools::full });

    registry.add ({ .id = "edit.deleteAndCloseGap",
                    .name = words::commands::edit::deleteAndCloseGap::name,
                    .category = categories::edit,
                    .description = words::commands::edit::deleteAndCloseGap::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::deleteAndCloseGap::synonyms),
                    .perform = [&selection, &range] { deleteSelection (selection, range, true); },
                    .isEnabled = [&selection, &range] { return hasSelectedRangeOrClips (selection, range); },
                    .undoTarget = undoTarget,
                    .assistant = AssistantTools::full });

    registry.add ({ .id = "edit.duplicate",
                    .name = words::commands::edit::duplicate::name,
                    .category = categories::edit,
                    .description = words::commands::edit::duplicate::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::duplicate::synonyms),
                    .perform = [&selection, &range] { duplicateSelection (selection, range, false); },
                    .isEnabled = [&selection, &range] { return canDeleteSelection (selection, range); },
                    .undoTarget = undoTarget,
                    .currentName = [&selection, &range] { return describeSelection (selection, range, SelectionVerb::duplicate); },
                    .readsPluginStates = [&selection, &range] { return doesDeleteReadPlugins (selection, range); },
                    .assistant = AssistantTools::full });

    registry.add (
        { .id = "edit.duplicateAsAlias",
          .name = words::commands::edit::duplicateAsAlias::name,
          .category = categories::edit,
          .description = words::commands::edit::duplicateAsAlias::description,
          .synonyms = phazite::splitSynonyms (words::commands::edit::duplicateAsAlias::synonyms),
          .perform = [&selection, &range] { duplicateSelection (selection, range, true); },
          .isEnabled = [&selection] { return canDuplicateAsAliases (selection); },
          .undoTarget = undoTarget,
          .currentName = [&selection]
          { return hasSelectedSections (selection) ? juce::String (words::commands::edit::duplicateAsAlias::sections) : juce::String(); },
          .assistant = AssistantTools::full });

    registry.add (
        { .id = "clip.makeUnique",
          .name = words::commands::clip::makeUnique::name,
          .category = categories::clip,
          .description = words::commands::clip::makeUnique::description,
          .synonyms = phazite::splitSynonyms (words::commands::clip::makeUnique::synonyms),
          .perform = withSong (selection, [&selection] (Song& song) { makeClipsUnique (song, getSelectedClips (selection)); }),
          .isEnabled = ifSong (selection, [&selection] (const Song& song) { return hasAliases (song, getSelectedClips (selection)); }),
          .undoTarget = undoTarget,
          .assistant = AssistantTools::full });

    registry.add ({ .id = "edit.mute",
                    .name = words::commands::edit::mute::name,
                    .category = categories::edit,
                    .description = words::commands::edit::mute::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::mute::synonyms),
                    .perform = [&selection] { toggleSelectionMuted (selection); },
                    .isEnabled = [&selection] { return canMuteSelection (selection); },
                    .undoTarget = undoTarget,
                    .isTicked = [&selection] { return isSelectionMuted (selection); },
                    .assistant = AssistantTools::full });

    // Fade shapes, for the selected audio clips' fade-ins and fade-outs.
    struct NamedFade
    {
        FadeCurve curve;
        const char* id;
        text::Text name;
        text::Text description;
    };

    for (const auto& shape : { NamedFade { linearFade, "clip.fadeLinear", words::commands::clip::fadeLinear::name,
                                           words::commands::clip::fadeLinear::description },
                               NamedFade { convexFade, "clip.fadeConvex", words::commands::clip::fadeConvex::name,
                                           words::commands::clip::fadeConvex::description },
                               NamedFade { concaveFade, "clip.fadeConcave", words::commands::clip::fadeConcave::name,
                                           words::commands::clip::fadeConcave::description },
                               NamedFade { sCurveFade, "clip.fadeSCurve", words::commands::clip::fadeSCurve::name,
                                           words::commands::clip::fadeSCurve::description } })
    {
        const auto type = shape.curve;
        registry.add (
            { .id = shape.id,
              .name = shape.name,
              .category = categories::clip,
              .description = shape.description,
              .synonyms = phazite::splitSynonyms (words::commands::clip::fadeShapes::synonyms),
              .perform = withSong (selection, [&selection, type] (Song& song) { setFadeShape (song, getSelectedClips (selection), type); }),
              .isEnabled =
                  ifSong (selection, [&selection] (const Song& song) { return hasAudioClips (song, getSelectedClips (selection)); }),
              .undoTarget = undoTarget,
              .isTicked = ifSong (selection, [&selection, type] (const Song& song)
                                  { return hasFadeShape (song, getSelectedClips (selection), type); }),
              .assistant = AssistantTools::full });
    }

    // What the selected audio clips play: backwards, and stretched to the song's tempo (as the audio clip editor sets them).
    registry.add (
        { .id = "clip.reverse",
          .name = words::commands::clip::reverse::name,
          .category = categories::clip,
          .description = words::commands::clip::reverse::description,
          .synonyms = phazite::splitSynonyms (words::commands::clip::reverse::synonyms),
          .perform = withSong (selection, [&selection] (Song& song) { toggleClipsReversed (song, getSelectedClips (selection)); }),
          .isEnabled = ifSong (selection, [&selection] (const Song& song) { return hasAudioClips (song, getSelectedClips (selection)); }),
          .undoTarget = undoTarget,
          .isTicked =
              ifSong (selection, [&selection] (const Song& song) { return areAllClipsReversed (song, getSelectedClips (selection)); }),
          .assistant = AssistantTools::full });

    registry.add (
        { .id = "clip.followTempo",
          .name = words::commands::clip::followTempo::name,
          .category = categories::clip,
          .description = words::commands::clip::followTempo::description,
          .synonyms = phazite::splitSynonyms (words::commands::clip::followTempo::synonyms),
          .perform = withSong (selection, [&selection] (Song& song) { toggleClipsFollowTempo (song, getSelectedClips (selection)); }),
          .isEnabled = ifSong (selection, [&selection] (const Song& song) { return hasAudioClips (song, getSelectedClips (selection)); }),
          .undoTarget = undoTarget,
          .isTicked =
              ifSong (selection, [&selection] (const Song& song) { return doAllClipsFollowTempo (song, getSelectedClips (selection)); }),
          .assistant = AssistantTools::full });

    // Each selected audio clip's gain, from its loudest peak (as the audio clip editor's button sets one clip's): read in the
    // background, its own undo step made once the peaks are in (normalizeClips()), so the registry opens none.
    if (context != nullptr)
        registry.add ({ .id = "clip.normalize",
                        .name = words::commands::clip::normalize::name,
                        .category = categories::clip,
                        .description = words::commands::clip::normalize::description (juce::String (normalizedPeak, 0)),
                        .synonyms = phazite::splitSynonyms (words::commands::clip::normalize::synonyms),
                        .perform = [context, &selection] { normalizeClips (*context, getSelectedClips (selection)); },
                        .isEnabled = ifSong (selection, [&selection] (const Song& song)
                                             { return hasAudioClips (song, getSelectedClips (selection)); }),
                        .changesLater = true });

    registry.add ({ .id = "edit.split",
                    .name = words::commands::edit::split::name,
                    .category = categories::edit,
                    .description = words::commands::edit::split::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::split::synonyms),
                    .perform = [&selection, &range] { splitSelection (selection, range); },
                    .isEnabled = [&selection, &range] { return hasSelectedRangeOrClips (selection, range); },
                    .undoTarget = undoTarget,
                    .assistant = AssistantTools::full });

    registry.add ({ .id = "edit.insertTime",
                    .name = words::commands::edit::insertTime::name,
                    .category = categories::edit,
                    .description = words::commands::edit::insertTime::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::insertTime::synonyms),
                    .perform = withSong (selection, [&range] (Song& song)
                                         { insertTime (song, range.getRange().getStart(), range.getRange().getLength()); }),
                    .isEnabled = [&range] { return ! range.isEmpty(); },
                    .undoTarget = undoTarget });

    registry.add ({ .id = "edit.removeTime",
                    .name = words::commands::edit::removeTime::name,
                    .category = categories::edit,
                    .description = words::commands::edit::removeTime::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::removeTime::synonyms),
                    .perform = withSong (selection, [&range] (Song& song) { removeTime (song, range.getRange()); }),
                    .isEnabled = [&range] { return ! range.isEmpty(); },
                    .undoTarget = undoTarget });

    registry.add ({ .id = "edit.selectAll",
                    .name = words::commands::edit::selectAll::name,
                    .category = categories::edit,
                    .description = words::commands::edit::selectAll::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::selectAll::synonyms),
                    .perform = [&selection, &range] { selectAllClipsOrTracks (selection, range); },
                    .isEnabled = hasSong,
                    .assistant = AssistantTools::full });

    registry.add ({ .id = "edit.deselectAll",
                    .name = words::commands::edit::deselectAll::name,
                    .category = categories::edit,
                    .description = words::commands::edit::deselectAll::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::deselectAll::synonyms),
                    .perform = [&selection, &range] { clearSelection (selection, range); },
                    .isEnabled = [&selection, &range] { return isAnythingSelected (selection, range); },
                    .assistant = AssistantTools::full });
}
} // namespace phazite
