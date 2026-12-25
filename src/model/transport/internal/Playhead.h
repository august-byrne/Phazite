// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the song ends, where its playhead is and where playback starts, and whether it plays, records or renders. The song
// keeps where playback starts, in beats (Schema.h: playStart), without undo steps, so that it stays on its beat as the tempo
// changes. A song that nobody plays is stopped, its playhead where playback would start.
#pragma once

#include "model/base/Beats.h"
#include "model/base/Song.h"

namespace phazite
{
// Where the song ends: at the end of the bar its last clip ends in, as a song in FL Studio ends with the last bar that
// has something in it, or at its start if it has no clips. Every clip on the song's tracks counts, muted or not, in
// folders too; sections don't, since an outline can run longer than what is in it so far. Go to End goes here, and the
// song's loop ends here.
BeatPosition getSongEnd (const Song&);

//==============================================================================
// Where playback starts: where the playhead was last put (a click in a ruler, Home or End), or the song's start when a
// project opens. Stopping goes back there, as in FL Studio and Ableton Live, so that a part can be heard again and
// again while it is tweaked; pausing leaves the playhead where it is. The song keeps it in beats.
BeatPosition getPlayStartBeat (const Song&);

// Where playback starts from now on, and Stop goes back to, the playhead staying where it is while the song plays (stopped, it
// shows there): what movePlayhead() sets, and Escape puts back after a drag of the playhead.
void setPlayStart (Song&, BeatPosition);

// Puts the playhead somewhere, as a click in a ruler does: playback starts there from now on (and goes on from there,
// if it is playing). While it records, recording goes on from there too, as Ableton Live's does: what was recorded up to
// the jump is kept as Stop keeps it (its own Record step), and another take starts there.
void movePlayhead (Song&, BeatPosition);

// Home: puts the playhead at the song's start, as a click in a ruler would (movePlayhead()): playback starts there.
void goToStart (Song&);

// End: moves the playhead to the song's end (getSongEnd()), as a click in a ruler would: playback starts there.
void goToEnd (Song&);

// Page Down and Page Up: from section to section (Sections.h), as a click in a ruler at each one's start would go. To the start of
// the next one after the playhead, and nowhere from the last. Back to the start of the one the playhead is in, or from there to the
// one's before it, and before the first, to the song's start; while the song plays, a start less than a second ago counts as there,
// so that a key pressed twice goes back two. A held key goes once, as each jump while recording starts another take. Whether the
// song has sections to go to.
void goToNextSection (Song&);
void goToPreviousSection (Song&);
bool hasSectionsToGoTo (const Song&);

// Whether the song plays, and where its playhead is, in its beats: as what plays it says (model/base/internal/Playing.h), or
// where playback starts while nobody plays it.
bool isSongPlaying (const Song&);
BeatPosition getPlayheadBeat (const Song&);

// Whether the song records: from Record until it stops, the count-in too.
bool isRecording (const Song&);

// Whether a render has its plug-ins (an export, a freeze, Bounce in Place), during which nothing of it plays.
bool isRendering (const Song&);
} // namespace phazite
