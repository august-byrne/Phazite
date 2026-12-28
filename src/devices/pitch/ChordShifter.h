// SPDX-License-Identifier: AGPL-3.0-or-later
// Moves any sound (chords, drums, a whole mix), its pitch and its formants each on its own: the Pitch device's Chords mode. It
// looks at the sound a window of 85 ms at a time, eight to a window, and takes the spectrum apart into its partials' peaks.
// Each peak moves whole, with the bins around it, to where its partial goes, turned so that it goes on from the frame before:
// partials that move together keep their shape, where moving each bin by itself smears them (the phase-locked vocoder of
// Laroche and Dolson, moving peaks in the spectrum rather than stretching the sound and reading it faster).
//
// What such a window does badly is a beginning, which it spreads over its length, before the hit as well as after. So it
// hears hits as they come (HitFinder.h): a hit cuts the window in the bands it stands out in, so that neither side of it sounds
// in the other, and the partials that begin with it start in step with each other at that moment, as they did in the sound:
// a drum stays a hit and a plucked string keeps its edge. A band without a hit keeps its long window, and its low notes.
//
// Moving the pitch takes the formants with it; the outline of the spectrum (SpectrumOutline.h) puts them back, or elsewhere.
// Both sides move by the same peaks, so that a sound stays where it is between them. Where nothing is moved, what comes out is
// the sound itself. Latency: 64 ms at 48 kHz.
#pragma once

#include "HitFinder.h"
#include "RecentSamples.h"
#include "Shifter.h"
#include "SpectrumOutline.h"
#include "devices/dsp/Fft.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace phazite::devices
{
class ChordShifter final : public Shifter
{
public:
    static int getLatencyFor (double sampleRate) noexcept;

    void prepare (double sampleRate) override;
    void reset() noexcept override;
    int getLatencySamples() const noexcept override { return latency; }
    int getTailSamples() const noexcept override { return latency + half + reach; }
    void process (float* const* sides, int numSamples, const Shifts&) noexcept override;
    std::span<const HeardTone> getTones() const noexcept override { return { tones.data(), (size_t) numTones }; }

private:
    using Complex = dsp::Fft::Complex;
    static constexpr int numBands = HitFinder::numBands;

    template <typename Value>
    using ForEachSide = std::array<std::vector<Value>, numShiftedSides>;

    // The sound around a frame's middle, through a window that hits may have cut: what it sees starts and ends so many samples
    // from the middle.
    struct View
    {
        int start = 0, end = 0;
        bool isCut = false;
        float level = 1.0f; // of a partial seen through the whole window, against through this one
        ForEachSide<Complex> in, out;
        std::vector<float> fadeOut; // what it is faded by as it comes out, so that a frame and its neighbours add up to one

        float getPower (int bin) const noexcept;
    };

    // The bins that a band, or a few, take from a view.
    struct Stretch
    {
        int from = 0, to = 0;
        int view = 0;
    };

    struct Peak
    {
        int bin = 0;
        int from = 0, to = 0; // the bins that move with it
        int view = 0;
        int before = 0; // the bin it was in, in the frame before

        double frequency = 0.0; // its partial's, in bins
        bool isNew = false;     // whether that began with a hit,
        double sinceHit = 0.0;  // and how many samples before the frame's middle

        std::array<float, numShiftedSides> gains { 1.0f, 1.0f };
    };

    double sampleRate = 48000.0;
    int size = 4096, half = 2048, hop = 512; // the window, and the way from frame to frame
    int reach = 1024;                        // of a frame either side of its middle as it comes out
    int cutFade = 96;                        // how long a window that a hit cuts takes to open and close
    int latency = 3072, untilFrame = 512;
    dsp::Fft fft;

    std::vector<float> window, outWindow, cutOpening; // the window in; what comes out is faded by; a cut window's opening
    std::vector<float> overlapping;                   // a frame's share of what comes out, before it is put on one level
    std::vector<float> roundingGain;                  // for what a partial loses where its move is rounded to a bin, by how far
    std::vector<float> begunMiddle;                   // where the energy of a sound begun in the window lies, by where it began

    std::array<RecentSamples, numShiftedSides> sound;
    ForEachSide<float> played; // a ring of what comes out, summed ahead
    std::int64_t playedMask = 0;
    ShiftHistory shiftsSet;
    HitFinder hits;
    SpectrumOutline outline;

    std::array<View, numBands> views;
    std::vector<Complex> work, both; // the two sides as one complex sound, and its spectrum
    std::vector<Peak> peaks;

    // What a frame leaves the next.
    struct Frame
    {
        ForEachSide<Complex> spectrum;          // one of all its views
        std::vector<float> power;               // in each bin, of both sides together, as through the whole window
        ForEachSide<float> turns;               // how far each bin's partial has been turned
        std::array<int, numBands> ends {};      // the first bin after each band's
        std::array<bool, numBands> wasWhole {}; // whether each band was seen through the whole window
        Shifts shifts;

        size_t getBand (int bin) const noexcept;
    };

    Frame now, before;
    bool isTurned = false; // whether a partial is still turned from a move that is over

    std::array<HeardTone, mostTones> tones;
    int numTones = 0;

    void playFrame (const Shifts&) noexcept;
    int lookThroughViews (std::int64_t middle, bool mayCut, std::array<int, numBands>& viewOfBand) noexcept;
    void look (View&, std::int64_t middle) noexcept;
    void takeSpectrum (std::span<const int, numBands> viewOfBand) noexcept;
    void addPeaks (const Stretch&) noexcept;
    void followPeak (Peak&, const std::array<const HitFinder::Hit*, numBands>&, std::int64_t middle) const noexcept;
    void shapePeaks (const Shifts&) noexcept;
    void movePeak (const Peak&, const Shifts&) noexcept;
    const HitFinder::Hit* findBeginning (int band, std::int64_t middle) const noexcept;
    bool beginsWith (const Peak&, double hitPlace) const noexcept;
    double getShapedFrequency (int bin) const noexcept;
    void play (const View&, std::int64_t middle) noexcept;
    void hearTones() noexcept;
};
} // namespace phazite::devices
