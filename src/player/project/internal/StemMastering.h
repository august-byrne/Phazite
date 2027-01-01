// SPDX-License-Identifier: AGPL-3.0-or-later
// A song's stems with the sound its master gives the song, so that together they are the finished song again: for a share
// link, whose page plays the song itself while every stem is on and the stems once one is off, where nothing may jump.
//
// The master's devices play all stems at once, so that no stem has a sound of its own behind them. What each gets is worked
// out from the finished song and the sum of its stems as they reach the master, in pieces of 85 ms that overlap, one every
// 21 ms, and in each of them for every frequency:
// - what the master makes of that sum over about a tenth of a second, louder or quieter and its phase turned (an equalizer, a
//   compressor, a limiter), every stem gets alike;
// - what the song has besides (a saturation's overtones, a reverb) the stems share, each by how loud it is there and then.
// So they add up to the song whatever the master does. A stem that is silent stays silent, until all of them have been for
// three seconds: what still rings on then, of a long reverb, they share alike. And one of them may be louder than full scale
// where the song isn't, if the master is pushed hard. The longer a piece, the better it tells the frequencies apart, and the
// more of a hit sounds before it does; and the longer the time compared, the less of the other stems each one has, and the
// worse it follows a compressor: both were chosen by measuring (docs/design/sharing.md).
#pragma once

#include "engine/core/Workers.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace phazite
{
// Calls a function with each number from 0 to count - 1, on this thread and the workers, and returns once all are done.
template <typename Function>
void runOnWorkers (engine::Workers& workers, int count, Function function)
{
    workers.run (count, [] (void* context, int index) noexcept { (*static_cast<Function*> (context)) ((size_t) index); }, &function);
}

class StemMastering
{
public:
    static constexpr int blockSize = 32768; // samples it takes and gives at once
    static constexpr int latency = 5120;    // samples that what it gives comes late

    // For a song at 48 kHz with so many stems.
    explicit StemMastering (int numStems);
    ~StemMastering();

    // The song's next blockSize samples and those of each of its stems as they reach the master, two channels each. The
    // stems as the song has them take the place of these, `latency` samples late. The workers share the work, and how many
    // they are makes no difference to what comes out.
    void process (const juce::AudioBuffer<float>& song, std::vector<juce::AudioBuffer<float>>& stems, engine::Workers&);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE (StemMastering)
};
} // namespace phazite
