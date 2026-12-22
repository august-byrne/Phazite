// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackHeights.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // The selected tracks, or all of the playlist's if none is selected.
    std::vector<TrackID> getSelectedTracksOrAll (const ProjectContext& context)
    {
        const auto selected = context.getSongSelection().getTracks();
        return selected.empty() ? getAllPlaylistTracks (context) : selected;
    }
} // namespace

int getTrackHeight (const TrackRow& row)
{
    // A folder's row starts shorter (the owner, 2026-11-01: as tall as a track's, it took room for nothing it holds).
    const auto initial = row.kind == TrackType::folder ? TrackHeight::folder : TrackHeight::standard;
    return juce::jlimit (TrackHeight::minimum, TrackHeight::maximum, row.savedHeight.value_or (initial));
}

int getShownTrackHeight (const TrackRow& row)
{
    const auto isThin = (row.collapsed && row.kind != TrackType::folder) || (row.takesInOnly && ! row.savedHeight.has_value());
    return isThin ? TrackHeight::collapsed : getTrackHeight (row);
}

void setShownTrackHeight (ProjectContext& context, TrackID id, int height)
{
    const auto row = getTrackRow (context, id);

    if (! row.has_value())
        return;

    const auto kept = juce::jlimit (TrackHeight::minimum, TrackHeight::maximum, height);

    if (row->kind == TrackType::folder)
    {
        setSavedTrackHeight (context, id, kept);
        return;
    }

    // Halfway between the collapsed height and the minimum, the track snaps to one or the other.
    const auto collapse = height < (TrackHeight::collapsed + TrackHeight::minimum) / 2;

    // A row thin only as its track takes in others is as short already: collapsed too, it wouldn't grow with its first clip.
    if (collapse && row->takesInOnly && ! row->savedHeight.has_value() && ! row->collapsed)
        return;

    if (! collapse)
        setSavedTrackHeight (context, id, kept);

    setCollapsed (context, id, collapse);
}

void resizeTracks (ProjectContext& context, const std::vector<TrackID>& ids, int change)
{
    for (const auto id : ids)
        if (const auto row = getTrackRow (context, id))
            setShownTrackHeight (context, id, getShownTrackHeight (*row) + change);
}

void addTrackViewCommands (CommandRegistry& registry, ProjectContext& context)
{
    const auto hasProject = [&context] { return context.hasProject(); };

    registry.add ({ .id = "track.taller",
                    .name = words::commands::track::taller::name,
                    .category = categories::track,
                    .description = words::commands::track::taller::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::taller::synonyms),
                    .perform = [&context] { resizeTracks (context, getSelectedTracksOrAll (context), TrackHeight::step); },
                    .isEnabled = hasProject,
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "track.shorter",
                    .name = words::commands::track::shorter::name,
                    .category = categories::track,
                    .description = words::commands::track::shorter::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::shorter::synonyms),
                    .perform = [&context] { resizeTracks (context, getSelectedTracksOrAll (context), -TrackHeight::step); },
                    .isEnabled = hasProject,
                    .repeatsWhileHeld = true });
}
} // namespace phazite::ui
