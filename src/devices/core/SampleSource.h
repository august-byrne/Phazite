// SPDX-License-Identifier: AGPL-3.0-or-later
// A recording an instrument plays, as the audio thread reads it: its channels, its rate, its length, and its samples a run at
// a time, from wherever they are kept (all in memory, or read from a file ahead of where it plays). A device's voices read
// their recordings only through this, so that what keeps the samples can change without the device knowing.
//
// What the audio thread may call, each without waiting, locking, allocating or reading a file: getNumChannels(),
// getSampleRate(), getLength(), getSamples(), expect(), beginReading() and endReading(). Every other thread may call the
// first three, and endReading() for a device that goes (below). What else a source needs (opening its file, its reading
// thread) is its own business, behind its maker.
//
// One source may be read by several audio threads at once: an instrument (or a recording in two instruments) played by
// several devices, which the engine's worker threads play side by side. So what the audio thread calls works for each
// caller apart, without a lock; and beginReading() and endReading() are counted across every device that reads it (as many
// of each from all of them together).
//
// What a voice asks of it. A voice plays a stretch of the recording, from a start to an end (end not played), round a loop
// within it or not. It asks for no sample outside that stretch: what it reads between samples near the stretch's ends
// weighs silence there. While it loops, what it reads past the loop's end comes from the loop's start, and once it has gone
// round, what it reads before the loop's start comes from before the loop's end: so a source that reads ahead keeps
// at hand the loopReach samples from the loop's start and the loopReach before its end, which expect() says each block.
// A loop that goes round only while its key (or the pedal) holds it stops going round as the key lets go: from that block
// the voice reads on past the loop's end, through what follows it to the stretch's end, and expect() no longer says the
// loop. Nothing announces that turn, so a source that reads ahead goes on reading past the loop's end too, as well as
// keeping the loop's start, while such a voice loops.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>

namespace phazite::devices
{
class SampleSource
{
public:
    virtual ~SampleSource() = default;

    // How far a voice's reads reach round a loop's seam: the samples from the loop's start, and before its end, a source keeps
    // at hand while a voice loops.
    static constexpr int loopReach = 64;

    // One or two channels; a rate above 0; its length in samples, 0 or more. Fixed once it is made.
    virtual int getNumChannels() const noexcept = 0;
    virtual double getSampleRate() const noexcept = 0;
    virtual std::int64_t getLength() const noexcept = 0;

    // Audio thread: the samples of a channel from start on (0 <= start < getLength()), as many as it has at hand in one piece,
    // at most numSamples (at least 1; the voice asks for none past the end of what it plays), which it sets to how many it
    // gives; or nullptr where it has none of them at hand (a file read too late), numSamples then left as it was. What it
    // gives stays as it is until the block of the audio thread it was asked in ends: a reader asks again in the next block.
    // Asking says where the recording plays now.
    virtual const float* getSamples (int channel, std::int64_t start, int& numSamples) noexcept = 0;

    // Audio thread: a voice plays round a loop from loopStart to loopEnd (loopEnd not played), said again in each block for
    // as long as it does. It may ask at any moment for the loopReach samples from loopStart, and the loopReach before
    // loopEnd, though it doesn't read there now.
    virtual void expect (std::int64_t /* loopStart */, std::int64_t /* loopEnd */) noexcept {}

    // Audio thread: a voice begins to read the recording from a sample on, and a voice that read it has ended (one call
    // each, as many of each, whatever ends the voice). A device that goes while its voices read ends their reading as it is
    // destroyed, on the thread that destroys it, once no block plays it. What reads from a file keeps the start of what
    // plays, and reads ahead of each voice.
    virtual void beginReading (std::int64_t /* start */) noexcept {}
    virtual void endReading() noexcept {}
};

// A recording held whole in memory, which the tests and small instruments use: getSamples() gives the rest of what is asked
// from where it is asked, in one piece, and never nothing. It only reads what it holds, so any number of threads may read it
// at once.
class SamplesInMemory final : public SampleSource
{
public:
    // Its first two channels at most; a rate that isn't above 0 is taken as 44.1 kHz.
    SamplesInMemory (juce::AudioBuffer<float> samples, double sampleRate);

    int getNumChannels() const noexcept override { return audio.getNumChannels(); }
    double getSampleRate() const noexcept override { return rate; }
    std::int64_t getLength() const noexcept override { return audio.getNumSamples(); }
    const float* getSamples (int channel, std::int64_t start, int& numSamples) noexcept override;

    // What it holds, for what draws it.
    const juce::AudioBuffer<float>& getAudio() const noexcept { return audio; }

private:
    juce::AudioBuffer<float> audio;
    double rate;
};
} // namespace phazite::devices
