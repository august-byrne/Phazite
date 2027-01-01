// SPDX-License-Identifier: AGPL-3.0-or-later
// What is played live into tracks' instruments (the computer keyboard, a MIDI input, the piano roll's guide notes), as the
// engine plays it: pushed from any thread, taken by the audio thread into each part of a block at its sample, so that live
// notes keep their timing (at a block's delay); followed, so that what a track holds live can be let go of; and what is
// recordable handed back to the message thread as it was played (Capture, a take). Real-time safe on the audio thread.
#pragma once

#include "EventQueue.h"
#include "Plan.h"
#include "devices/core/Processor.h"

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace phazite::engine
{
class LiveInput
{
public:
    LiveInput();

    // Message thread, while no block plays: the engine's rate, which places what is taken in a part.
    void prepare (double sampleRate) noexcept { rate = sampleRate; }

    // Any thread: a note or controller into a track's instrument from a source (a number its caller gives each: an input),
    // from the next part on (Engine::playLive()); or what a source holds live on a track let go of, or what every source
    // does (Engine::endLive()). Dropped if 1024 wait already.
    void play (std::int64_t track, devices::NoteEvent, bool recordable, int source) noexcept;
    void endHeld (std::int64_t track, int source = everySource) noexcept;
    static constexpr int everySource = -1;

    // A note played live, as the engine played it: into a track, at the engine's clock as it came in, and where the song
    // was then, or -1 while it was stopped or counting in.
    struct PlayedEvent
    {
        std::int64_t track = 0;
        devices::NoteEvent event {};
        std::int64_t clock = 0, songSample = -1;
    };

    // Message thread (one reader): the recordable notes played live since it last asked, as many as fit, oldest first;
    // how many. Once 4,096 wait, those played after them are lost.
    int takePlayed (std::span<PlayedEvent>) noexcept;
    static constexpr int maximumPlayed = 4096;

    // A live event waiting, or taken into the part played at its sample.
    struct Event
    {
        std::int64_t track = 0;
        devices::NoteEvent event {};
        double milliseconds = 0.0;
        bool recordable = true;
        bool endsLive = false; // endHeld(): what the source holds live on the track lets go (every source's, for everySource)
        int source = 0;
    };

    // Where a part starts: at the engine's clock, and where the song is then, if it plays (not stopped, nor counting in).
    struct Place
    {
        std::int64_t clock = 0, sample = 0;
        bool playing = false;
    };

    // The audio thread, as a part with a plan starts: what came since the last part, each in the part as far as it came
    // after the last part started, those that waited for a landing and the ends that waited for a plan first; followed and
    // recorded, where the song was as the part before started (the plan's loop, round which it plays). From the part's
    // place on.
    void take (const Plan&, int numSamples, Place) noexcept;

    // The audio thread, as a part starts held where a jump landed: none taken, those that come waiting in their queue for
    // where it lands (land()), from now; from the part's place on.
    void waitForLanding (Place) noexcept;

    // The audio thread, as a jump lands in a part and is held there: those taken into the part after where it landed,
    // which the part doesn't play, played where it lands (or with the next taken, if it ends otherwise), before those that
    // waited in the queue. Followed and recorded as they were taken.
    void keepForLanding (int from) noexcept;

    // The audio thread, as a part held from its start lands at a sample of it: the rest of the part's, as a part of their
    // own would take them, at their places in it; the song where it lands (at the engine's clock of the part's start).
    void land (const Plan&, int offset, int numSamples, std::int64_t partClock, std::int64_t sample) noexcept;

    // The audio thread, as a jump lands in a part: what the next part takes, timed from this one's start, came where the
    // song is from here, if it plays there (rather than count in first).
    void setPartSample (std::int64_t sample, bool plays) noexcept
    {
        lastPart.sample = sample;
        lastPart.playing = plays;
    }

    // The audio thread, while there is no plan (a render has the song's plug-ins): what comes is dropped as it comes, but
    // for what lets go (a note's end, a controller), each once, which plays as a plan comes again.
    void dropWithoutPlan() noexcept;

    // The audio thread: those taken into the part played, each at its sample.
    std::span<const Event> getEvents() const noexcept { return { events.data(), (size_t) numEvents }; }

    // The audio thread, as a part plays, after it was taken: whether any source holds a note or a pedal live on a track, as
    // the part took them (those of a track past what it follows aren't known).
    bool holdsLive (std::int64_t track) const noexcept;

private:
    double rate = 44100.0;

    EventQueue<Event, 1024> queue;
    std::array<Event, 256> events {};
    int numEvents = 0;
    double lastBlockMilliseconds = 0.0;

    // Those taken into the part a hold started in, after where it started (keepForLanding()). As many as a part takes, so
    // it is never full.
    std::array<Event, 256> landing {};
    int numLanding = 0;

    // What lets go among those that came while there was no plan, each once, for the next part with a plan.
    std::array<Event, 256> endsWaiting {};
    int numEndsWaiting = 0;

    // What each source holds live on each track (the notes it played live into it, each by its channel and pitch, channel x
    // 128 + pitch, as often as it was started, and the channels whose pedal it holds down, a bit for each), as the audio
    // thread takes them, for endHeld(), which ends those alone, each on its own channel: never the song's own notes or pedal.
    // As many tracks and sources at once as fit; one played live past them isn't followed.
    struct Hold
    {
        std::int64_t track = 0;
        int source = 0;
        std::array<std::uint8_t, 16 * 128> notes {};
        int numNotes = 0;
        std::uint16_t pedalsDown = 0;
    };

    std::array<Hold, 16> holds {};
    int numHolds = 0;
    void follow (const Event&) noexcept;
    bool isHeld (std::int64_t track, int key) const noexcept; // by any source

    // The ends a source let go of while another source still held the same note on the track (its channel and pitch), as
    // often as it had started it: the instrument has them once no source holds the note any more, so that the note sounds
    // on for the other source and never past it. As many as fit; one past them ends at once.
    struct Owed
    {
        std::int64_t track = 0;
        int key = 0, times = 0;
    };

    std::array<Owed, 128> owed {};
    int numOwed = 0;
    bool owe (std::int64_t track, int key, int times) noexcept; // whether there was room
    void payOwed (const Event& end) noexcept;                   // those on its track that no source holds now

    void add (Event, std::int64_t loopStart, std::int64_t loopEnd) noexcept; // into the part, and recorded
    void endHolds (const Event& end, std::int64_t loopStart, std::int64_t loopEnd) noexcept;
    bool put (const Event&) noexcept; // into the part, unless it is full
    void record (const Event&, std::int64_t loopStart, std::int64_t loopEnd) noexcept;

    // The notes played live as they came out (takePlayed()), in a lock-free queue the audio thread alone fills; and the
    // last part played, from whose start the live notes taken in a part came in.
    juce::AbstractFifo playedFifo { maximumPlayed };
    std::vector<PlayedEvent> played;
    Place lastPart;
};
} // namespace phazite::engine
