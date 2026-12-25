// SPDX-License-Identifier: AGPL-3.0-or-later
// What plays a song, as editing sees it: what editing asks of it, and what it tells it to do. What plays the song sets it on
// the song while it is there (Song::setPlaying()). A song that nobody plays has none (one outside a project, a copy, an old
// version's as it is bounced or exported): it is stopped, its playhead where playback starts, and what would be told is told
// to nobody. Message thread.
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"

namespace phazite
{
class Playing
{
public:
    virtual ~Playing() = default;

    // Whether the song plays, and where its playhead is.
    virtual bool isPlaying() const = 0;
    virtual BeatPosition getPlayhead() const = 0;

    // Whether it records: from Record until it stops, the count-in too.
    virtual bool isRecording() const = 0;

    // The track that live MIDI is sent to, as it was set last, there or not; none before one was set.
    virtual TrackID getLiveTrack() const = 0;

    // The playhead put elsewhere, from where the song plays on if it plays. While it records, recording goes on from there:
    // what it recorded so far is kept as Stop keeps it, in a step of its own, and another take starts there.
    virtual void movePlayhead (BeatPosition) = 0;
};
} // namespace phazite
