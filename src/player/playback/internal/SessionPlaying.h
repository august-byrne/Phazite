// SPDX-License-Identifier: AGPL-3.0-or-later
// A playback session as editing sees it: its song's Playing (model/base/internal/Playing.h), which the session sets on the song
// as it joins the sessions (PlaybackSession.h: findSession()) and takes off as it leaves them. Whether the song plays, where its
// playhead is and what a parameter played are the engine's to say while it plays this project
// (PlaybackSession::isPlayingProject()): while it plays another, this one is stopped, its playhead where playback starts,
// nothing moves it, and no note or pad of it is heard. The rest is the session's own, whatever the engine plays.
#pragma once

#include "model/base/internal/Playing.h"

#include <juce_core/juce_core.h>
#include <optional>
#include <vector>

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
    bool isRendering() const override;
    std::optional<float> getPlayedValue (const ParameterRef&, bool withModulation) const override;
    double getLatencySeconds (DeviceID) const override;
    TrackID getLiveTrack() const override;
    LoadedPlugins& getPlugins() override;
    void movePlayhead (BeatPosition) override;
    void play() override;
    void stop() override;
    void chaseControls() override;
    bool playNotes (TrackID, const std::vector<int>& pitches, int velocity, int channel) override;
    void stopNotes (TrackID) override;
    void playPad (DeviceID drumSampler, int pad) override;
    void setMidiLearning (bool) override;
    void followMidiLinks() override;
    void setBounceBeside (const juce::File& bounce, const TempoMapValue&) override;
    void clearBounceBeside() override;
    void hearBounce (bool) override;
    void endComparison() override;

private:
    PlaybackSession& session;

    JUCE_DECLARE_NON_COPYABLE (SessionPlaying)
};
} // namespace phazite
