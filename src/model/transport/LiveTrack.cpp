// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/LiveTrack.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/playback/internal/PlaybackSession.h"

namespace phazite
{
bool canPlayLive (const Song& song, TrackID track)
{
    return getTrackKind (song, track) == TrackValue::Kind::track;
}

TrackID getSelectedTrack (const Selection& selection)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return {};

    const auto orNone = [song] (TrackID track) { return canPlayLive (*song, track) ? track : TrackID(); };

    for (const auto track : selection.getTracks())
        if (canPlayLive (*song, track))
            return track;

    for (const auto clip : selection.getClips())
        if (const auto track = getClipTrack (*song, clip); canPlayLive (*song, track))
            return track;

    // Notes selected in the piano roll: their clip's track.
    if (const auto notes = getSelectedNotes (selection); ! notes.empty())
        return orNone (getClipTrack (*song, notes.front().clip));

    // Devices selected in the mixer: their channel's track (a container's devices: their container's).
    if (const auto devices = selection.getDevices(); ! devices.empty())
        return orNone (getDeviceChannel (*song, devices.front()));

    return {};
}

TrackID getLiveMidiTrack (const Song& song)
{
    if (const auto* session = findSession (song); session != nullptr && canPlayLive (song, session->getLiveTrack()))
        return session->getLiveTrack();

    return {};
}
} // namespace phazite
