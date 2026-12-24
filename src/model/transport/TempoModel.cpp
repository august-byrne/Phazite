// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TempoModel.h"
#include "SongTempoMap.h"
#include "internal/Tempo.h"
#include "model/arrangement/internal/Arrangement.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

namespace phazite
{
std::vector<TempoChange> getTempoChanges (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? getTempoChanges (*song) : std::vector<TempoChange>();
}

bool hasTempoChanges (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr && hasTempoChanges (*song);
}

double getTempoAt (const ProjectContext& context, BeatPosition beat)
{
    const auto* song = findSong (context);
    return song != nullptr ? getSongTempoMap (*song).getTempoAt (beat) : 120.0;
}

std::vector<double> getTempoValues (const ProjectContext& context, BeatRange range, int count)
{
    const auto* song = findSong (context);
    return song != nullptr ? getSongTempoMap (*song).getTempoValues (range, count) : std::vector<double>();
}

std::vector<double> getTempoValues (const ProjectContext& context, const std::vector<BeatPosition>& beats)
{
    const auto* song = findSong (context);
    return song != nullptr ? getSongTempoMap (*song).getTempoValues (beats) : std::vector<double>();
}

int addTempoChange (ProjectContext& context, BeatPosition beat, std::optional<double> bpm)
{
    auto* song = findSong (context);
    return song != nullptr ? addTempoChange (*song, beat, bpm) : -1;
}

int moveTempoChange (ProjectContext& context, int index, BeatPosition beat, double bpm)
{
    auto* song = findSong (context);
    return song != nullptr ? moveTempoChange (*song, index, beat, bpm) : -1;
}

void setTempoChangeBpm (ProjectContext& context, int index, double bpm)
{
    // The tempo in effect from its own beat, which is this one.
    if (auto* song = findSong (context))
        if (const auto changes = getTempoChanges (*song); juce::isPositiveAndBelow (index, (int) changes.size()))
            setTempoAt (*song, changes[(size_t) index].beat, bpm);
}

void setTempoCurve (ProjectContext& context, int index, float curve)
{
    if (auto* song = findSong (context))
        setTempoCurve (*song, index, curve);
}

void bendTempoRamp (ProjectContext& context, int index, float bend)
{
    if (auto* song = findSong (context))
        bendTempoRamp (*song, index, bend);
}

void deleteTempoChange (ProjectContext& context, int index)
{
    if (auto* song = findSong (context))
        deleteTempoChange (*song, index);
}

void removeTempoChanges (ProjectContext& context)
{
    if (auto* song = findSong (context))
        removeTempoChanges (*song);
}

//==============================================================================
std::vector<TimeSignatureChange> getTimeSignatureChanges (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? getTimeSignatureChanges (*song) : std::vector<TimeSignatureChange>();
}

bool hasTimeSignatureChanges (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr && hasTimeSignatureChanges (*song);
}

TimeSignature getTimeSignatureAt (const ProjectContext& context, BeatPosition beat)
{
    const auto* song = findSong (context);
    return song != nullptr ? getTimeSignatureAt (*song, beat) : TimeSignature();
}

void setTimeSignatureAt (ProjectContext& context, BeatPosition beat, TimeSignature signature)
{
    if (auto* song = findSong (context))
        setTimeSignatureAt (*song, beat, signature);
}

void addTimeSignatureChange (ProjectContext& context, BeatPosition beat, TimeSignature signature)
{
    if (auto* song = findSong (context))
        addTimeSignatureChange (*song, beat, signature);
}

std::optional<BeatPosition> getTimeSignatureMove (const ProjectContext& context, BeatPosition from, BeatPosition to)
{
    const auto* song = findSong (context);
    return song != nullptr ? getTimeSignatureMove (*song, from, to) : std::nullopt;
}

void moveTimeSignatureChange (ProjectContext& context, BeatPosition from, BeatPosition to)
{
    if (auto* song = findSong (context))
        moveTimeSignatureChange (*song, from, to);
}

void deleteTimeSignatureChange (ProjectContext& context, BeatPosition beat)
{
    if (auto* song = findSong (context))
        deleteTimeSignatureChange (*song, beat);
}

BeatDuration getTimeMissingBefore (const ProjectContext& context, BeatPosition change)
{
    const auto* song = findSong (context);
    return song != nullptr ? getTimeMissingBefore (*song, change) : BeatDuration();
}

void completeBarBefore (ProjectContext& context, BeatPosition change)
{
    if (auto* song = findSong (context))
        completeBarBefore (*song, change);
}
} // namespace phazite
