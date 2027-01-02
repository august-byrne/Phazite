// SPDX-License-Identifier: AGPL-3.0-or-later
// A plan for a render of a part of the song (player/playback/internal/OfflineRender.h), which plays nothing of what comes after
// it: one that ends before its song does, so that what sounds there rings out as it does at the song's end; or one that goes
// round the part, so that its end runs into its start without a click.
#pragma once

#include "Plan.h"

namespace phazite::engine
{
// Takes what comes from a beat on out of a plan not handed to an engine yet, what plays before it left as it was:
// - the notes sounding there end there, and the pedals held there come up; none starts there or after it
//   (NoteSequence::endedAt());
// - an audio clip that plays up to it, or over it, fades out in the last few milliseconds before it (Engine::fadeSeconds), as
//   at a loop's end, so that none stops in a step: one split there ends too, as what it goes on in is gone. But one whose own
//   fade ends there plays as it does; and none starts there or after it;
// - what automation moves stays as it is just before it, and so do the tempo and the time signature, which the delays and
//   the modulators that follow the song play their echoes and their rounds by.
//
// What lies so little before it that it plays on its very sample, as a beat may that is a sum of others, counts as what
// starts there.
//
// The song plays on past it all the same: its modulators and its devices go on, as they do past the song's end. What looks
// ahead of what it plays sees what is taken out as gone, so that only there the sound before the beat may differ from the
// song's: a limiter's last milliseconds, and a value that moves, which glides from one control point to the next (Curve.h:
// controlPointSpacing).
void endPlanAt (Plan&, double beat);

// Has a plan not handed to an engine yet go round from a beat to another, over and over, in an engine that starts at the first
// of them: what plays nowhere between them is gone from its audio clips. What starts on the sample of its end starts after it,
// though it lies a rounding before; a note that does would play on into the loop's start. And an audio clip split at either of
// them, whose other half goes on in the same file, fades there as it would in one piece, where the engine plays one that ends or
// begins there as it is, and the sound would jump from one to the other.
void loopPlan (Plan&, double start, double end);
} // namespace phazite::engine
