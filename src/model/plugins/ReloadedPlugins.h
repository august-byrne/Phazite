// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in loaded again, by its device's ID, for the UI: one that crashed, or one that didn't load, as its slot says
// (model/mixer/MixerModel.h: DeviceSlot). Each function takes the open project's context.
#pragma once

#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>

namespace phazite
{
class ProjectContext;

// A crashed plug-in (DeviceSlot::crashed) loaded again, in a new helper, from the state it last had, as it was, or one that
// didn't load (DeviceSlot::didntLoad) loaded again from the song: not an undo step, as nothing of the song changes. In the
// background (known bug 166): the device shows it loading meanwhile, and then is called on the message thread once it has
// reloaded (nothing) or failed (why). Nothing is called for a device that is neither, or that goes (or whose project
// closes) first.
void reloadDevice (ProjectContext&, DeviceID, std::function<void (std::optional<juce::String> problem)> then);

// Whether its last reload opened it from the settings the project holds, rather than from those it had as it crashed: it
// crashed again soon after the reload before, from its own (PluginInstances::reload()), which its notice says; the next tries its own.
bool wasReloadedFromProject (ProjectContext&, DeviceID);
} // namespace phazite
