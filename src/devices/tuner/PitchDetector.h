// SPDX-License-Identifier: AGPL-3.0-or-later
// The pitch of one voice (a string, a voice, a synth's note), for the Tuner's editor: from 25 Hz, under a five-string bass's
// low B, to 5 kHz. It finds the period by the McLeod pitch method (P. McLeod and G. Wyvill, "A Smarter Way to Find Pitch",
// ICMC 2005): the normalized square difference function of the newest frame, the first of its key maxima that comes near
// the highest, read between lags by a parabola. Then it makes sure of the octave, and of the pitch:
// - a period found is checked against its double and its triple: where the sound repeats there too and holds a partial at
//   the lower pitch (a tone whose fundamental is weak, the McLeod method's first peak its second harmonic), the lower is
//   the pitch, so that it never reads an octave up;
// - a pitch is shown only where its first or second partial is there, so that a chord, whose notes repeat together only
//   far below them all, reads as no pitch rather than as a note none of them is; and only where the frame's older half and
//   its newer half repeat alike at the period's half, third and quarter, so that a frame in which one note gave way to
//   another (a chord in time) reads as no pitch too;
// - and the period is read again at its multiples, doubling each time, as far as the frame allows, so that the parabola's
//   error, a part of a lag, is a part of many periods: a cent or better at 5 kHz, where a period is four lags.
// What it analyzes is the sound taken down to about 22 kHz (at the device's rate up to 32 kHz, down by a power of two
// above, after a low-pass that keeps what folds back 30 dB under), in frames of 4,096 samples there, about 0.18 s: two
// periods and more of the lowest note. Nothing quieter than -60 dBFS at its peak, nothing less clear than a clarity of 0.8
// (noise), and no frame that a sound began within (its oldest eighth silent, or 30 dB under its peak) has a pitch. For
// the message thread: it allocates only when its rate changes.
#pragma once

#include "devices/dsp/Filters.h"

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <memory>
#include <vector>

namespace phazite::devices
{
class PitchDetector
{
public:
    static constexpr double lowest = 25.0, highest = 5000.0; // in hertz
    static constexpr float quietestDecibels = -60.0f;        // a frame's peak, in dBFS, under which nothing has a pitch
    static constexpr float leastClarity = 0.8f;              // the normalized square difference at the period, 1 at most
    static constexpr int frameSize = 4096;                   // at the rate it analyzes at
    static constexpr float silentDecibels = -120.0f;

    struct Reading
    {
        bool hasPitch = false;
        double frequency = 0.0;               // in hertz, where there is a pitch
        float clarity = 0.0f;                 // how alike the sound is a period on, from 0 to 1
        float levelDecibels = silentDecibels; // the frame's peak, in dBFS
    };

    PitchDetector();

    // The rate of what it is given: what it analyzes at follows (getAnalysisRate()). Allocates when it changes, and starts it
    // afresh.
    void setSampleRate (double);
    double getAnalysisRate() const noexcept { return analysisRate; }

    // Afresh: what it has heard goes, so that the next frame is silence until enough comes. Allocates nothing.
    void clear() noexcept;

    // Adds samples, the newest last, the two channels mixed to one (pass the same channel twice for mono).
    void add (const float* left, const float* right, int numSamples) noexcept;

    // The pitch of the newest frame of what it was given.
    Reading analyze();

private:
    double sampleRate = 0.0, analysisRate = 0.0;
    int decimation = 1, sinceTaken = 0;
    static constexpr int numSections = 4; // the low-pass before it takes the rate down: eighth-order Butterworth
    std::array<dsp::Filter, numSections> lowPass {};
    std::array<dsp::FilterCoefficients, numSections> lowPassCoefficients {};

    std::vector<float> history; // the newest frameSize samples at the analysis rate, a ring
    int writeIndex = 0;

    std::unique_ptr<juce::dsp::FFT> fft; // of twice a frame, for the autocorrelation without wrapping
    std::vector<float> work;             // the transform's
    std::vector<double> frame, squares;  // the newest frame, oldest first, without its mean; and each sample squared
    std::vector<double> difference;      // the normalized square difference, by lag
    std::vector<double> window;          // a four-term Blackman-Harris window, for the partials' levels
    std::vector<int> keyMaxima;          // the lags of the difference's key maxima, in the frame analyzed last

    int getLongestLag() const noexcept;
    void findDifference();
    double findPeakNear (double lag, double reach, double* height = nullptr) const; // the peak's lag, between lags, or -1; and its height
    double getPeakHeight (int lag) const;                                           // a key maximum's height, between lags
    double getPartialLevel (double frequency) const;                                // the frame's level at a frequency, windowed
    double getLoudestPartial (double frequency) const;                              // the loudest of a pitch's first partials
    bool isOneSound (double period) const;
    double getDifferenceWithin (int from, int to, double lag) const;
    double refine (double period) const;
};
} // namespace phazite::devices
