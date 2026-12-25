// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SessionPlaying.h"
#include "internal/PlaybackSession.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Take.h"

#include <memory>
#include <utility>

namespace phazite
{
SessionPlaying::SessionPlaying (PlaybackSession& s)
    : session (s)
{
}

bool SessionPlaying::isPlaying() const
{
    return session.isPlayingProject() && session.isPlaying();
}

BeatPosition SessionPlaying::getPlayhead() const
{
    return session.isPlayingProject() ? session.getPlayhead() : getPlayStartBeat (session.getSong());
}

bool SessionPlaying::isRecording() const
{
    return session.isRecording();
}

TrackID SessionPlaying::getLiveTrack() const
{
    return session.getLiveTrack();
}

void SessionPlaying::movePlayhead (BeatPosition position)
{
    if (! session.isPlayingProject())
        return;

    if (! session.isRecording())
    {
        session.locate (position);
        return;
    }

    // While it records, recording goes on from there, as Ableton Live's does after a jump: what was recorded so far is kept
    // as Stop keeps it, a Record step of its own (after the drag under way, if there is one, which its Escape would otherwise
    // take back), and another take starts where the playhead lands.
    session.locateWhileRecording (position,
                                  [this] (std::unique_ptr<Take> take)
                                  {
                                      take->end();
                                      session.placeTake (std::move (take));
                                  });
}
} // namespace phazite
