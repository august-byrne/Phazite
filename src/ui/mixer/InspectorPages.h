// SPDX-License-Identifier: AGPL-3.0-or-later
// The inspector's pages (InspectorPage.h) of what isn't one track (InspectorTrackPage.h): several tracks, clips, notes,
// automation points, a section, and the song while nothing is selected. Several tracks, clips, notes or points share a page,
// whose fields act on all of them (InspectorFields.h: MultiField).
#pragma once

#include "Inspector.h"

#include <memory>

namespace phazite::ui
{
class CommandBridge;
class InspectorPage;

// The page of what is selected, a track's among them; nothing without a project.
std::unique_ptr<InspectorPage> makeInspectorPage (CommandBridge&, ProjectContext&, const Inspector::Target&);
} // namespace phazite::ui
