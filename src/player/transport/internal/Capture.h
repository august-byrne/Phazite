// SPDX-License-Identifier: AGPL-3.0-or-later
// Capture (docs/design.md, section 17; roadmap step 1.7), as Ableton Live's Capture MIDI and Logic Pro's Capture as
// Recording: Phazite keeps the last 30 seconds of what MIDI keyboards and the computer keyboard played
// (player/playback/internal/PlaybackHost.h), recording or not, and Capture turns them into a clip on the track live MIDI
// plays, as one undo step, "Capture", and selects it.
// - While the song plays, the notes stay where they were played in it.
// - While it is stopped, the clip goes at the bar the play start is in, or after the clips already there, with the
//   first note on the bar's first beat. In a song without clips, Capture first sets the song's tempo from what was
//   played, when it can tell (detectTempo()).
// The clip runs whole bars, and its notes are quantized to sixteenths when recordings are (Recording.h). The sustain pedal,
// the other controllers and the pitch bend played among the notes go into it too, where they were played, as a take keeps
// them (Take.h).
#pragma once

#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

#include <optional>
#include <vector>

namespace phazite
{
class CommandRegistry;

// Whether Capture can make a clip: Phazite's engine plays the song, and live MIDI plays one of its tracks.
bool canCapture (const Song&);

// Makes the clip; none if nothing was played. With a selection, the clip is selected.
ClipID capture (Song&, Selection*);

// The tempo notes were played at, from when they began (in seconds, in order), to a whole beat per minute: the one
// between 80 and 160 at which they fall best on a grid of sixteenths, with more of them on beats, from the first note.
// Nothing for fewer than four notes, for less than a second of them, or when no tempo fits them well.
std::optional<double> detectTempo (const std::vector<double>& noteStartSeconds);

// The command, for the selection's song: Capture.
void addCaptureCommands (CommandRegistry&, Selection&);
} // namespace phazite
