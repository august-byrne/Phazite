// SPDX-License-Identifier: AGPL-3.0-or-later
// How tall the playlist shows tracks, and the commands that make them taller and shorter. The project keeps each
// track's height as saved (TrackRow::savedHeight), with whether it is collapsed.
#pragma once

#include "model/arrangement/PlaylistModel.h"

#include <vector>

namespace phazite
{
class CommandRegistry;
} // namespace phazite

namespace phazite::ui
{
// Track heights in the playlist, at the normal interface size. At first a track is so tall that its clips' notes have the room
// they had in 64 pixels under a strip for their names, which clips have no more (the owner, 2026-11-07).
namespace TrackHeight
{
    inline constexpr int minimum = 32, standard = 48, maximum = 320, step = 16;
    inline constexpr int collapsed = 24; // a thin row (isShownThin())
    inline constexpr int folder = 40;    // a closed folder's row at first, which sums up its tracks' clips in thin lanes
} // namespace TrackHeight

int getInitialTrackHeight (const TrackRow&); // a track's or a folder's, until it is given another
int getTrackHeight (const TrackRow&);        // the saved height, or else the initial one, between the minimum and the maximum

// Whether a row is thin, its name alone, as it has nothing of its own to show (the owner, 2026-12-22: a row is as tall as what
// it has to show): a collapsed track's; a folder's, unless it is closed over clips, which it then sums up (open, they show
// right under it); and that of a track that only takes in others (TrackRow::takesInOnly), until it is given a height of its
// own, or its first clip or instrument makes it a row like any other.
bool isShownThin (const TrackRow&);

// How tall the playlist shows a track: its height, or TrackHeight::collapsed while it is thin.
int getShownTrackHeight (const TrackRow&);

// Sets how tall the playlist shows a track, as dragging its bottom edge does: well below the minimum, a track collapses, and
// above it, a collapsed track expands again. A folder, whose collapsing hides its tracks, stops at the minimum, and a thin one
// stays so: it has no height to set (canSetTrackHeight()). View state, without undo steps.
bool canSetTrackHeight (const TrackRow&);
void setShownTrackHeight (ProjectContext&, TrackID, int height);

// Makes a row thin or shows it whole again, as a double-click on its header does: a track collapsed or expanded (one that only
// takes in others, thin at first without being collapsed, given a row's height), a folder's tracks hidden or shown.
void toggleShownThin (ProjectContext&, TrackID);

// Makes tracks taller or shorter by some pixels, as the height commands do, collapsing or expanding them the same way.
void resizeTracks (ProjectContext&, const std::vector<TrackID>&, int change);

// Taller Tracks and Shorter Tracks, for the selected tracks, or all tracks if none is selected. The app registers them
// right after the model's track commands (addTrackCommands()), which decides their place in the command order.
void addTrackViewCommands (CommandRegistry&, ProjectContext&);
} // namespace phazite::ui
