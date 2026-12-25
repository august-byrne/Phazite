// SPDX-License-Identifier: AGPL-3.0-or-later
// Playback as a drag of the playhead and the display's frames reach it, by the open project's context: what the player alone
// can tell or do. Each function gives nothing, or does nothing, while no project is open.
#pragma once

#include "model/base/Beats.h"

namespace phazite
{
class ProjectContext;

// While the playhead is dragged along a ruler, the song is silent: playback pauses where it is (not back where it started,
// as stopping goes), unless it records, and plays on from where the playhead is let go. pausePlayback() says whether it
// paused, for resumePlayback() at the drag's end. Neither is an undo step.
bool pausePlayback (ProjectContext&);
void resumePlayback (ProjectContext&);

// Where the playhead is heard at a moment (milliseconds by devices::Clock (JUCE's getMillisecondCounterHiRes() unless a test holds it)), which a frame of the
// display shows while the song plays: where playback was as long before as its sound takes to reach the speakers.
BeatPosition getHeardPlayheadBeat (const ProjectContext&, double milliseconds);
} // namespace phazite
