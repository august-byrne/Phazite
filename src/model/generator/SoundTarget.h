// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a generated sound is tried in the song (docs/design/sound-generator.md): the pad of the selected track's drum
// sampler that plays its kind of drum, which Swap then puts it on for the moment (model/devices/SwapModel.h). By the open
// project's context and IDs. Message thread only.
#pragma once

#include "devices/drums/DrumRecipe.h"
#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

#include <optional>

namespace phazite
{
class ProjectContext;

struct SoundTarget
{
    DeviceID device {};
    int pad = 0; // which is the note that plays it
    juce::String trackName {};

    bool operator== (const SoundTarget&) const = default;
};

// None where no track is selected, or the first selected one's instrument is no drum sampler. The pad is General MIDI's for
// the kind, as Phazite's kits have theirs: a kick's for an 808, and the cowbell's for percussion.
std::optional<SoundTarget> findSoundTarget (const ProjectContext&, devices::drums::DrumKind);

// Whether a track's instrument is a drum sampler, which has the pads to try a sound on: such a track's menu opens the
// generator. Drum mode is another thing, which can be on without one (isDrumTrack(): model/notes/NotesModel.h).
bool hasDrumSampler (const ProjectContext&, TrackID);
} // namespace phazite
