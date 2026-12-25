// SPDX-License-Identifier: AGPL-3.0-or-later
// What modulators and macros put out as Phazite's engine plays them, by IDs, for an editor's picture and a slot's meter.
// Each function takes the open project's context. What they are and what they modulate is ModulationModel.h's.
#pragma once

#include "model/base/IDs.h"

#include <vector>

namespace phazite
{
class ProjectContext;

// A modulator's or a macro's output over the last seconds, as Phazite's engine played it, oldest first, for its editor: from
// -1 to 1 for a bipolar one, else from 0 to 1. The engine keeps up to three seconds; nothing while it doesn't play the
// project. And its output now, for its slot's meter (a macro's: its value, from 0 to 1, the one set by hand while the engine
// doesn't play the project; a modulator's 0 then).
std::vector<float> getModulatorOutput (const ProjectContext&, ModulatorID, double seconds);
float getModulatorValue (const ProjectContext&, ModulatorID);
} // namespace phazite
