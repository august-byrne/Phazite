// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChordShifter.h"
#include "devices/dsp/FastMath.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <span>
#include <utility>

namespace phazite::devices
{
namespace
{
    constexpr auto pi = std::numbers::pi, twoPi = 2.0 * pi;

    // Tuned on chords, drums, basses, pads and mixes moved by up to an octave, against the same sounds made at the new pitch, and
    // on recordings moved there and back.
    constexpr int windowOrder = 12; // 4096 samples at 48 kHz: a low chord's partials told apart
    constexpr int framesPerWindow = 8;
    constexpr double turnPerHop = twoPi / framesPerWindow; // how far a partial a bin wide turns from frame to frame
    constexpr double cutFadeSeconds = 0.002;
    constexpr float quietestPeak = 1.0e-12f; // -120 dB
    constexpr float newRise = 2.56f;         // how much louder (4 dB) than the frame before a partial is that a cut window's hit began
    constexpr float fromNothing = 100.0f;    // and (20 dB) one that wasn't there in the frame before
    constexpr double begunShare = 0.3;       // how far towards where a sound begun with a hit would lie a partial that did does, at least
    constexpr double keptAfter = 0.2, heardBefore = 0.48;     // how far from a frame's middle a hit counts, in windows, past and to come
    constexpr double turnedBack = 0.8;                        // of a turn left over from a move, each frame after it
    constexpr float mostRaised = 5.8f, mostLowered = -11.5f;  // by the outline, as powers of two: 35 dB and -69 dB
    constexpr int roundings = 64, beginnings = 64;            // the tables' points
    constexpr float quietestTone = 1.0e-4f;                   // 40 dB under the loudest: what the editor's picture shows
    constexpr double lowestTone = 25.0, highestTone = 5000.0; // hertz

    double wrap (double angle) noexcept
    {
        return angle - twoPi * std::floor (angle / twoPi + 0.5);
    }

    bool isMoved (double ratio) noexcept
    {
        return std::abs (ratio - 1.0) > 1.0e-6;
    }

    int getSizeFor (double sampleRate) noexcept
    {
        return 1 << std::clamp (windowOrder + (int) std::lround (std::log2 (sampleRate / 48000.0)), 8, 16);
    }
} // namespace

// The half of the window after a frame's middle, and the half of what comes out that is before it.
int ChordShifter::getLatencyFor (double sampleRate) noexcept
{
    return getSizeFor (sampleRate) * 3 / 4;
}

void ChordShifter::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    size = getSizeFor (sampleRate);
    half = size / 2;
    hop = size / framesPerWindow;
    reach = size / 4;
    latency = getLatencyFor (sampleRate);
    cutFade = std::max (1, (int) std::lround (cutFadeSeconds * sampleRate));
    fft.prepare (std::bit_width ((unsigned) size) - 1);
    outline.prepare (half + 1, sampleRate);
    hits.prepare (sampleRate);
    shiftsSet.prepare (half / hop);

    // In through a Hann window; out, half as long, by what makes it a Hann window squared of what came in, which sums to one
    // level over the frames.
    window.assign ((size_t) size, 0.0f);
    overlapping.assign ((size_t) (2 * reach), 0.0f);
    outWindow = overlapping;
    auto sum = 0.0;

    for (int i = 0; i < size; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (twoPi * i / size));

    for (int i = 0; i < 2 * reach; ++i)
    {
        const auto hann = 0.5 - 0.5 * std::cos (pi * i / reach);
        overlapping[(size_t) i] = (float) (hann * hann);
        sum += i % hop == 0 ? hann * hann : 0.0;
    }

    for (int i = 0; i < 2 * reach; ++i)
    {
        overlapping[(size_t) i] = (float) (overlapping[(size_t) i] / sum);
        outWindow[(size_t) i] = overlapping[(size_t) i] / window[(size_t) (half - reach + i)];
    }

    cutOpening.assign ((size_t) cutFade, 0.0f);

    for (int i = 0; i < cutFade; ++i)
        cutOpening[(size_t) i] = (float) std::sin (0.5 * pi * (i + 0.5) / cutFade);

    // A partial moved by a whole number of bins and turned by the rest, frame by frame, loses a little within each.
    roundingGain.assign ((size_t) roundings + 1, 1.0f);

    for (int i = 0; i <= roundings; ++i)
    {
        const auto off = 0.5 * i / roundings / size;
        auto left = 0.0, all = 0.0;

        for (int k = 0; k < 2 * reach; ++k)
        {
            all += overlapping[(size_t) k];
            left += overlapping[(size_t) k] * std::cos (twoPi * off * (k - reach));
        }

        roundingGain[(size_t) i] = (float) (all / left);
    }

    // As getMiddle of a peak's phases tells it: in windows from the frame's middle.
    begunMiddle.assign ((size_t) beginnings + 1, 0.0f);

    for (int i = 0; i <= beginnings; ++i)
    {
        constexpr int points = 1024;
        const auto start = (double) i / beginnings - 0.5;
        auto energy = std::complex<double> {};

        for (int k = 0; k < points; ++k)
            if (const auto place = (k + 0.5) / points - 0.5; place >= start)
                energy += std::polar (std::pow (std::cos (pi * place), 4.0), twoPi * place);

        begunMiddle[(size_t) i] = i == beginnings ? 0.5f : (float) (std::arg (energy) / twoPi);
    }

    const auto numBins = (size_t) half + 1;
    const auto assignSides = [] (auto& sides, size_t length)
    {
        for (auto& side : sides)
            side.assign (length, {});
    };

    for (auto& view : views)
    {
        assignSides (view.in, numBins);
        assignSides (view.out, numBins);
        view.fadeOut = outWindow;
    }

    for (auto* frame : { &now, &before })
    {
        assignSides (frame->spectrum, numBins);
        assignSides (frame->turns, numBins);
        frame->power.assign (numBins, 0.0f);
    }

    for (auto& side : sound)
        side.prepare (size);

    const auto length = std::bit_ceil ((unsigned) (2 * reach + hop));
    playedMask = (std::int64_t) length - 1;
    assignSides (played, length);
    work.assign ((size_t) size, {});
    both = work;
    peaks.reserve (numBins);
    reset();
}

void ChordShifter::reset() noexcept
{
    for (auto& side : sound)
        side.reset();

    for (auto& side : played)
        std::fill (side.begin(), side.end(), 0.0f);

    // The next frame finds a frame of silence before it. Its spectrum isn't read: no band of it was seen whole.
    for (auto& side : now.turns)
        std::fill (side.begin(), side.end(), 0.0f);

    std::fill (now.power.begin(), now.power.end(), 0.0f);
    now.wasWhole = {};
    now.shifts = {};
    isTurned = false;
    hits.reset();
    shiftsSet.reset();
    untilFrame = hop;
    numTones = 0;
}

void ChordShifter::process (float* const* samples, int numSamples, const Shifts& shifts) noexcept
{
    for (int done = 0; done < numSamples;)
    {
        const auto length = std::min (numSamples - done, untilFrame);
        hits.listen (samples[0] + done, samples[1] + done, length);

        for (size_t side = 0; side < sound.size(); ++side)
        {
            auto* const samplesNow = samples[side] + done;

            for (int i = 0; i < length; ++i)
            {
                const auto at = (size_t) ((sound[side].getCount() - latency) & playedMask);
                sound[side].add (samplesNow[i]);
                samplesNow[i] = std::exchange (played[side][at], 0.0f);
            }
        }

        done += length;
        untilFrame -= length;

        if (untilFrame == 0)
        {
            untilFrame = hop;
            playFrame (shifts);
        }
    }
}

// A frame around half a window ago: what it sees, taken apart, moved and added to what comes out.
void ChordShifter::playFrame (const Shifts& shifts) noexcept
{
    shiftsSet.add (shifts);
    const auto middle = sound[0].getCount() - half;
    std::swap (now, before);
    now.shifts = shiftsSet.getBack (half / hop);

    const auto moves = now.shifts.movesPitch() || before.shifts.movesPitch() || isTurned;
    std::array<int, numBands> viewOfBand {};
    const auto numViews = lookThroughViews (middle, moves, viewOfBand);

    peaks.clear();
    takeSpectrum (viewOfBand);

    std::array<const HitFinder::Hit*, numBands> beginningsOfBands {};

    for (int band = 0; band < numBands; ++band)
        beginningsOfBands[(size_t) band] = moves ? findBeginning (band, middle) : nullptr;

    for (auto& peak : peaks)
        followPeak (peak, beginningsOfBands, middle);

    // Moved with the pitch, the formants go as they are.
    if (std::any_of (now.shifts.sides.begin(), now.shifts.sides.end(),
                     [] (const Shift& shift) { return isMoved (shift.formants / shift.pitch); }))
        shapePeaks (now.shifts);

    for (int i = 0; i < numViews; ++i)
        for (auto& side : views[(size_t) i].out)
            std::fill (side.begin(), side.end(), Complex {});

    for (auto& side : now.turns)
        std::fill (side.begin(), side.end(), 0.0f);

    isTurned = false;

    for (const auto& peak : peaks)
        movePeak (peak, now.shifts);

    for (int i = 0; i < numViews; ++i)
        play (views[(size_t) i], middle);

    hearTones();
}

//==============================================================================
// What each band is seen through: the whole window, or what its sharp hits leave of it around the frame's middle. Bands cut
// alike share a view. Gives how many views there are.
int ChordShifter::lookThroughViews (std::int64_t middle, bool mayCut, std::array<int, numBands>& viewOfBand) noexcept
{
    int numViews = 0;

    for (int band = 0; band < numBands; ++band)
    {
        auto start = -size, end = size;

        for (auto i = mayCut ? hits.getFirstKept() : hits.getCount(); i < hits.getCount(); ++i)
        {
            const auto& hit = hits.get (i);

            if ((hit.sharpBands & (1 << band)) == 0)
                continue;

            const auto off = (int) std::clamp<std::int64_t> (hit.time - middle, -size, size);

            if (off <= 0)
                start = std::max (start, off);
            else
                end = std::min (end, off);
        }

        start = start <= -half ? -size : start;
        end = end >= half ? size : end;
        int view = 0;

        while (view < numViews && (views[(size_t) view].start != start || views[(size_t) view].end != end))
            ++view;

        if (view == numViews)
        {
            auto& added = views[(size_t) numViews++];
            added.start = start;
            added.end = end;
            added.isCut = start > -size || end < size;
            look (added, middle);
        }

        viewOfBand[(size_t) band] = view;
        now.wasWhole[(size_t) band] = ! views[(size_t) view].isCut;
    }

    return numViews;
}

// Both sides' spectra through a view, by one transform of the two as one complex sound.
void ChordShifter::look (View& view, std::int64_t middle) noexcept
{
    const auto from = std::max (std::max (-half, view.start - cutFade), (int) std::max<std::int64_t> (-half, -middle));
    const auto to = std::min (half, view.end);
    std::fill (work.begin(), work.end(), Complex {});
    auto windowed = 0.0f;

    // How far a cut window is open.
    const auto getOpening = [&] (int i)
    {
        auto opening = 1.0f;

        if (view.isCut && i < view.start)
            opening = cutOpening[(size_t) (i - view.start + cutFade)];

        if (view.isCut && i >= view.end - cutFade)
            opening *= cutOpening[(size_t) (view.end - 1 - i)];

        return opening;
    };

    if (from < to)
    {
        const auto *left = sound[0].from (middle + from), *right = sound[1].from (middle + from);

        for (int i = from; i < to; ++i)
        {
            const auto level = window[(size_t) (i + half)] * getOpening (i);
            work[(size_t) (i < 0 ? i + size : i)] = { level * left[i - from], level * right[i - from] };
            windowed += level;
        }
    }

    view.level = windowed > 0.0f ? (float) half / windowed : 0.0f; // the whole window sums to half its length
    fft.perform (work.data(), both.data(), false);

    for (int bin = 0; bin <= half; ++bin)
    {
        const auto a = both[(size_t) bin], b = std::conj (both[(size_t) ((size - bin) & (size - 1))]);
        const auto difference = 0.5f * (a - b);
        view.in[0][(size_t) bin] = 0.5f * (a + b);
        view.in[1][(size_t) bin] = { difference.imag(), -difference.real() };
    }

    if (! view.isCut)
        return;

    // What this frame and those around it on its side of the hits add up to, put on one level.
    std::fill (view.fadeOut.begin(), view.fadeOut.end(), 0.0f);

    for (int i = std::max (from, std::max (-reach, 1 - half)); i < std::min (to, reach); ++i)
    {
        auto all = 0.0f;

        for (int frame = -framesPerWindow; frame <= framesPerWindow; ++frame)
            if (const auto itsMiddle = frame * hop; itsMiddle >= view.start && itsMiddle < view.end)
                if (const auto place = i - itsMiddle + reach; place >= 0 && place < 2 * reach)
                    all += overlapping[(size_t) place];

        if (all > 0.0f)
            view.fadeOut[(size_t) (i + reach)] = getOpening (i) * overlapping[(size_t) (i + reach)] / (all * window[(size_t) (i + half)]);
    }
}

// How loud a bin is, on both sides together, as through the whole window.
float ChordShifter::View::getPower (int bin) const noexcept
{
    return level * level * (std::norm (in[0][(size_t) bin]) + std::norm (in[1][(size_t) bin]));
}

// The band that a frame took a bin from.
size_t ChordShifter::Frame::getBand (int bin) const noexcept
{
    size_t band = 0;

    while (band + 1 < ends.size() && bin >= ends[band])
        ++band;

    return band;
}

// One spectrum of what the bands' views show, with its peaks. Two views meet near their bands' edge, at the bin where both of
// them together are quietest, so that neither's partials are split.
void ChordShifter::takeSpectrum (std::span<const int, numBands> viewOfBand) noexcept
{
    std::array<Stretch, numBands> stretches {};
    size_t numStretches = 0;
    int from = 0;

    for (size_t band = 0; band < viewOfBand.size(); ++band)
    {
        auto& end = now.ends[band];
        end = half + 1;

        if (band + 1 < viewOfBand.size())
        {
            const auto edge = (int) std::lround (HitFinder::edges[band] * size / sampleRate);

            if (viewOfBand[band] == viewOfBand[band + 1])
            {
                end = std::min (edge, end);
                continue;
            }

            const auto near = std::max (4, edge / 6);
            const auto &here = views[(size_t) viewOfBand[band]], &next = views[(size_t) viewOfBand[band + 1]];
            auto least = std::numeric_limits<float>::max();

            for (int bin = edge - near; bin <= std::min (edge + near, half); ++bin)
                if (const auto power = here.getPower (bin) + next.getPower (bin); power < least)
                {
                    least = power;
                    end = bin;
                }
        }

        stretches[numStretches++] = { .from = from, .to = end, .view = viewOfBand[band] };
        from = end;
    }

    for (const auto& stretch : std::span (stretches).first (numStretches))
    {
        const auto& view = views[(size_t) stretch.view];

        for (auto bin = (size_t) stretch.from; bin < (size_t) stretch.to; ++bin)
        {
            now.spectrum[0][bin] = view.in[0][bin];
            now.spectrum[1][bin] = view.in[1][bin];
            now.power[bin] = view.getPower ((int) bin);
        }
    }

    for (const auto& stretch : std::span (stretches).first (numStretches))
        addPeaks (stretch);
}

// The peaks in a stretch of the spectrum, each with the bins up to the quietest between it and the next.
void ChordShifter::addPeaks (const Stretch& stretch) noexcept
{
    const auto first = peaks.size();
    const auto& power = now.power;

    for (auto bin = (size_t) std::max (stretch.from, 1); bin < (size_t) std::min (stretch.to, half); ++bin)
        if (power[bin] >= quietestPeak && power[bin] > power[bin - 1] && power[bin] >= power[bin + 1])
            peaks.push_back ({ .bin = (int) bin, .from = stretch.from, .to = stretch.to, .view = stretch.view });

    for (auto i = first + 1; i < peaks.size(); ++i)
    {
        const auto lowest = std::min_element (power.begin() + peaks[i - 1].bin + 1, power.begin() + peaks[i].bin + 1);
        peaks[i - 1].to = peaks[i].from = (int) (lowest - power.begin());
    }
}

//==============================================================================
// A peak's frequency by its shape, in bins: the top of the parabola through its three bins' levels.
double ChordShifter::getShapedFrequency (int bin) const noexcept
{
    const auto getLevel = [this] (int at) { return dsp::fastLog2 (now.power[(size_t) at] + 1.0e-20f); };
    const auto below = getLevel (bin - 1), here = getLevel (bin), above = getLevel (bin + 1);
    const auto bend = below - 2.0f * here + above;
    return bin + (bend < -1.0e-6f ? std::clamp (0.5 * (double) (below - above) / (double) bend, -1.0, 1.0) : 0.0);
}

// The hit nearest a frame's middle, of those that don't cut a band's window but that a partial in it may have begun with.
const HitFinder::Hit* ChordShifter::findBeginning (int band, std::int64_t middle) const noexcept
{
    const HitFinder::Hit* found = nullptr;
    auto nearest = 0.5;

    for (auto i = hits.getFirstKept(); i < hits.getCount(); ++i)
    {
        const auto& hit = hits.get (i);
        const auto off = (double) (hit.time - middle) / size;

        if ((hit.sharpBands & (1 << band)) == 0 && off >= -keptAfter && off <= heardBefore && std::abs (off) < nearest)
        {
            nearest = std::abs (off);
            found = &hit;
        }
    }

    return found;
}

// Whether a partial began with a hit at a place in the window (in windows from its middle), rather than going on through it:
// its energy, which the turn of its phase from bin to bin places, lies towards where that of a sound begun there would.
bool ChordShifter::beginsWith (const Peak& peak, double hitPlace) const noexcept
{
    auto slope = Complex {};

    for (const auto& side : now.spectrum)
        for (const auto bin : { (size_t) peak.bin - 1, (size_t) peak.bin })
            slope += side[bin] * std::conj (side[bin + 1]);

    const auto begun = begunMiddle[(size_t) std::clamp ((int) std::lround ((hitPlace + 0.5) * beginnings), 0, beginnings)];
    return std::arg (slope) / twoPi > begunShare * begun;
}

// What a peak's partial does: whether it began in this frame, with a hit or without, or goes on from the one before; and its
// frequency.
void ChordShifter::followPeak (Peak& peak, const std::array<const HitFinder::Hit*, numBands>& beginningsOfBands,
                               std::int64_t middle) const noexcept
{
    const auto& view = views[(size_t) peak.view];
    const auto bin = (size_t) peak.bin;
    peak.before = peak.bin;

    for (const auto near : { peak.bin - 1, peak.bin + 1 })
        if (before.power[(size_t) near] > before.power[(size_t) peak.before])
            peak.before = near;

    const auto was = before.power[(size_t) peak.before];

    if (view.start > -hop)
    {
        peak.isNew = now.power[bin] > newRise * was;
        peak.sinceHit = -view.start;
    }
    else if (const auto* hit = beginningsOfBands[now.getBand (peak.bin)]; hit != nullptr)
    {
        peak.sinceHit = (double) (middle - hit->time);
        peak.isNew = beginsWith (peak, -peak.sinceHit / size);
    }

    // Out of nothing without a hit, it came in with what this window sees and the last didn't: there is nothing to go on from but
    // what rounding left there.
    if (! peak.isNew && ! view.isCut && now.power[bin] > fromNothing * was)
    {
        peak.isNew = true;
        peak.sinceHit = 0.5 * hop - half;
    }

    // By its shape, or better, where it was there already and no cut window tells it wrong, by how far it turned since.
    peak.frequency = getShapedFrequency (peak.bin);

    if (peak.isNew || view.isCut || ! before.wasWhole[before.getBand (peak.bin)])
        return;

    auto cross = Complex {};

    for (size_t side = 0; side < now.spectrum.size(); ++side)
        cross += now.spectrum[side][bin] * std::conj (before.spectrum[side][bin]);

    if (const auto off = wrap (std::arg (cross) - turnPerHop * peak.bin) / turnPerHop; std::abs (off) < 2.0)
        peak.frequency = peak.bin + off;
}

// How loud each peak is where it goes: by the outline there, against where it was. All of them together stay as loud as they
// came in, whatever the outline does: a bass's level put where the highs are would be more than anyone wants to hear.
void ChordShifter::shapePeaks (const Shifts& shifts) noexcept
{
    outline.make (now.power);
    auto cameIn = 0.0f, goesOut = 0.0f;

    for (auto& peak : peaks)
    {
        const auto power = now.power[(size_t) peak.bin];

        for (size_t side = 0; side < peak.gains.size(); ++side)
        {
            const auto& shift = shifts.sides[side];
            const auto rise = outline.getLevel (peak.frequency * shift.pitch / shift.formants) - outline.getLevel (peak.frequency);
            const auto gain = dsp::fastExp2 (std::clamp (rise, mostLowered, mostRaised));
            peak.gains[side] = gain;
            cameIn += power;
            goesOut += power * gain * gain;
        }
    }

    for (const auto level = std::sqrt (cameIn / std::max (goesOut, 1.0e-20f)); auto& peak : peaks)
        for (auto& gain : peak.gains)
            gain *= level;
}

// A peak and the bins around it, on both sides, to where its partial goes.
void ChordShifter::movePeak (const Peak& peak, const Shifts& shifts) noexcept
{
    auto& view = views[(size_t) peak.view];

    for (size_t side = 0; side < now.turns.size(); ++side)
    {
        const auto& shift = shifts.sides[side];
        const auto move = (shift.pitch - 1.0) * peak.frequency;
        const auto wholeMove = (int) std::lround (move);

        // New, it is in step with what began with it at the hit; else it goes on from where it was.
        const auto changed = 0.5 * (shift.pitch + before.shifts.sides[side].pitch) - 1.0;
        auto turn = wrap (peak.isNew ? twoPi / size * move * peak.sinceHit
                                     : before.turns[side][(size_t) peak.before] + changed * peak.frequency * turnPerHop);

        if (! isMoved (shift.pitch)) // back at its own pitch, it turns back into step with the sound, and is the sound again
            turn = std::abs (turn) < 1.0e-3 ? 0.0 : turn * turnedBack;

        isTurned = isTurned || turn < 0.0 || turn > 0.0;

        const auto off = std::min (roundings, (int) std::lround (std::abs (move - wholeMove) * 2.0 * roundings));
        const auto rotation = std::polar (peak.gains[side] * roundingGain[(size_t) off], (float) turn);
        const auto& from = now.spectrum[side];
        auto& to = view.out[side];

        for (int i = peak.from; i < peak.to; ++i)
        {
            now.turns[side][(size_t) i] = (float) turn;
            const auto moved = i + wholeMove;

            // What goes under 0 Hz comes back above it, mirrored; what goes over the top is gone.
            if (moved >= 0 && moved <= half)
                to[(size_t) moved] += from[(size_t) i] * rotation;
            else if (moved < 0 && moved >= -half)
                to[(size_t) -moved] += std::conj (from[(size_t) i] * rotation);
        }
    }
}

// A view's part of the frame, faded in and out, added to what comes out: both sides by one transform.
void ChordShifter::play (const View& view, std::int64_t middle) noexcept
{
    const auto &left = view.out[0], &right = view.out[1];
    const auto& fade = view.isCut ? view.fadeOut : outWindow;
    both[0] = { left[0].real(), right[0].real() };
    both[(size_t) half] = { left[(size_t) half].real(), right[(size_t) half].real() };

    for (size_t bin = 1; bin < (size_t) half; ++bin)
    {
        const auto a = left[bin], b = right[bin];
        both[bin] = { a.real() - b.imag(), a.imag() + b.real() };
        both[(size_t) size - bin] = { a.real() + b.imag(), b.real() - a.imag() };
    }

    fft.perform (both.data(), work.data(), true);

    for (int i = -reach; i < reach; ++i)
    {
        const auto at = (size_t) ((middle + i) & playedMask);
        const auto sample = work[(size_t) (i < 0 ? i + size : i)] * fade[(size_t) (i + reach)];
        played[0][at] += sample.real();
        played[1][at] += sample.imag();
    }
}

// The loudest of the frame's partials, for the editor's picture.
void ChordShifter::hearTones() noexcept
{
    struct Loud
    {
        float power = 0.0f, hertz = 0.0f;
    };

    std::array<Loud, mostTones> loudest {}; // the loudest first
    const auto hertzPerBin = sampleRate / size;

    for (const auto& peak : peaks)
    {
        const Loud loud { .power = now.power[(size_t) peak.bin], .hertz = (float) (peak.frequency * hertzPerBin) };

        if (loud.power <= loudest.back().power || loud.hertz < lowestTone || loud.hertz > highestTone)
            continue;

        auto place = loudest.end() - 1;

        for (; place != loudest.begin() && (place - 1)->power < loud.power; --place)
            *place = *(place - 1);

        *place = loud;
    }

    const auto top = loudest.front().power;
    numTones = 0;

    for (const auto& loud : loudest)
        if (loud.power > top * quietestTone)
            tones[(size_t) numTones++] = { .hertz = loud.hertz, .level = std::sqrt (loud.power / top) };

    std::sort (tones.begin(), tones.begin() + numTones, [] (const HeardTone& a, const HeardTone& b) { return a.hertz < b.hertz; });
}
} // namespace phazite::devices
