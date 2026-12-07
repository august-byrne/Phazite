// SPDX-License-Identifier: AGPL-3.0-or-later
// A convolution with long responses (seconds of them) at no latency, for the Reverb's Impulse space: the first taps of a
// response played directly, in the time domain, and the rest in partitions that grow the further into it they lie, each
// stage's in the frequency domain, uniformly partitioned, overlap-save, as William G. Gardner lays them out ("Efficient
// Convolution without Input-Output Delay", J. Audio Eng. Soc. 43 (3), 1995). Stage s, of partitions of P = 64 x 2^s
// samples, plays the taps from 2 P to 4 P, and the last stage, of the largest partitions, every tap from twice its size to
// the longest response. Both sides go into one complex transform, the left as its real part and the right as its
// imaginary part, and come out of one the same way.
//
// A stage takes in a partition of what came in once its P samples are in, and what that partition adds to the sound is
// due P samples later: so its work (the transform in, the products with each of the response's partitions, the transform
// out) is spread evenly over the P samples between, in small parts (the large transforms through SplitFft), done as the
// samples are played, and no block carries a large transform. What it plays doesn't depend on how the samples are cut
// into blocks, to the bit.
//
// What it plays through is a response (Response), made off the audio thread for a layout of stages (Layout, the
// convolution's own, from the longest response it takes) and handed over whole. A new one glides in: each stage works out
// both from the spectra of what came in that it holds (so the new one hears what came in before it, as the old one did)
// from its next partition on; once every stage has the new one's sound (at the largest partition's second line after it
// was given), the two are crossfaded in a straight line over the samples asked for, and the old one is let go of.
//
// Real-time safe once prepared: process(), reset(), setPlayed() and glideTo() allocate nothing and lock nothing.
#pragma once

#include "devices/dsp/Fft.h"
#include "devices/dsp/SplitFft.h"

#include <array>
#include <complex>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace phazite::devices::dsp
{
class StagedConvolution
{
public:
    using Complex = std::complex<float>;

    static constexpr int firstPartition = 64;             // the first stage's partitions, in samples
    static constexpr int directTaps = 2 * firstPartition; // the taps played directly
    static constexpr int largestPartition = 16384;        // the most a partition may be: Fft's transforms go to 32768
    static constexpr int mostLastPartitions = 64;         // the last stage's partitions, at most, while it may grow

    // The stages that play responses of up to so many taps: each stage's partitions' size, its first tap and how many
    // partitions it has at most (2 for each but the last). The last stage's partitions are the smallest power of two from
    // firstPartition up whose stage then needs mostLastPartitions or fewer, but no larger than largestPartition.
    struct Layout
    {
        int longest = 0;
        std::vector<int> sizes, starts, partitions;

        int getNumStages() const noexcept { return (int) sizes.size(); }
        int getLargest() const noexcept { return sizes.empty() ? firstPartition : sizes.back(); }
        bool operator== (const Layout&) const = default;
    };

    static Layout makeLayout (int longest);

    // A response as it plays: its first taps, reversed, for the direct part; and each stage's partitions' spectra, each the
    // transform of its P taps followed by P zeros, at 2 P points, of which the first P + 1 are kept. One side for a response
    // the same on both sides; two for one that plays the left to the left and the right to the right.
    struct Response
    {
        int length = 0, numSides = 1;
        std::array<std::vector<float>, 2> direct; // directTaps each, reversed, zeros past the response's end
        std::vector<int> partitions;              // each stage's partitions it has, from its first
        std::vector<int> offsets;                 // where each stage's partitions start in spectra, in points
        std::array<std::vector<Complex>, 2> spectra;
    };

    // A response of one side (the same on both) or two (sides.size()), `length` taps each (no more than the layout's longest
    // are taken). keepGoing, if given, is asked after each partition is transformed: false gives it up, and it returns
    // nullptr. Allocates; any thread.
    static std::unique_ptr<Response> makeResponse (const Layout&, std::span<const float* const> sides, int length,
                                                   const std::function<bool()>& keepGoing = {});

    // For responses of the layout. Allocates.
    void prepare (const Layout&);
    const Layout& getLayout() const noexcept { return layout; }

    // Silence in what it heard and in what it plays next. A glide under way puts the new response in whole. It writes
    // nothing of the spectra of what came in before: it forgets how many there are.
    void reset() noexcept;

    // The response it plays from here, put in at once, without a glide (nullptr for none): for a convolution that has heard
    // nothing since it was prepared or reset, where nothing of the old one could be heard.
    void setPlayed (const Response*) noexcept;

    // A response to glide to (nullptr for silence), between blocks and with no glide under way (isGliding()), the crossfade
    // over so many samples.
    void glideTo (const Response*, int fadeSamples) noexcept;

    bool isGliding() const noexcept { return gliding; }
    const Response* getPlayed() const noexcept { return slots[(size_t) playedSlot]; }
    const Response* getNext() const noexcept { return gliding ? slots[(size_t) (1 - playedSlot)] : nullptr; }

    // Whether it has heard anything since it was prepared or reset, and how many samples.
    bool hasHeard() const noexcept { return now > 0; }
    std::int64_t getSamplesHeard() const noexcept { return now; }

    // So many samples of one or two sides through the response, in to out (they may be the same).
    void process (const float* const* in, float* const* out, int numChannels, int length) noexcept;

    // For tests and benchmarks: the work done since it was prepared, in units of about five floating-point operations
    // (the transforms', the products' and the copies'; the direct part's is the same in every sample and isn't counted);
    // and where the glide under way crossfades from, in samples since the reset.
    std::int64_t getWorkDone() const noexcept { return workDone; }
    std::int64_t getFadeStart() const noexcept { return fadeStart; }

private:
    enum class UnitKind : std::uint8_t
    {
        gather,    // a window of what came in, both sides into one complex frame
        forward,   // the transform in, whole or a part of it
        takeApart, // the spectrum into each side's, into its slot
        clearSums, // a response's sums cleared
        multiply,  // a partition of a response times what came in that many partitions before, into its sums
        assemble,  // a response's sums into the spectrum the transform out takes
        inverse,   // the transform out, whole or a part of it
        finish     // a response's output for the next partition is ready
    };

    struct Unit
    {
        UnitKind kind = UnitKind::gather;
        std::uint8_t slot = 0;
        int a = 0, b = 0, count = 0;
        int cost = 0;
    };

    struct Stage
    {
        int size = 0, start = 0, numSlots = 0, bins = 0;
        bool split = false; // whose transforms are done in parts (SplitFft), not whole (Fft)
        Fft fft;
        SplitFft forwardFft, inverseFft;
        std::vector<Complex> frame, work, spectrum, assembled;
        std::array<std::vector<Complex>, 2> history; // each side's spectra of what came in, numSlots of them, newest at `newest`
        std::array<std::vector<Complex>, 2> sums;    // a response's sums, for each side
        std::array<std::array<std::vector<Complex>, 2>, 2> outputs; // for each response slot, two outputs of 2 P points
        std::array<int, 2> current {};                              // for each response slot, the output that plays now
        std::array<std::array<bool, 2>, 2> valid {};                // whether each output holds sound
        std::array<const Response*, 2> planned {};                  // the response each slot's work under way is for
        int newest = 0, heard = 0, position = 0;
        std::int64_t periodStart = 0; // where the partition under way started, in samples since the reset
        std::vector<Unit> units;
        int nextUnit = 0;
        std::int64_t totalCost = 0, costDone = 0;
    };

    Layout layout;
    std::vector<Stage> stages;
    std::array<const Response*, 2> slots {};
    int playedSlot = 0;
    bool gliding = false;
    std::int64_t fadeStart = 0;
    int fadeLength = 1;
    std::int64_t now = 0; // samples since the reset

    // What came in: each side's last samples (a power of two of them, at least three of the largest partitions), and the
    // direct part's history, its last directTaps - 1 samples and the chunk being played after them.
    std::array<std::vector<float>, 2> heardIn;
    int heardMask = 0;
    std::array<std::array<float, directTaps - 1 + firstPartition>, 2> directIn {};
    std::int64_t workDone = 0;
    int channelsIn = 2; // the sides the last chunk took in: on one, the right's spectra are silence and aren't multiplied

    void beginPartition (Stage&) noexcept;
    void addUnit (Stage&, UnitKind, int slot, int a, int b, int count, int cost) noexcept;
    void doUnit (Stage&, const Unit&) noexcept;
    void advance (Stage&, int samples) noexcept;
    void endPartition (Stage&) noexcept;
    float getFade (std::int64_t sample) const noexcept;
    void processChunk (const float* const* in, float* const* out, int numChannels, int from, int length) noexcept;
};
} // namespace phazite::devices::dsp
