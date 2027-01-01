// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Comparison.h"

#include <algorithm>
#include <cmath>

namespace phazite::engine
{
namespace
{
    // Adds a channel into another at a gain going evenly from one value to another over the stretch.
    void addMoving (float* destination, const float* source, float from, float to, int numSamples) noexcept
    {
        if (juce::exactlyEqual (from, to))
        {
            if (! juce::exactlyEqual (to, 0.0f))
                juce::FloatVectorOperations::addWithMultiply (destination, source, to, numSamples);

            return;
        }

        const auto step = (to - from) / (float) numSamples;

        for (int i = 0; i < numSamples; ++i)
            destination[i] += source[i] * (from + step * (float) (i + 1));
    }
} // namespace

void ComparisonState::prepare (double rate, int blockSize)
{
    sampleRate = rate;
    maximumBlockSize = blockSize;
    songMeter.prepare (rate, blockSize);
    versionMeter.prepare (rate, blockSize);
    sound.setSize (2, blockSize);
    scratch.setSize (2, blockSize * 9 + 16); // a file at up to 8 times the engine's rate (AudioRegion.h)
}

void ComparisonState::hear (bool version) noexcept
{
    if (version)
    {
        heard.store (Heard::version, std::memory_order_release);
    }
    else
    {
        // The song in the version's place, compared with it; heard as it is, outside a comparison, it stays so.
        auto inItsPlace = Heard::version;
        heard.compare_exchange_strong (inItsPlace, Heard::songCompared, std::memory_order_acq_rel);
    }

    switchesAsked.fetch_add (1, std::memory_order_acq_rel);
}

void ComparisonState::end() noexcept
{
    heard.store (Heard::song, std::memory_order_release);
    songMeter.reset();
    versionMeter.reset();
}

void ComparisonState::match() noexcept
{
    const auto song = songMeter.getReadings().integrated, version = versionMeter.getReadings().integrated;
    const auto areKnown = song.has_value() && version.has_value();

    // How much louder the version is (quieter, below 0), in LU: that much off the louder of the two.
    const auto louder = areKnown ? *version - *song : 0.0f;
    songGain = juce::Decibels::decibelsToGain (std::min (0.0f, louder));
    versionGain = juce::Decibels::decibelsToGain (-std::max (0.0f, louder));
    matchWanted = ! areKnown;
}

void ComparisonState::process (const AudioRegion& bounce, const TempoMap& songTempo, const TempoMap& versionTempo, const float* const* song,
                               float* const* outputs, int numOutputs, std::int64_t songSample, int numSamples, bool playing) noexcept
{
    numOutputs = std::min (numOutputs, 2);

    // Longer than it was prepared for (it never is: the engine plays its blocks in parts of the prepared size): the song.
    if (numSamples > maximumBlockSize)
    {
        for (int channel = 0; channel < numOutputs; ++channel)
            if (outputs[channel] != nullptr)
                juce::FloatVectorOperations::add (outputs[channel], song[channel], numSamples);

        return;
    }

    // A switch: the gains matched again, and the bounce found again at the song's beat.
    if (const auto asked = switchesAsked.load (std::memory_order_acquire); asked != switchesTaken)
    {
        switchesTaken = asked;
        matchWanted = true;
        nextSongSample = -1;
    }

    const auto now = heard.load (std::memory_order_acquire);

    // The bounce sounds while the song plays, and a block longer as it stops, over which it fades out.
    const auto stopping = ! playing && playedVersionGain > 0.0f;

    if (playing)
    {
        // Where the bounce is: the song's beat in the version's time after a jump, a start or a switch; on from there.
        if (songSample != nextSongSample)
            position = std::llround (versionTempo.toSamples (songTempo.toBeats ((double) songSample)));

        nextSongSample = songSample + numSamples;
    }
    else
    {
        nextSongSample = -1; // playback starting finds the bounce again
    }

    if (playing || stopping)
    {
        sound.clear (0, numSamples);
        float* channels[] = { sound.getWritePointer (0), sound.getWritePointer (1) };
        bounce.play (channels, position, numSamples, sampleRate, false, scratch, { .continuesOnly = stopping });
        position += numSamples;
    }

    if (playing)
    {
        // Both measured as they are, before their gains; which are matched after, as the meters start again here once a
        // comparison has ended (end()).
        const float* versionSound[] = { sound.getReadPointer (0), sound.getReadPointer (1) };
        songMeter.process (song, 2, numSamples);
        versionMeter.process (versionSound, 2, numSamples);

        if (matchWanted)
            match();
    }

    const auto toSong = ! playing || now == Heard::song ? 1.0f : now == Heard::version ? 0.0f : songGain;
    const auto toVersion = playing && now == Heard::version ? versionGain : 0.0f;

    for (int channel = 0; channel < numOutputs; ++channel)
    {
        if (outputs[channel] == nullptr)
            continue;

        addMoving (outputs[channel], song[channel], playedSongGain, toSong, numSamples);

        if (playing || stopping)
            addMoving (outputs[channel], sound.getReadPointer (channel), playedVersionGain, toVersion, numSamples);
    }

    playedSongGain = toSong;
    playedVersionGain = toVersion;
}
} // namespace phazite::engine
