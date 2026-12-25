// SPDX-License-Identifier: AGPL-3.0-or-later
// A playback session as editing sees it: its song's Playing (model/base/internal/Playing.h), which the session sets on the song
// as it joins the sessions (PlaybackSession.h: findSession()) and takes off as it leaves them. Whether the song plays and where
// its playhead is are the engine's to say while it plays this project (PlaybackSession::isPlayingProject()): while it plays
// another, this one is stopped, its playhead where playback starts, and nothing moves it. Whether it records, and the track that
// live MIDI is sent to, are the session's own, whatever the engine plays.
#pragma once

#include "model/base/internal/Playing.h"

#include <juce_core/juce_core.h>

namespace phazite
{
class PlaybackSession;

class SessionPlaying final : public Playing
{
public:
    explicit SessionPlaying (PlaybackSession&);

    bool isPlaying() const override;
    BeatPosition getPlayhead() const override;
    bool isRecording() const override;
    TrackID getLiveTrack() const override;
    void movePlayhead (BeatPosition) override;

private:
    PlaybackSession& session;

    JUCE_DECLARE_NON_COPYABLE (SessionPlaying)
};
} // namespace phazite
