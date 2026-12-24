// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimelineModel.h"
#include "internal/Grid.h"
#include "model/base/internal/Schema.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/SongTempoMap.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"

#include <cmath>

namespace phazite
{
//==============================================================================
Bars getBars (const ProjectContext& context)
{
    return getSongTempoMap (context).getBars();
}

BeatDuration getBarLength (const ProjectContext& context, BeatPosition where)
{
    return getBars (context).getBarLength (where);
}

BeatDuration getBeatLength (const ProjectContext& context, BeatPosition where)
{
    return getBars (context).getBeatLength (where);
}

int getBarAt (const ProjectContext& context, BeatPosition where)
{
    return getBars (context).getBarAt (where);
}

BeatPosition getBarStart (const ProjectContext& context, int bar)
{
    return getBars (context).getBarStart (bar);
}

//==============================================================================
GridSettings loadGridSettings (const ProjectContext& context, GridOwner owner)
{
    auto* song = findSong (context);
    return song != nullptr ? loadGridSettings (*song, owner) : GridSettings();
}

void saveGridSettings (ProjectContext& context, GridOwner owner, const GridSettings& grid)
{
    if (auto* song = findSong (context))
        saveGridSettings (*song, owner, grid);
}

//==============================================================================
BeatPosition getPlayheadBeat (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getPlayheadBeat (*song) : BeatPosition();
}

BeatPosition getHeardPlayheadBeat (const ProjectContext& context, double milliseconds)
{
    auto* song = findSong (context);
    return song != nullptr ? getHeardPlayheadBeat (*song, milliseconds) : BeatPosition();
}

void movePlayhead (ProjectContext& context, BeatPosition beat)
{
    if (auto* song = findSong (context))
        movePlayhead (*song, beat);
}

BeatPosition getPlayStart (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getPlayStartBeat (*song) : BeatPosition();
}

void setPlayStart (ProjectContext& context, BeatPosition beat)
{
    if (auto* song = findSong (context))
        setPlayStart (*song, beat);
}

double getSecondsAt (const ProjectContext& context, BeatPosition beat)
{
    constexpr double secondsPerBeatAt120 = 0.5;
    auto* song = findSong (context);
    return song != nullptr ? toSeconds (*song, beat) : beat.inBeats() * secondsPerBeatAt120;
}

BeatPosition getBeatAtSeconds (const ProjectContext& context, double seconds)
{
    constexpr double beatsPerSecondAt120 = 2.0;
    auto* song = findSong (context);
    return song != nullptr ? toBeats (*song, seconds) : BeatPosition::fromBeats (seconds * beatsPerSecondAt120);
}

std::optional<BeatRange> getLoop (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getLoop (*song) : std::nullopt;
}

std::optional<BeatRange> getLoopSetAside (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? getLoopSetAside (*song) : std::nullopt;
}

void loopRange (ProjectContext& context, BeatRange range)
{
    if (auto* song = findSong (context))
        loopBeats (*song, range);
}

bool startAtLoop (ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr && startAtLoop (*song);
}

void toggleLoop (ProjectContext& context)
{
    if (auto* song = findSong (context))
        toggleLoop (*song);
}

void loopSong (ProjectContext& context)
{
    if (auto* song = findSong (context))
        loopSong (*song);
}

LoopState getLoopState (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr ? LoopState { getLoopBeats (*song), doesLoopFollowSong (*song), isLoopOn (*song) } : LoopState();
}

void setLoopState (ProjectContext& context, const LoopState& state)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return;

    // Each turns looping on.
    if (state.followsSong)
        loopSong (*song);
    else
        loopBeats (*song, state.range);

    if (isLoopOn (*song) != state.on)
        toggleLoop (*song);
}
} // namespace phazite
