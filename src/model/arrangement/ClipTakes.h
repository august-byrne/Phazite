// SPDX-License-Identifier: AGPL-3.0-or-later
// The takes of an audio clip that was recorded round a looped range (docs/design.md, section 17), and which one it plays, by
// the clip's ID.
#pragma once

#include "model/base/IDs.h"

namespace phazite
{
class ProjectContext;

// An audio clip recorded round a looped range: its takes, one for each time round, and which one plays (from 1); none
// for a clip without takes.
struct ClipTakes
{
    int count = 0;
    int playing = 0;
};

ClipTakes getClipTakes (const ProjectContext&, ClipID);

// "Choose Take": the take a clip plays, from 1, as one undo step.
void setClipTake (ProjectContext&, ClipID, int take);
} // namespace phazite
