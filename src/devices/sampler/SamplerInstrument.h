// SPDX-License-Identifier: AGPL-3.0-or-later
// An instrument the sampler plays in its Instrument mode: many recordings, each on a range of keys and velocities with how it
// plays there (a region), as an SFZ file describes one. Plain data, made off the audio thread with make(), which puts every
// field within its range and finds each key's regions, and never changed once made: the sampler reads it on the audio thread
// (Sampler::setInstrument()). Its recordings are sources (devices/core/SampleSource.h), which may hold their samples in
// memory or read them from a file as they play.
#pragma once

#include "devices/core/SampleSource.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace phazite::devices
{
class SamplerInstrument
{
public:
    static constexpr int maxRegions = 16384;
    static constexpr int maxSources = 4096;

    // How a region's recording plays round a loop: not at all; from its loop's end back to its start for as long as it
    // sounds, its release too (SFZ's loop_continuous); or only while its key or the sustain pedal holds it, then on past the
    // loop's end to the region's end as it lets go (loop_sustain).
    enum class Loop
    {
        none,
        continuous,
        whileHeld
    };

    // What plays a region: its key going down, or its key coming up (a release sound, such as a piano's dampers), which plays
    // as long as the key was held left it (decayPerSecond).
    enum class Trigger
    {
        keyDown,
        keyUp
    };

    // When the sustain pedal (MIDI controller 64, down at a value of 64 or more) lets a region play: always, only while it is
    // down, or only while it is up; where it is as its key goes down, or for a release sound where it is as its key comes up
    // (though a release sound under the pedal waits for it to come up before it plays).
    enum class Pedal
    {
        any,
        down,
        up
    };

    // One recording on a range of keys and velocities. Each field's unit and range are in its comment; make() puts what is
    // outside into the range (the nearest end), and what isn't a number at its default.
    struct Region
    {
        int source = 0; // its recording: its place among the instrument's sources

        // The keys it plays on and the velocities it plays at, each range with both its ends: MIDI notes 0 to 127 and
        // velocities 1 to 127 (a note's velocity from 0 to 1 is taken as round (127 v), at least 1). Ends given the wrong way
        // round are swapped.
        int lowKey = 0, highKey = 127;
        int lowVelocity = 1, highVelocity = 127;

        // Its pitch: the key it plays at its recording's own pitch (0 to 127), how far a key moves it (cents a key, -1200 to
        // 1200: 100 for a pitched recording, 0 for an unpitched hit), and its tuning (cents, -9600 to 9600).
        int rootKey = 60;
        float keyTracking = 100.0f;
        float tune = 0.0f;

        // Its level, in decibels (-144 to 24: -120 and under is silence), and where it sits, from -1 (left) to 1 (right), the
        // middle at its level (as the mixer's pan: constant power, a stereo recording's sides turned as a balance).
        float volume = 0.0f;
        float pan = 0.0f;

        // What of its recording it plays, in its samples: from start to end, end not played (a sample past the last that
        // plays: SFZ's end + 1), at most to the recording's end (toTheEnd, as until set); one that plays no sample plays
        // nothing.
        std::int64_t start = 0;
        std::int64_t end = toTheEnd;

        // Its loop, in its recording's samples, from loopStart to loopEnd, loopEnd not played (SFZ's loop_end + 1): within
        // what it plays, at least 32 samples long, or none.
        Loop loop = Loop::none;
        std::int64_t loopStart = 0, loopEnd = 0;

        // Whether it plays to its end however short the note (SFZ's one_shot): no release as its key comes up, and no loop.
        bool oneShot = false;

        // Its amplitude envelope: delay, attack, hold, decay and release in seconds (0 to 100), sustain a level from 0 to 1. The
        // attack rises in a straight line; the decay and the release fall as an analog envelope's do, landing as their time is
        // up.
        float delay = 0.0f, attack = 0.0f, hold = 0.0f, decay = 0.0f, sustain = 1.0f, release = 0.001f;

        // How much a softer note is turned down, from 0 (not at all) to 1 (fully, along the square of the velocity, as the
        // sampler's own Velocity at 100 %).
        float velocityAmount = 1.0f;

        // What plays it, and for a release sound how fast its level falls with the time its key was held: decibels a second
        // (0 to 200). A release sound that comes to -120 dB or under by then doesn't play, nor one for a key that comes up
        // without having gone down.
        Trigger trigger = Trigger::keyDown;
        float decayPerSecond = 0.0f;

        // Round robin: it plays at one key-down in sequenceLength on each of its keys (1 to 100), at the sequencePosition-th
        // of them (counted from 1), every key-down on that key counted, at any velocity. SFZ players keep one count for each
        // region, across all its keys: for a region on one key the two are the same; one on several keys goes round on each
        // of them apart here, over the key-downs of all of them there. And at random, as alternatives: it plays where a
        // number drawn for each key-down from 0 to 1 lies in
        // [lowChance, highChance) (each from 0 to 1; a high end of 1 takes the top of the range in).
        int sequenceLength = 1, sequencePosition = 1;
        float lowChance = 0.0f, highChance = 1.0f;

        // Its group, and the group whose regions cut it off as they start (a closed hi-hat cutting the open one): 0 for none
        // (any other number, 1 to 4294967295, is a group). A region doesn't cut one that starts with it.
        std::uint32_t group = 0, offBy = 0;

        // When the sustain pedal lets it play.
        Pedal pedal = Pedal::any;

        static constexpr std::int64_t toTheEnd = std::numeric_limits<std::int64_t>::max();
    };

    // An instrument of its sources and regions, every field put within its range (and loops, starts and ends within each
    // recording); a region whose source isn't one of them, or whose recording has no channel or no sample, plays nothing and
    // is left out. Nullptr, refused, for more than maxRegions regions or maxSources sources. Not on the audio thread.
    static std::shared_ptr<const SamplerInstrument> make (std::vector<std::shared_ptr<SampleSource>> sources, std::vector<Region> regions);

    std::span<const std::shared_ptr<SampleSource>> getSources() const noexcept { return sources; }
    std::span<const Region> getRegions() const noexcept { return regions; }

    // Audio thread: the regions a key's going down or coming up may play, by their places among the regions, in order:
    // those whose keys hold it, whatever else they ask.
    std::span<const std::uint16_t> getRegionsOn (int key, Trigger) const noexcept;

    // The longest release among its regions, in seconds: how long its notes ring on after their keys and the pedal let
    // go, but for recordings played to their ends.
    float getLongestRelease() const noexcept { return longestRelease; }

private:
    SamplerInstrument() = default;

    std::vector<std::shared_ptr<SampleSource>> sources;
    std::vector<Region> regions;

    // Each key's regions for each trigger: from starts[key] to starts[key + 1] in onKeys (the key-down regions' first, then
    // the key-up regions'), so that a note finds its regions without looking through the others.
    std::vector<std::uint16_t> onKeys;
    std::vector<std::uint32_t> starts; // 2 x 128 + 1
    float longestRelease = 0.0f;
};
} // namespace phazite::devices
