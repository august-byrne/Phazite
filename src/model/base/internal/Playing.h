// SPDX-License-Identifier: AGPL-3.0-or-later
// What plays a song, as editing sees it: what editing asks of it, and what it tells it to do. What plays the song sets it on
// the song while it is there (Song::setPlaying()). A song that nobody plays has none (one outside a project, a copy, an old
// version's as it is bounced or exported): it is stopped, its playhead where playback starts, and what would be told is told
// to nobody. Message thread.
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"

#include <juce_core/juce_core.h>
#include <optional>
#include <vector>

namespace phazite
{
class LoadedPlugins;
struct ParameterRef;
struct TempoMapValue;

class Playing
{
public:
    virtual ~Playing() = default;

    // Whether the song plays, and where its playhead is.
    virtual bool isPlaying() const = 0;
    virtual BeatPosition getPlayhead() const = 0;

    // Whether it records: from Record until it stops, the count-in too.
    virtual bool isRecording() const = 0;

    // Whether a render has the song's plug-ins (an export, a freeze, Bounce in Place), during which nothing of the song plays.
    virtual bool isRendering() const = 0;

    // The value a parameter that automation or modulation moves played last, with its modulation or without it; none for one
    // that nothing moves, or that hasn't played.
    virtual std::optional<float> getPlayedValue (const ParameterRef&, bool withModulation) const = 0;

    // How late a device's sound comes out, in seconds: none for one that is off, or that Low Latency bypasses.
    virtual double getLatencySeconds (DeviceID) const = 0;

    // The track that live MIDI is sent to, as it was set last, there or not; none before one was set.
    virtual TrackID getLiveTrack() const = 0;

    // The song's hosted plug-ins as it has them loaded (model/plugins/internal/LoadedPlugins.h).
    virtual LoadedPlugins& getPlugins() = 0;

    // The playhead put elsewhere, from where the song plays on if it plays. While it records, recording goes on from there:
    // what it recorded so far is kept as Stop keeps it, in a step of its own, and another take starts there.
    virtual void movePlayhead (BeatPosition) = 0;

    // Playback started, from where the song starts playing (model/transport/internal/Playhead.h: getPlayStartBeat()); and
    // stopped, a recording with it, the playhead back there.
    virtual void play() = 0;
    virtual void stop() = 0;

    // Another song has taken this one's place (a version opened, or Now again): where it plays on, the controllers, the bend
    // and the programs that its notes have there are played at once, as where playback jumps. Nothing while it is stopped.
    virtual void chaseControls() = 0;

    // Notes heard on a track, through its devices, on a MIDI channel (1 to 16), until they are stopped: what is tried while
    // editing, which nothing records. Whether they are heard: not on a song that isn't the one played now.
    virtual bool playNotes (TrackID, const std::vector<int>& pitches, int velocity, int channel) = 0;
    virtual void stopNotes (TrackID) = 0;

    // One of a drum sampler's pads heard once, at full velocity.
    virtual void playPad (DeviceID drumSampler, int pad) = 0;

    // Whether a parameter learns from MIDI: every controller that can be linked goes to the song's MIDI links then
    // (model/midi/internal/MidiLinks.h), not to what live MIDI plays, as the linked ones always do.
    virtual void setMidiLearning (bool) = 0;

    // The links as they are now followed at once, as they are otherwise at the next turn of the message loop after a change:
    // for a link that has to hold before the next controller comes. Never from a listener's call, as the links are read here.
    virtual void followMidiLinks() = 0;

    // A version's bounce that plays beside the song, in time with it, where each beat is in it by the version's tempo map: put
    // there, in another's place if one was, and taken away. The song is heard until the bounce is asked for.
    virtual void setBounceBeside (const juce::File& bounce, const TempoMapValue&) = 0;
    virtual void clearBounceBeside() = 0;

    // Whether the bounce beside the song is heard in the song's place. Hearing it compares the two: the louder is turned down
    // to the other, the song too once it is heard again. Nothing without a bounce.
    virtual void hearBounce (bool) = 0;

    // The comparison with the bounce ends: the song is heard, at its own level again. The bounce stays beside it, to be heard
    // again at once. From a listener's call too, as nothing of the song is read here.
    virtual void endComparison() = 0;
};
} // namespace phazite
