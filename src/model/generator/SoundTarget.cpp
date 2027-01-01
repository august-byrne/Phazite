// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundTarget.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/devices/internal/DrumKit.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

namespace phazite
{
namespace
{
    using devices::drums::DrumKind;

    int getPadOf (DrumKind kind)
    {
        switch (kind)
        {
            case DrumKind::kick:
            case DrumKind::bass808:
                return 36;
            case DrumKind::rim:
                return 37;
            case DrumKind::snare:
                return 38;
            case DrumKind::clap:
                return 39;
            case DrumKind::closedHat:
                return 42;
            case DrumKind::tom:
                return 45;
            case DrumKind::openHat:
                return 46;
            case DrumKind::percussion:
                return 56;
        }

        return 36;
    }

    // A track's drum sampler, or none.
    std::optional<DeviceID> findDrumSampler (const ProjectContext& context, TrackID track)
    {
        const auto* song = findSong (context);
        const auto instrument = song != nullptr ? getInstrument (context, track) : std::nullopt;
        return instrument.has_value() && isDrumSampler (*song, instrument->id) ? std::optional (instrument->id) : std::nullopt;
    }
} // namespace

std::optional<SoundTarget> findSoundTarget (const ProjectContext& context, DrumKind kind)
{
    if (! context.hasProject())
        return std::nullopt;

    const auto selected = context.getSongSelection().getTracks();

    if (selected.empty())
        return std::nullopt;

    const auto device = findDrumSampler (context, selected.front());

    if (! device.has_value())
        return std::nullopt;

    return SoundTarget { *device, getPadOf (kind), getTrackName (*findSong (context), selected.front()) };
}

bool hasDrumSampler (const ProjectContext& context, TrackID track)
{
    return findDrumSampler (context, track).has_value();
}
} // namespace phazite
