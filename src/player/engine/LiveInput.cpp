// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/LiveInput.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/mixer/internal/Mixer.h"
#include "model/transport/internal/LiveTrack.h"
#include "player/playback/internal/PlaybackSession.h"

namespace phazite
{
void followSelectedTrack (const Selection& selection)
{
    auto* song = selection.getSong();

    if (song == nullptr)
        return;

    if (const auto track = getSelectedTrack (selection); track.isValid() && hasInstrument (*song, track))
        setLiveMidiTrack (*song, track);
    else
        routeLiveMidiInput (*song); // in case the track it played was deleted
}

bool setLiveMidiTrack (Song& song, TrackID track)
{
    auto* session = findSession (song);

    if (session == nullptr || ! canPlayLive (song, track))
        return false;

    // Without an undo step: this follows the track being played, it isn't an edit of the song.
    session->setLiveTrack (track);
    return true;
}

void routeLiveMidiInput (Song& song)
{
    auto* session = findSession (song);

    if (session == nullptr)
        return;

    // The track it plays already.
    if (getLiveMidiTrack (song).isValid())
    {
        session->followLiveMidi();
        return;
    }

    for (const auto track : getTrackIDs (song))
    {
        if (canPlayLive (song, track) && hasInstrument (song, track))
        {
            setLiveMidiTrack (song, track);
            return;
        }
    }

    session->setLiveTrack ({});
}
} // namespace phazite
