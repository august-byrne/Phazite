// SPDX-License-Identifier: AGPL-3.0-or-later
// The takes of the selected audio clips (model/arrangement/ClipTakes.h), one after the other.
#pragma once

#include "model/base/internal/Selection.h"

namespace phazite
{
// Next Take and Previous Take: each selected clip with takes plays its next or previous one, in the caller's undo step.
bool canStepTakes (const Selection&);
void stepTakes (const Selection&, int direction);
} // namespace phazite
