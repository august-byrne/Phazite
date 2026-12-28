// SPDX-License-Identifier: AGPL-3.0-or-later
// The outline of a spectrum: how loud the resonances a sound comes through (a voice's formants, an instrument's body) make
// each frequency, whatever partials stand there. For the Pitch device's Chords mode, which moves the partials and keeps or
// moves the outline over them. It is the spectrum's logarithm smoothed through its cepstrum, raised onto the partials' tops a
// few times over, so that it goes from top to top rather than through the gaps between them (the "true envelope" of Imai and
// Abe, as Roebel and Rodet use it for moving voices). Partials far apart, a high voice's, it would still sink between, and
// under the lowest one: so the gaps are filled first, by lines from each partial's top to the next.
#pragma once

#include "devices/dsp/Fft.h"

#include <span>
#include <vector>

namespace phazite::devices
{
class SpectrumOutline
{
public:
    // For spectra of so many bins, from 0 Hz to half the sample rate (a power of two, and one more). Allocates.
    void prepare (int numBins, double sampleRate);

    // From the power in each bin. Real-time safe.
    void make (std::span<const float> power) noexcept;

    // The outline at a place, in bins: the logarithm (base 2) of its level there.
    float getLevel (double bin) const noexcept;

private:
    static constexpr int groupOrder = 2, binsPerGroup = 1 << groupOrder; // bins taken as one, by the loudest of them

    // A bin louder than those beside it.
    struct Peak
    {
        int bin = 0, reach = 0; // how many bins away the nearest louder one is
        float amplitude = 0.0f;
    };

    void findPeaks (std::span<const float> power, float loudest) noexcept;
    int findPartials() const noexcept;
    void fillGaps (int reach) noexcept;
    void smooth() noexcept;

    int numGroups = 512; // and one more, for half the sample rate
    double binsPerHertz = 1.0;
    dsp::Fft fft;
    std::vector<float> tops, outline, smoothing; // logarithms (base 2) by group; the smoothing by quefrency
    std::vector<dsp::Fft::Complex> spectrum, cepstrum;
    std::vector<Peak> peaks;
    std::vector<int> louder; // while the peaks' reach is found: those that may be the nearest louder one of a later one
    int numPeaks = 0;
};
} // namespace phazite::devices
