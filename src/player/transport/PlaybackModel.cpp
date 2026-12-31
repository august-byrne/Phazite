// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlaybackModel.h"
#include "internal/Playback.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"

namespace phazite
{
bool pausePlayback (ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr || ! isSongPlaying (*song) || isRecording (*song))
        return false;

    stopPlaying (*song);
    return true;
}

void resumePlayback (ProjectContext& context)
{
    if (auto* song = findSong (context); song != nullptr && ! isSongPlaying (*song))
        playOrPause (*song); // from where the playhead is
}

void stopPlayback (ProjectContext& context)
{
    if (auto* song = findSong (context); song != nullptr && isSongPlaying (*song))
        stopAndReturn (*song);
}

BeatPosition getHeardPlayheadBeat (const ProjectContext& context, double milliseconds)
{
    auto* song = findSong (context);
    return song != nullptr ? getHeardPlayheadBeat (*song, milliseconds) : BeatPosition();
}
} // namespace phazite
