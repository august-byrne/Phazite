// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PitchDetector.h"
#include "devices/core/Processor.h"

#include <algorithm>
#include <cmath>

namespace phazite::devices
{
namespace
{
    constexpr double lowestAnalysisRate = 20000.0; // taken down by a power of two to no less: 5 kHz's second partial still under half of it
    constexpr double lowPassShare = 0.42;          // of the analysis rate, where the low-pass before it starts
    constexpr double keyMaximumShare = 0.9;        // of the highest key maximum, which the first key maximum taken comes to
    constexpr double longestLagShare = 0.6;        // of a frame: the longest lag read, as its multiples refine a period
    constexpr int numPartials = 8;                 // a pitch's partials, the loudest of which its first two are measured against
    constexpr double partialFloor = 0.0316;        // -30 dB under the loudest: a partial that is there
    constexpr double highestPartialShare = 0.45;   // of the analysis rate: partials above are under the low-pass
    constexpr double edgeShare = 0.97;             // how far past the lowest and the highest a pitch may read
    constexpr int maxLowerings = 3;                // an octave or a twelfth down, so many times at most
    constexpr int oldestShare = 8;                 // the frame's oldest eighth, which a sound that fills the frame reaches
    constexpr double changeShare = 0.5;            // how far the two halves' differences at a lag may part for one sound
} // namespace

PitchDetector::PitchDetector() = default;

void PitchDetector::setSampleRate (double newRate)
{
    if (newRate <= 0.0 || juce::exactlyEqual (newRate, sampleRate))
        return;

    sampleRate = newRate;
    decimation = 1;

    while (sampleRate / (double) (decimation * 2) >= lowestAnalysisRate)
        decimation *= 2;

    analysisRate = sampleRate / (double) decimation;

    for (int section = 0; section < numSections; ++section)
        lowPassCoefficients[(size_t) section] = dsp::makeFilter (dsp::FilterShape::lowPass, lowPassShare * analysisRate, sampleRate,
                                                                 dsp::getButterworthQ (2 * numSections, section));

    // Twice a frame, so that the autocorrelation's lags don't wrap around.
    fft = std::make_unique<juce::dsp::FFT> (juce::roundToInt (std::log2 ((double) (2 * frameSize))));
    work.assign ((size_t) (2 * fft->getSize()), 0.0f);
    history.assign ((size_t) frameSize, 0.0f);
    frame.assign ((size_t) frameSize, 0.0);
    squares.assign ((size_t) frameSize, 0.0);
    difference.assign ((size_t) getLongestLag() + 2, 0.0);
    window.assign ((size_t) frameSize, 0.0);
    keyMaxima.clear();
    keyMaxima.reserve ((size_t) frameSize / 2);

    for (int i = 0; i < frameSize; ++i)
    {
        const auto x = juce::MathConstants<double>::twoPi * (double) i / (double) frameSize;
        window[(size_t) i] = 0.35875 - 0.48829 * std::cos (x) + 0.14128 * std::cos (2.0 * x) - 0.01168 * std::cos (3.0 * x);
    }

    clear();
}

void PitchDetector::clear() noexcept
{
    std::fill (history.begin(), history.end(), 0.0f);

    for (auto& filter : lowPass)
        filter.reset();

    writeIndex = 0;
    sinceTaken = 0;
}

void PitchDetector::add (const float* left, const float* right, int numSamples) noexcept
{
    if (history.empty())
        return;

    for (int i = 0; i < numSamples; ++i)
    {
        auto sample = 0.5f * (soundOf (left[i]) + soundOf (right[i]));

        if (decimation > 1)
            for (int section = 0; section < numSections; ++section)
                sample = lowPass[(size_t) section].process (sample, lowPassCoefficients[(size_t) section]);

        if (++sinceTaken < decimation)
            continue;

        sinceTaken = 0;
        history[(size_t) writeIndex] = sample;
        writeIndex = (writeIndex + 1) % frameSize;
    }
}

int PitchDetector::getLongestLag() const noexcept
{
    return (int) (longestLagShare * frameSize);
}

PitchDetector::Reading PitchDetector::analyze()
{
    Reading reading;

    if (history.empty())
        return reading;

    // The newest frame, oldest first, its peak, and its oldest eighth's.
    auto peak = 0.0, oldestPeak = 0.0, sum = 0.0;

    for (int i = 0; i < frameSize; ++i)
    {
        const auto sample = (double) history[(size_t) ((writeIndex + i) % frameSize)];
        frame[(size_t) i] = sample;
        peak = std::max (peak, std::abs (sample));
        sum += sample;

        if (i == frameSize / oldestShare - 1)
            oldestPeak = peak;
    }

    reading.levelDecibels = peak > 1.0e-6 ? (float) (20.0 * std::log10 (peak)) : silentDecibels;

    if (reading.levelDecibels < quietestDecibels)
        return reading;

    // A sound that began within the frame (its oldest eighth silent, or 30 dB under its peak) gives too few of its periods for a
    // chord's, whose notes repeat together far below them all, to be told from a note's: a pitch once the sound fills a frame.
    if (oldestPeak < partialFloor * peak)
        return reading;

    const auto mean = sum / frameSize;

    for (auto& sample : frame)
        sample -= mean;

    findDifference();

    // The McLeod method's key maxima: in each stretch where the difference is above 0, after the first (around no lag), its
    // highest; the first that comes to most of the highest of them is the period.
    const auto longest = getLongestLag();
    const auto shortestPeriod = std::max (2, (int) std::floor (analysisRate / (highest / edgeShare)));
    const auto longestPeriod = std::min (longest - 2, (int) std::ceil (analysisRate / (lowest * edgeShare)));
    const auto& n = difference;
    int lag = 1;

    while (lag < longestPeriod && n[(size_t) lag] > 0.0)
        ++lag;

    std::vector<int>& maxima = keyMaxima;
    maxima.clear();
    auto highestMaximum = 0.0;

    for (int best = -1; lag <= longestPeriod; ++lag)
    {
        if (n[(size_t) lag] > 0.0)
        {
            if (best < 0 || n[(size_t) lag] > n[(size_t) best])
                best = lag;
        }
        else if (best >= 0)
        {
            maxima.push_back (best);
            best = -1;
        }

        if (lag == longestPeriod && best >= 0)
            maxima.push_back (best);
    }

    // Each compared by its height between lags, where its peak lies: a short period falls between them, and its lags' own
    // heights would make its double look clearer.
    for (const auto maximum : maxima)
        if (maximum >= shortestPeriod)
            highestMaximum = std::max (highestMaximum, getPeakHeight (maximum));

    auto period = -1.0, clarity = 0.0;

    for (const auto maximum : maxima)
    {
        if (maximum >= shortestPeriod && getPeakHeight (maximum) >= keyMaximumShare * highestMaximum)
        {
            period = findPeakNear ((double) maximum, 1.0, &clarity);
            break;
        }
    }

    if (period <= 0.0 || clarity < leastClarity)
    {
        reading.clarity = (float) std::max (0.0, highestMaximum);
        return reading;
    }

    // An octave or a twelfth down, where the sound repeats there too and holds a partial there: the period found was a
    // partial's, the fundamental being weak.
    for (int lowered = 0; lowered < maxLowerings; ++lowered)
    {
        const auto loudest = getLoudestPartial (analysisRate / period);
        auto found = false;

        for (const auto times : { 2, 3 })
        {
            auto candidateClarity = 0.0;
            const auto candidate = findPeakNear (period * times, std::max (2.0, 0.1 * period), &candidateClarity);

            if (candidate <= 0.0 || candidate > longestPeriod || candidateClarity < leastClarity
                || getPartialLevel (analysisRate / candidate) < partialFloor * loudest)
                continue;

            period = candidate;
            clarity = candidateClarity;
            found = true;
            break;
        }

        if (! found)
            break;
    }

    // A pitch only where its first or its second partial is there: a chord's notes repeat together far below them all.
    const auto frequency = analysisRate / period;
    const auto loudest = getLoudestPartial (frequency);
    auto ownPartial = getPartialLevel (frequency);

    if (2.0 * frequency < highestPartialShare * analysisRate)
        ownPartial = std::max (ownPartial, getPartialLevel (2.0 * frequency));

    reading.clarity = (float) clarity;

    if (loudest <= 0.0 || ownPartial < partialFloor * loudest || ! isOneSound (period))
        return reading;

    period = refine (period);
    reading.frequency = analysisRate / period;
    reading.hasPitch = reading.frequency >= lowest * edgeShare && reading.frequency <= highest / edgeShare;
    return reading;
}

void PitchDetector::findDifference()
{
    // The autocorrelation through the transform of the frame, zero-padded to twice its length.
    const auto size = fft->getSize();
    std::fill (work.begin(), work.end(), 0.0f);
    auto energy = 0.0;

    for (int i = 0; i < frameSize; ++i)
    {
        work[(size_t) i] = (float) frame[(size_t) i];
        squares[(size_t) i] = frame[(size_t) i] * frame[(size_t) i];
        energy += squares[(size_t) i];
    }

    fft->performRealOnlyForwardTransform (work.data(), true);

    for (int bin = 0; bin <= size / 2; ++bin)
    {
        const auto re = work[(size_t) (2 * bin)], im = work[(size_t) (2 * bin + 1)];
        work[(size_t) (2 * bin)] = re * re + im * im;
        work[(size_t) (2 * bin + 1)] = 0.0f;
    }

    fft->performRealOnlyInverseTransform (work.data());
    const auto scale = work[0] > 0.0f ? energy / (double) work[0] : 0.0;

    // Normalized by the energy of the two stretches each lag compares, so that a period's difference is 1 however loud.
    auto both = 2.0 * energy;
    difference[0] = 1.0;

    for (int lag = 1; lag < (int) difference.size(); ++lag)
    {
        both -= squares[(size_t) (lag - 1)] + squares[(size_t) (frameSize - lag)];
        difference[(size_t) lag] = both > 1.0e-12 ? 2.0 * scale * (double) work[(size_t) lag] / both : 0.0;
    }
}

double PitchDetector::findPeakNear (double lag, double reach, double* height) const
{
    const auto last = (int) difference.size() - 2;
    const auto from = std::max (1, (int) std::ceil (lag - reach)), to = std::min (last, (int) std::floor (lag + reach));

    if (from > to)
        return -1.0;

    auto best = from;

    for (int i = from + 1; i <= to; ++i)
        if (difference[(size_t) i] > difference[(size_t) best])
            best = i;

    // Up to the peak, should it lie just past the stretch searched.
    for (int steps = 0; steps < 4 && best < last && difference[(size_t) best + 1] > difference[(size_t) best]; ++steps)
        ++best;

    for (int steps = 0; steps < 4 && best > 1 && difference[(size_t) best - 1] > difference[(size_t) best]; ++steps)
        --best;

    const auto a = difference[(size_t) best - 1], b = difference[(size_t) best], c = difference[(size_t) best + 1];
    const auto curve = a - 2.0 * b + c;

    if (b < a || b < c)
        return -1.0;

    if (height != nullptr)
        *height = getPeakHeight (best);

    return (double) best + (curve < 0.0 ? 0.5 * (a - c) / curve : 0.0);
}

double PitchDetector::getPeakHeight (int lag) const
{
    if (lag < 1 || lag + 1 >= (int) difference.size())
        return lag >= 0 && lag < (int) difference.size() ? difference[(size_t) lag] : 0.0;

    const auto a = difference[(size_t) lag - 1], b = difference[(size_t) lag], c = difference[(size_t) lag + 1];
    const auto curve = a - 2.0 * b + c;
    // Only where it is a peak: a lag still rising at the end of those searched has none to interpolate.
    return curve < 0.0 && b >= a && b >= c ? b - 0.125 * (a - c) * (a - c) / curve : b;
}

double PitchDetector::getPartialLevel (double frequency) const
{
    // The frame's transform at that frequency alone, by a rotation from sample to sample.
    const auto step = juce::MathConstants<double>::twoPi * frequency / analysisRate;
    const auto turnRe = std::cos (step), turnIm = -std::sin (step);
    auto re = 0.0, im = 0.0, atRe = 1.0, atIm = 0.0;

    for (int i = 0; i < frameSize; ++i)
    {
        const auto weighted = frame[(size_t) i] * window[(size_t) i];
        re += weighted * atRe;
        im += weighted * atIm;
        const auto nextRe = atRe * turnRe - atIm * turnIm;
        atIm = atRe * turnIm + atIm * turnRe;
        atRe = nextRe;
    }

    return std::sqrt (re * re + im * im);
}

double PitchDetector::getLoudestPartial (double frequency) const
{
    auto loudest = 0.0;

    for (int partial = 1; partial <= numPartials && partial * frequency < highestPartialShare * analysisRate; ++partial)
        loudest = std::max (loudest, getPartialLevel (partial * frequency));

    return loudest;
}

// Whether the frame holds one sound throughout: its older half and its newer half repeat alike at the period's half, third
// and quarter. Where one note gave way to another within it (a string plucked again at another note, a synth's line), the
// whole repeats only at a period both notes' periods divide, far below them, as a chord does; each half repeats at its own
// note's alone.
bool PitchDetector::isOneSound (double period) const
{
    const auto half = frameSize / 2;

    for (const auto parts : { 2, 3, 4 })
    {
        const auto lag = period / parts;

        if (lag < 2.0)
            break;

        if (std::abs (getDifferenceWithin (0, half, lag) - getDifferenceWithin (half, frameSize, lag)) > changeShare)
            return false;
    }

    return true;
}

// The normalized square difference of a stretch of the frame with itself so many lags on, at its highest within a lag of
// that one.
double PitchDetector::getDifferenceWithin (int from, int to, double lag) const
{
    auto highestThere = -1.0;

    for (auto at = (int) std::floor (lag) - 1; at <= (int) std::ceil (lag) + 1; ++at)
    {
        if (at < 1 || from + at >= to)
            continue;

        auto cross = 0.0, both = 0.0;

        for (int i = from; i + at < to; ++i)
        {
            cross += frame[(size_t) i] * frame[(size_t) (i + at)];
            both += squares[(size_t) i] + squares[(size_t) (i + at)];
        }

        highestThere = std::max (highestThere, both > 1.0e-12 ? 2.0 * cross / both : 0.0);
    }

    return highestThere;
}

double PitchDetector::refine (double period) const
{
    // The period read again at twice as many periods each time, as far as the frame allows: the parabola's error, a part of a
    // lag, is shared among them all.
    const auto longest = (double) getLongestLag() - 2.0;

    for (int times = 2; period * times <= longest; times *= 2)
    {
        const auto peak = findPeakNear (period * times, std::max (1.5, 0.25 * period));

        if (peak <= 0.0)
            break;

        period = peak / times;
    }

    return period;
}
} // namespace phazite::devices
