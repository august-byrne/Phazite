// SPDX-License-Identifier: AGPL-3.0-or-later
// Frozen tracks (docs/design.md, section 18; roadmap step 2.11), by IDs, for the UI. A frozen track plays a file in the
// project's Cache folder instead of its clips and its devices up to its fader, stopping before a device that must hear
// another track's sound live (one that listens to a sidechain), so that its devices take no CPU. While it is frozen, those
// devices' controls are off, and changing what it froze (its clips or notes, or a frozen device, by undo too) unfreezes it,
// so that what plays is always what is shown. Freezing and unfreezing aren't undo steps (a track keeps one frozen file,
// which a later freeze replaces), as mute and solo aren't. The render that freezes one is Freezing.h's.
#pragma once

#include "model/base/IDs.h"

namespace phazite
{
class ProjectContext;

// Whether a track plays its frozen file.
bool isFrozen (const ProjectContext&, TrackID);

// Whether a device's sound is in its track's frozen file: its controls are off, and its plug-in window shut, until the
// track is unfrozen.
bool isFrozenDevice (const ProjectContext&, DeviceID);

// Plays a frozen track live again, from its clips and devices. Not an undo step.
void unfreezeTrack (ProjectContext&, TrackID);
} // namespace phazite
