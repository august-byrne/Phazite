// SPDX-License-Identifier: AGPL-3.0-or-later
// The metronome (docs/design.md, section 17; roadmap step 1.7), which is Phazite's engine's click (engine/transport/Click.h):
// a click on every beat of the time signature while the song plays (each eighth in 6/8, each half note in 2/2), a louder one
// on each bar's first. The song keeps whether it is on (Schema.h: metronome), as it keeps the loop, and switching it isn't
// an undo step. The count-in is the app's setting (CountIn.h).
#pragma once

#include "model/base/Song.h"

namespace phazite
{
bool isMetronomeOn (const Song&);
void setMetronomeOn (Song&, bool);
void toggleMetronome (Song&);
} // namespace phazite
