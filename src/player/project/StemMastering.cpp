// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/StemMastering.h"
#include "devices/dsp/Fft.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace phazite
{
namespace
{
    using devices::dsp::Fft;

    constexpr int order = 12, size = 1 << order, hop = size / 4; // a piece's samples, and how far on the next one begins
    constexpr int numBins = size / 2 + 1;                        // its frequencies
    constexpr int reach = 2;                                     // the pieces on either side that one is compared with
    constexpr int numPieces = StemMastering::blockSize / hop;    // those a block begins
    constexpr int numHeld = 2 * reach + numPieces;               // and the last ones before it, which those are compared with

    static_assert (StemMastering::latency == size - hop + reach * hop);

    constexpr float nothing = 1.0e-4f;    // the power of a tone 99 dB under full scale, under which the master isn't heard
    constexpr float opposed = 1.0e-3f;    // of the stems' powers: what their sum has at least, where they cancel each other out
    constexpr float remembered = 1.0e-6f; // how much a stem's loudness a moment ago counts beside what sounds now
    constexpr float fading = 0.86f;       // from one piece to the next: 30 dB in a second
    constexpr float loudest = 1000.0f;    // 60 dB over full scale

    using Bins = std::array<float, (size_t) numBins>;
    using Channels = std::array<Bins, 2>;

    // A piece of stereo sound, by its frequencies.
    struct Piece
    {
        Channels re {}, im {};
    };

    // A song's piece beside the sum of its stems': what the master's part is worked out of.
    struct Comparison
    {
        Piece sum;
        Channels crossRe {}, crossIm {}; // the song by the sum's conjugate
        Channels power {};               // the sum's
        Channels stemsPower {};          // and the stems', added up
    };

    // What the master makes of a piece: of every stem, and what they share, each by its weight.
    struct Change
    {
        Piece gain;
        Piece rest;
        Bins perWeight {};
    };
} // namespace

struct StemMastering::Impl
{
    struct Sound
    {
        juce::AudioBuffer<float> samples { 2, size - hop + blockSize }; // the block, after the end of the one before
        std::vector<Piece> pieces = std::vector<Piece> ((size_t) numHeld);

        Sound() { samples.clear(); }
    };

    struct Stem
    {
        Sound sound;
        std::vector<Bins> power = std::vector<Bins> ((size_t) numHeld);    // of each piece, both channels'
        std::vector<Bins> weight = std::vector<Bins> ((size_t) numPieces); // in what is shared out, of each piece this block finishes
        Bins lately {};                                                    // how loud it was a moment ago
        juce::AudioBuffer<float> made { 2, size - hop + blockSize };       // what comes of it, whole for a block's length

        Stem() { made.clear(); }
    };

    explicit Impl (int numStems)
        : stems ((size_t) numStems)
    {
        // The root of a Hann window, for the way there and the way back: its squares add up to one, a piece every quarter.
        for (int i = 0; i < size; ++i)
            window[(size_t) i] = (float) (std::sin (juce::MathConstants<double>::pi * i / size) / std::sqrt (2.0));
    }

    // The pieces that begin in a block. Both channels go through one transform, the right one as the imaginary part, and
    // are told apart after it by what each has at a frequency and at its mirrored one. A sample louder than any, or one
    // that is no number, is taken for silence: what comes of it would last.
    void takePieces (Sound& sound, const juce::AudioBuffer<float>& block) const
    {
        constexpr int before = size - hop;

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* const samples = sound.samples.getWritePointer (channel);
            std::copy_n (samples + blockSize, before, samples);
            std::transform (block.getReadPointer (channel), block.getReadPointer (channel) + blockSize, samples + before,
                            [] (float sample) { return std::abs (sample) < loudest ? sample : 0.0f; });
        }

        std::copy_n (sound.pieces.end() - 2 * reach, 2 * reach, sound.pieces.begin());
        std::array<Fft::Complex, (size_t) size> points;

        for (int i = 0; i < numPieces; ++i)
        {
            const auto *const left = sound.samples.getReadPointer (0, i * hop), *const right = sound.samples.getReadPointer (1, i * hop);

            for (size_t n = 0; n < points.size(); ++n)
                points[n] = { left[n] * window[n], right[n] * window[n] };

            fft.perform (points.data(), points.data(), false);
            auto& piece = sound.pieces[(size_t) (2 * reach + i)];

            for (size_t k = 0; k < (size_t) numBins; ++k)
            {
                const auto here = points[k], mirrored = points[(points.size() - k) % points.size()];
                piece.re[0][k] = 0.5f * (here.real() + mirrored.real());
                piece.im[0][k] = 0.5f * (here.imag() - mirrored.imag());
                piece.re[1][k] = 0.5f * (here.imag() + mirrored.imag());
                piece.im[1][k] = 0.5f * (mirrored.real() - here.real());
            }
        }
    }

    // How loud a stem is at each frequency of each piece, and its weight in what is shared out: by its loudness there, over
    // three pieces; and where every stem has just fallen silent, a reverb of the master's still sounding, by what it was.
    static void weigh (Stem& stem)
    {
        std::copy_n (stem.power.end() - 2 * reach, 2 * reach, stem.power.begin());

        for (size_t i = (size_t) (2 * reach); i < (size_t) numHeld; ++i)
        {
            const auto& [re, im] = stem.sound.pieces[i];

            for (size_t k = 0; k < (size_t) numBins; ++k)
                stem.power[i][k] = re[0][k] * re[0][k] + im[0][k] * im[0][k] + re[1][k] * re[1][k] + im[1][k] * im[1][k];
        }

        for (size_t i = 0; i < (size_t) numPieces; ++i)
        {
            const auto* const powers = &stem.power[i + (size_t) reach];

            for (size_t k = 0; k < (size_t) numBins; ++k)
            {
                const auto loudness = (powers[-1][k] + powers[0][k] + powers[1][k]) / 3.0f;
                stem.lately[k] = std::max (loudness, fading * stem.lately[k]);
                stem.weight[i][k] = loudness + remembered * stem.lately[k] + 1.0e-20f;
            }
        }
    }

    // The song's piece beside its stems' sum.
    void compare (size_t index)
    {
        auto& [sum, crossRe, crossIm, power, stemsPower] = comparisons[index];
        sum = {};
        stemsPower = {};

        for (const auto& stem : stems)
        {
            const auto& [re, im] = stem.sound.pieces[index];

            for (size_t channel = 0; channel < 2; ++channel)
            {
                for (size_t k = 0; k < (size_t) numBins; ++k)
                {
                    sum.re[channel][k] += re[channel][k];
                    sum.im[channel][k] += im[channel][k];
                    stemsPower[channel][k] += re[channel][k] * re[channel][k] + im[channel][k] * im[channel][k];
                }
            }
        }

        const auto& [re, im] = song.pieces[index];

        for (size_t channel = 0; channel < 2; ++channel)
        {
            for (size_t k = 0; k < (size_t) numBins; ++k)
            {
                const auto sumRe = sum.re[channel][k], sumIm = sum.im[channel][k];
                crossRe[channel][k] = re[channel][k] * sumRe + im[channel][k] * sumIm;
                crossIm[channel][k] = im[channel][k] * sumRe - re[channel][k] * sumIm;
                power[channel][k] = sumRe * sumRe + sumIm * sumIm;
            }
        }
    }

    // What the master makes of a piece that this block finishes: the gain by which the stems' sum comes nearest to the song
    // over the pieces around it, and what is left then.
    void findChange (size_t i)
    {
        auto& [gain, rest, perWeight] = changes[i];
        const auto& piece = song.pieces[i + (size_t) reach];
        const auto& sum = comparisons[i + (size_t) reach].sum;

        for (size_t channel = 0; channel < 2; ++channel)
        {
            Bins crossRe {}, crossIm {}, power;
            power.fill (nothing);

            for (size_t near = i; near <= i + (size_t) (2 * reach); ++near)
            {
                const auto& comparison = comparisons[near];

                for (size_t k = 0; k < (size_t) numBins; ++k)
                {
                    crossRe[k] += comparison.crossRe[channel][k];
                    crossIm[k] += comparison.crossIm[channel][k];
                    power[k] += comparison.power[channel][k] + opposed * comparison.stemsPower[channel][k];
                }
            }

            for (size_t k = 0; k < (size_t) numBins; ++k)
            {
                const auto gainRe = crossRe[k] / power[k], gainIm = crossIm[k] / power[k];
                const auto sumRe = sum.re[channel][k], sumIm = sum.im[channel][k];
                gain.re[channel][k] = gainRe;
                gain.im[channel][k] = gainIm;
                rest.re[channel][k] = piece.re[channel][k] - (gainRe * sumRe - gainIm * sumIm);
                rest.im[channel][k] = piece.im[channel][k] - (gainRe * sumIm + gainIm * sumRe);
            }
        }

        perWeight = {};

        for (const auto& stem : stems)
            for (size_t k = 0; k < (size_t) numBins; ++k)
                perWeight[k] += stem.weight[i][k];

        for (auto& weight : perWeight)
            weight = 1.0f / weight;
    }

    // A stem as the song has it: a block of it, whole once the pieces that overlap there are added up.
    void make (Stem& stem, juce::AudioBuffer<float>& block) const
    {
        constexpr int after = size - hop;
        std::array<Fft::Complex, (size_t) size> points;

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* const samples = stem.made.getWritePointer (channel);
            std::copy_n (samples + blockSize, after, samples);
            std::fill_n (samples + after, blockSize, 0.0f);
        }

        for (int i = 0; i < numPieces; ++i)
        {
            const auto& [gain, rest, perWeight] = changes[(size_t) i];
            const auto& [re, im] = stem.sound.pieces[(size_t) (i + reach)];
            const auto& weight = stem.weight[(size_t) i];
            Piece made;

            for (size_t channel = 0; channel < 2; ++channel)
            {
                for (size_t k = 0; k < (size_t) numBins; ++k)
                {
                    const auto share = weight[k] * perWeight[k];
                    made.re[channel][k] =
                        gain.re[channel][k] * re[channel][k] - gain.im[channel][k] * im[channel][k] + share * rest.re[channel][k];
                    made.im[channel][k] =
                        gain.re[channel][k] * im[channel][k] + gain.im[channel][k] * re[channel][k] + share * rest.im[channel][k];
                }
            }

            // Both channels back through one transform, as they came.
            for (size_t k = 1; k + 1 < (size_t) numBins; ++k)
            {
                points[k] = { made.re[0][k] - made.im[1][k], made.im[0][k] + made.re[1][k] };
                points[points.size() - k] = { made.re[0][k] + made.im[1][k], made.re[1][k] - made.im[0][k] };
            }

            points.front() = { made.re[0].front(), made.re[1].front() };
            points[points.size() / 2] = { made.re[0].back(), made.re[1].back() };
            fft.perform (points.data(), points.data(), true);
            auto *const left = stem.made.getWritePointer (0, i * hop), *const right = stem.made.getWritePointer (1, i * hop);

            for (size_t n = 0; n < points.size(); ++n)
            {
                left[n] += points[n].real() * window[n];
                right[n] += points[n].imag() * window[n];
            }
        }

        for (int channel = 0; channel < 2; ++channel)
            block.copyFrom (channel, 0, stem.made, channel, 0, blockSize);
    }

    void process (const juce::AudioBuffer<float>& songBlock, std::vector<juce::AudioBuffer<float>>& blocks, engine::Workers& workers)
    {
        const juce::ScopedNoDenormals noDenormals; // as the workers have it
        const auto numStems = (int) stems.size();

        runOnWorkers (workers, numStems + 1,
                      [&] (size_t index)
                      {
                          if (index == stems.size())
                              return takePieces (song, songBlock);

                          takePieces (stems[index].sound, blocks[index]);
                          weigh (stems[index]);
                      });

        std::copy_n (comparisons.end() - 2 * reach, 2 * reach, comparisons.begin());
        runOnWorkers (workers, numPieces, [this] (size_t index) { compare ((size_t) (2 * reach) + index); });
        runOnWorkers (workers, numPieces, [this] (size_t index) { findChange (index); });
        runOnWorkers (workers, numStems, [&] (size_t index) { make (stems[index], blocks[index]); });
    }

    const Fft fft { order };
    std::array<float, (size_t) size> window {};
    Sound song;
    std::vector<Stem> stems;
    std::vector<Comparison> comparisons = std::vector<Comparison> ((size_t) numHeld);
    std::vector<Change> changes = std::vector<Change> ((size_t) numPieces);
};

StemMastering::StemMastering (int numStems)
    : impl (std::make_unique<Impl> (numStems))
{
    jassert (numStems > 0);
}

StemMastering::~StemMastering() = default;

void StemMastering::process (const juce::AudioBuffer<float>& song, std::vector<juce::AudioBuffer<float>>& stems, engine::Workers& workers)
{
    jassert (song.getNumSamples() == blockSize && stems.size() == impl->stems.size());
    impl->process (song, stems, workers);
}
} // namespace phazite
