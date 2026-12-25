// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MeasuredHits.h"
#include "devices/dsp/Fft.h"
#include "devices/dsp/Random.h"

#include <PhaziteDrumData.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <functional>
#include <mutex>
#include <span>
#include <utility>

namespace phazite::devices::drums
{
namespace
{
    constexpr float silent = -100.0f; // decibels, past the end of a line
    constexpr double pi = juce::MathConstants<double>::pi;

    double toGain (double decibels) noexcept
    {
        return std::pow (10.0, decibels / 20.0);
    }

    // A line's level at one of the times.
    float levelAt (const std::vector<float>& levels, size_t time) noexcept
    {
        return time < levels.size() ? levels[time] : silent;
    }

    using Lanes = juce::dsp::SIMDRegister<float>; // as many bands as the processor works on at once

    // The filters of so many bands, run together: each two resonances in a row, which make a Butterworth band-pass of the fourth
    // order between the band's edges; and each band's gain, which moves by a ratio a sample.
    struct Bands
    {
        struct Resonance
        {
            Lanes k, a1, a2, z1, z2; // its b0 is k, its b1 0 and its b2 -k
        };

        std::array<Resonance, 2> stages;
        Lanes gain, ratio;

        void set (size_t lane, double low, double high, double rate)
        {
            // The analog low-pass's poles taken to the band, and each pair made digital by the bilinear transform, the edges
            // where the transform moves them.
            const auto from = std::tan (pi * low / rate), to = std::tan (pi * high / rate);
            const auto width = to - from, centre = from * to;
            const auto pole = std::polar (1.0, 0.75 * pi) * width;
            const auto root = std::sqrt (pole * pole - 4.0 * centre);

            for (size_t stage = 0; stage < 2; ++stage)
            {
                const auto s = 0.5 * (stage == 0 ? pole + root : pole - root);
                const auto b = -2.0 * s.real(), c = std::norm (s), scale = 1.0 / (1.0 + b + c);
                stages[stage].k.set (lane, (float) (width * scale));
                stages[stage].a1.set (lane, (float) (2.0 * (c - 1.0) * scale));
                stages[stage].a2.set (lane, (float) ((1.0 - b + c) * scale));
            }
        }

        // Each one's noise through it, at its gain, added to the sums.
        void addTo (std::span<Lanes> sums, const Lanes* noise) noexcept
        {
            auto [first, second] = stages;
            const auto zero = Lanes::expand (0.0f);
            const auto step = ratio;
            auto level = gain;

            for (auto& sum : sums)
            {
                const auto x = first.k * *noise++, y = x + first.z1;
                first.z1 = first.z2 - first.a1 * y;
                first.z2 = zero - (x + first.a2 * y);
                const auto u = second.k * y, v = u + second.z1;
                second.z1 = second.z2 - second.a1 * v;
                second.z2 = zero - (u + second.a2 * v);
                sum += v * level;
                level *= step;
            }

            stages = { first, second };
            gain = level;
        }
    };

    // Two unrelated noises with a hit's own spectrum, at a pitch, as loops at an RMS of 1, every frequency at a random phase,
    // which one transform makes, as a complex loop's two parts. A loop of 0.7 s at 48 kHz is enough for a short sound, and for a
    // skin's, whose noise is its start; a cymbal, all noise that rings on, has one of twice that.
    using Noises = std::array<std::vector<float>, 2>;

    Noises makeNoises (const std::vector<float>& spectrum, double step, size_t length, bool isSkin, double rate, std::uint32_t seed)
    {
        static const dsp::Fft half (15), whole (16);
        const auto& transform = isSkin || length <= (size_t) half.getSize() ? half : whole;
        const auto size = (size_t) transform.getSize();
        std::vector<std::complex<float>> bins (size), loop (size);
        dsp::Random random (seed);
        auto energy = 0.0;

        for (size_t bin = 1; bin < size / 2; ++bin)
        {
            const auto place = std::max (0.0, (double) bin * rate / (double) size / step - 0.5);
            const auto cell = (size_t) place;

            if (cell >= spectrum.size())
                break;

            const auto next = std::min (cell + 1, spectrum.size() - 1);
            const auto power = spectrum[cell] + (float) (place - (double) cell) * (spectrum[next] - spectrum[cell]);
            const auto level = std::sqrt (power);
            const auto one = std::polar (level, juce::MathConstants<float>::twoPi * random.nextUnipolar()),
                       other = std::polar (level, juce::MathConstants<float>::twoPi * random.nextUnipolar());
            bins[bin] = { one.real() - other.imag(), one.imag() + other.real() }; // one + i other, and at its mirror their conjugates
            bins[size - bin] = { one.real() + other.imag(), other.real() - one.imag() };
            energy += 2.0 * power;
        }

        transform.perform (bins.data(), loop.data(), true);
        Noises noises { std::vector<float> (size), std::vector<float> (size) };
        const auto gain = energy > 0.0 ? (float) ((double) size / std::sqrt (energy)) : 0.0f;

        for (size_t i = 0; i < size; ++i)
        {
            noises[0][i] = gain * loop[i].real();
            noises[1][i] = gain * loop[i].imag();
        }

        return noises;
    }

    // Noise added to a sound, each band of it at its levels, all of it at a pitch. Bands side by side take the two noises in
    // turn, read from a place in their loops: on one noise they would cancel where they meet, as their filters turn it opposite
    // ways there.
    void addNoise (std::span<float> sound, const MeasuredHits& from, const std::vector<std::vector<float>>& rows,
                   std::span<const float> edges, const std::vector<float>& spectrum, const Noises& noises, size_t place, double rate,
                   double pitch)
    {
        if (rows.empty() || spectrum.empty() || edges.size() != rows.size() + 1)
            return;

        // Where each step of the spectrum lies for a filter, as far as the rate holds, and what all of it comes to.
        const auto step = from.spectrumStep * pitch;
        std::vector<double> places;
        auto all = 0.0;

        for (size_t cell = 0; cell < spectrum.size() && ((double) cell + 0.5) * step < 0.499 * rate; ++cell)
        {
            places.push_back (std::tan (pi * ((double) cell + 0.5) * step / rate));
            all += spectrum[cell];
        }

        // Each band's filter, and what share of the noise it passes, by its response at each step of the spectrum.
        std::vector<Bands> bands ((rows.size() + Lanes::size() - 1) / Lanes::size());
        std::vector<double> loudness (rows.size(), 0.0);

        for (size_t band = 0; band < rows.size(); ++band)
        {
            const auto low = std::min (0.49 * rate, edges[band] * pitch), high = std::min (0.49 * rate, edges[band + 1] * pitch);

            if (high <= low) // past what the rate holds
                break;

            const auto lowPlace = std::tan (pi * low / rate), highPlace = std::tan (pi * high / rate);
            auto passed = 0.0;

            for (size_t cell = 0; cell < places.size(); ++cell)
            {
                const auto away = (places[cell] * places[cell] - lowPlace * highPlace) / (places[cell] * (highPlace - lowPlace));
                passed += spectrum[cell] / (1.0 + away * away * away * away);
            }

            loudness[band] = passed > 0.0 ? std::sqrt (all / passed) : 0.0;
            bands[band / Lanes::size()].set (band % Lanes::size(), low, high, rate);
        }

        Lanes even, odd;

        for (size_t lane = 0; lane < Lanes::size(); ++lane)
            (lane % 2 == 0 ? even : odd).set (lane, 1.0f);

        std::array<Lanes, 256> sums, noise;

        for (size_t time = 0, at = 0; time + 1 < from.times.size() && at < sound.size(); ++time)
        {
            const auto next = (size_t) std::lround (from.times[time + 1] * rate), end = std::min (sound.size(), next);
            std::vector<Bands*> heard;

            for (size_t band = 0; band < rows.size(); ++band)
            {
                auto& group = bands[band / Lanes::size()];
                const auto lane = band % Lanes::size();
                const auto isHeard = time < rows[band].size() && loudness[band] > 0.0;
                const auto level = levelAt (rows[band], time);
                group.gain.set (lane, isHeard ? (float) (toGain (level) * loudness[band]) : 0.0f);
                group.ratio.set (lane, (float) std::pow (10.0, (levelAt (rows[band], time + 1) - level) / 20.0
                                                                   / (double) std::max<size_t> (1, next - at)));

                if (isHeard && (heard.empty() || heard.back() != &group))
                    heard.push_back (&group);
            }

            while (at < end)
            {
                const auto count = std::min (sums.size(), end - at);

                for (size_t i = 0; i < count; ++i)
                {
                    const auto here = (place + at + i) % noises[0].size();
                    noise[i] = even * noises[0][here] + odd * noises[1][here];
                    sums[i] = 0.0f;
                }

                for (auto* group : heard)
                    group->addTo (std::span (sums).first (count), noise.data());

                for (size_t i = 0; i < count; ++i)
                    sound[at + i] += sums[i].sum();

                at += count;
            }
        }
    }

    // A ringing mode added to a sound: a sine whose level and phase go in straight lines, in decibels and turns, from each of
    // the times to the next.
    void addMode (std::span<float> sound, const std::vector<float>& times, const MeasuredHits::Mode& mode, double rate, double pitch)
    {
        const auto hertz = mode.hertz * pitch;
        const auto turnsAt = [&mode, pitch] (size_t time)
        {
            return mode.turns.empty()
                       ? 0.0
                       : mode.turns.front() + (mode.turns[std::min (time, mode.turns.size() - 1)] - mode.turns.front()) * pitch;
        };

        for (size_t time = 0, at = 0; time < mode.levels.size() && time + 1 < times.size() && at < sound.size(); ++time)
        {
            const auto next = (size_t) std::lround (times[time + 1] * rate), end = std::min (sound.size(), next);
            const auto length = (double) std::max<size_t> (1, next - at);
            const auto level = levelAt (mode.levels, time);
            const auto turn = hertz * (double) at / rate + turnsAt (time);
            const auto ahead = hertz / rate + (turnsAt (time + 1) - turnsAt (time)) / length;

            // The wave and its level as one number turned and shrunk a step at each sample.
            auto wave = std::polar (std::sqrt (2.0) * toGain (level), 2.0 * pi * turn);
            const auto step = std::polar (std::pow (10.0, (levelAt (mode.levels, time + 1) - level) / 20.0 / length), 2.0 * pi * ahead);

            for (; at < end; ++at)
            {
                sound[at] += (float) wave.real();
                wave = { wave.real() * step.real() - wave.imag() * step.imag(), wave.real() * step.imag() + wave.imag() * step.real() };
            }
        }
    }

    //==============================================================================
    // Numbers that rise, each times a scale; none for anything else.
    std::vector<float> readRising (const juce::var& value, float scale)
    {
        std::vector<float> numbers;

        if (const auto* list = value.getArray())
            for (const auto& each : *list)
                numbers.push_back ((float) (double) each * scale);

        return std::adjacent_find (numbers.begin(), numbers.end(), std::greater_equal<>()) == numbers.end() ? numbers
                                                                                                            : std::vector<float> {};
    }

    std::vector<float> readLevels (const juce::String& letters, float highest)
    {
        std::vector<float> levels;

        for (const auto letter : letters)
            levels.push_back (highest - 2.0f * (float) (letter >= 'a' ? 26 + (letter - 'a') : letter - 'A'));

        return levels;
    }

    std::vector<std::vector<float>> readLines (const juce::var& value, float highest)
    {
        std::vector<std::vector<float>> lines;

        if (const auto* list = value.getArray())
            for (const auto& each : *list)
                lines.push_back (readLevels (each.toString(), highest));

        return lines;
    }

    std::optional<MeasuredHits::Hit> readHit (const juce::var& value, const MeasuredHits& hits)
    {
        MeasuredHits::Hit hit;
        const auto highest = (float) (double) value["level"];
        hit.noise = readLines (value["noise"], highest);
        hit.side = readLines (value["side"], highest);

        for (const auto level : readLevels (value["spectrum"].toString(), 0.0f))
            hit.spectrum.push_back ((float) std::pow (10.0, level / 10.0));

        if (const auto* modes = value["modes"].getArray())
        {
            for (const auto& each : *modes)
            {
                const auto parts = juce::StringArray::fromTokens (each.toString(), " ", "");

                if (parts.size() != 3)
                    return std::nullopt;

                MeasuredHits::Mode mode { .hertz = parts[0].getDoubleValue(), .levels = readLevels (parts[1], highest) };

                for (const auto& turns : juce::StringArray::fromTokens (parts[2], ",", ""))
                    mode.turns.push_back (0.01f * (float) turns.getIntValue());

                hit.modes.push_back (std::move (mode));
            }
        }

        const auto fits = [&hits] (const std::vector<std::vector<float>>& lines, const std::vector<float>& edges)
        {
            return lines.size() + 1 == edges.size()
                   && std::all_of (lines.begin(), lines.end(), [&hits] (const auto& line) { return line.size() <= hits.times.size(); });
        };

        return fits (hit.noise, hits.bands) && fits (hit.side, hits.sideBands) && ! hit.spectrum.empty() ? std::optional (std::move (hit))
                                                                                                         : std::nullopt;
    }
} // namespace

std::optional<MeasuredHits> readMeasuredHits (std::string_view json)
{
    // JUCE's reader itself, as this is Phazite's own data, compiled in: no one else's text comes here (model/base/Json.h).
    const auto file = juce::JSON::parse (juce::String::fromUTF8 (json.data(), (int) json.size()));
    MeasuredHits hits { .times = readRising (file["times"], 0.001f),
                        .bands = readRising (file["bands"], 1.0f),
                        .sideBands = readRising (file["sideBands"], 1.0f),
                        .spectrumStep = (double) file["spectrumStep"] };
    const auto* drums = file["drums"].getArray();

    if (hits.times.size() < 2 || hits.bands.size() < 2 || hits.sideBands.size() < 2 || hits.spectrumStep <= 0.0 || drums == nullptr)
        return std::nullopt;

    for (const auto& drum : *drums)
    {
        auto& made = hits.drums[drum["name"].toString().toStdString()];

        if (const auto* list = drum["hits"].getArray())
        {
            for (const auto& each : *list)
            {
                auto hit = readHit (each, hits);

                if (! hit.has_value())
                    return std::nullopt;

                made.push_back (std::move (*hit));
            }
        }

        if (made.empty())
            return std::nullopt;
    }

    return hits;
}

const MeasuredHits& getMeasuredHits (std::string_view name)
{
    static std::mutex lock;
    static std::map<std::string, MeasuredHits, std::less<>> read;
    const std::scoped_lock scope (lock);
    const auto found = read.find (name);

    if (found != read.end())
        return found->second;

    const auto fileName = juce::String::fromUTF8 (name.data(), (int) name.size()) + ".json"; // not user text: a file's name
    auto& hits = read[std::string (name)];

    for (int i = 0; i < PhaziteDrumData::namedResourceListSize; ++i)
    {
        if (fileName != PhaziteDrumData::originalFilenames[i])
            continue;

        int size = 0;
        const auto* data = PhaziteDrumData::getNamedResource (PhaziteDrumData::namedResourceList[i], size);

        if (auto held = readMeasuredHits ({ data, (size_t) size }))
            hits = std::move (*held);
    }

    jassert (! hits.drums.empty()); // no such file, or a damaged one: tests/MeasuredHitTests.cpp reads each
    return hits;
}

Sound makeHit (const MeasuredHits& from, const MeasuredHits::Hit& hit, double sampleRate, std::uint32_t seed, double pitch, double longest)
{
    // Until the last of its levels, or where it is cut.
    size_t last = 0;

    for (const auto& mode : hit.modes)
        last = std::max (last, mode.levels.size());

    for (const auto* rows : { &hit.noise, &hit.side })
        for (const auto& row : *rows)
            last = std::max (last, row.size());

    const auto rings = (double) from.times[std::min (last, from.times.size() - 1)];
    const auto length = std::max (64, (int) std::lround (std::min (rings, longest) * sampleRate));
    Sound sound (2, length);
    sound.clear();
    const std::span middle (sound.getWritePointer (0), (size_t) length), side (sound.getWritePointer (1), (size_t) length);

    for (const auto& mode : hit.modes)
        addMode (middle, from.times, mode, sampleRate, pitch);

    for (int i = 0; i < 16; ++i)
        middle[(size_t) i] *= (float) i / 16.0f; // a mode begins at any place in its turn

    const auto noises = makeNoises (hit.spectrum, from.spectrumStep * pitch, (size_t) length, ! hit.modes.empty(), sampleRate, seed);
    addNoise (middle, from, hit.noise, from.bands, hit.spectrum, noises, 0, sampleRate, pitch);
    addNoise (side, from, hit.side, from.sideBands, hit.spectrum, noises, noises[0].size() / 2, sampleRate, pitch); // another part of them

    const auto fade = std::min (length / 4, (int) ((rings > longest ? 0.1 : 0.01) * sampleRate));

    for (int i = 0; i < length; ++i)
    {
        const auto gain = i >= length - fade ? (float) (length - 1 - i) / (float) fade : 1.0f;
        const auto m = middle[(size_t) i] * gain, s = side[(size_t) i] * gain;
        middle[(size_t) i] = m + s;
        side[(size_t) i] = m - s;
    }

    return sound;
}
} // namespace phazite::devices::drums
