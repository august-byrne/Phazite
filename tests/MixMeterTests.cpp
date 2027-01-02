// SPDX-License-Identifier: AGPL-3.0-or-later
// What a mix check measures of a sound as it streams past (src/engine/analysis/MixMeter.h): the windows a song is cut into,
// each one's peaks and bands, and the loudness range.
#include "TestHelpers.h"
#include "engine/analysis/MixMeter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using phazite::engine::MixMeasure;
using phazite::engine::MixMeter;
using phazite::engine::MixWindows;
using phazite::engine::StereoPower;

namespace
{
constexpr double rate = 48000.0;

// Two bars of a second each.
std::shared_ptr<const MixWindows> makeTwoBars()
{
    return std::make_shared<const MixWindows> (phazite::engine::makeMixWindows ({ 0, 48000, 96000 }, rate));
}

float sine (int sample, double frequency, float amplitude, double phase = 0.0)
{
    return amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * sample / rate + phase);
}

// Two seconds of a sound, given a sample at a time (left, right), measured in blocks of so many samples.
MixMeasure measure (const std::function<std::pair<float, float> (int)>& sound, int blockSize = 512)
{
    const auto windows = makeTwoBars();
    MixMeter meter (windows, { .truePeak = true, .lows = true });
    const auto length = (int) windows->starts.back();
    juce::AudioBuffer<float> audio (2, length);

    for (int i = 0; i < length; ++i)
    {
        const auto [left, right] = sound (i);
        audio.setSample (0, i, left);
        audio.setSample (1, i, right);
    }

    for (int start = 0; start < length; start += blockSize)
    {
        const float* const channels[] { audio.getReadPointer (0, start), audio.getReadPointer (1, start) };
        meter.process (channels, 2, std::min (blockSize, length - start));
    }

    return meter.finish();
}

// Which of a window's bands is the strongest.
int findStrongest (const MixMeasure::Window& window)
{
    const auto strongest = std::max_element (window.bands.begin(), window.bands.end(),
                                             [] (const StereoPower& a, const StereoPower& b) { return a.getPower() < b.getPower(); });
    return (int) std::distance (window.bands.begin(), strongest);
}
} // namespace

TEST_CASE ("A mix's windows cut each bar into equal ones of at most a tenth of a second, and none lies over a bar line")
{
    // A bar of 1 s, one of 0.25 s and one of no length.
    const auto windows = phazite::engine::makeMixWindows ({ 0, 48000, 60000, 60000 }, rate);
    REQUIRE (windows.getNumBars() == 3);
    REQUIRE (windows.getNumWindows() == 13);
    CHECK (windows.firstOfBar == std::vector<int> { 0, 10, 13, 13 });
    CHECK (windows.starts[10] == 48000);
    CHECK (windows.starts.back() == 60000);

    for (int window = 0; window < windows.getNumWindows(); ++window)
        CHECK (windows.getLength (window) == (window < 10 ? 4800 : 4000));

    CHECK (phazite::engine::makeMixWindows ({}, rate).getNumWindows() == 0);
}

TEST_CASE ("A mix meter puts a tone's power in its own band, in every window")
{
    const std::pair<double, int> tones[] { { 40.0, 0 },  { 85.0, 1 },   { 180.0, 2 },  { 350.0, 3 },
                                           { 700.0, 4 }, { 1400.0, 5 }, { 3000.0, 6 }, { 9000.0, 7 } };

    for (const auto& [frequency, band] : tones)
    {
        CAPTURE (frequency);
        const auto measured = measure (
            [tone = frequency] (int i)
            {
                const auto value = sine (i, tone, 0.5f);
                return std::pair { value, value };
            });

        // From the second window on, once the crossovers have settled.
        for (std::size_t window = 1; window < measured.windows.size(); ++window)
            CHECK (findStrongest (measured.windows[window]) == band);

        // Half its amplitude's square, less what lies in the bands beside it.
        CHECK (measured.windows[5].bands[(std::size_t) band].getPower() > 0.04f);
        CHECK (measured.windows[5].bands[(std::size_t) band].getPower() < 0.13f);
    }
}

TEST_CASE ("A mix meter tells what two sides lose in mono, and what they hold at the sides")
{
    const auto alike = measure (
        [] (int i)
        {
            const auto value = sine (i, 700.0, 0.5f);
            return std::pair { value, value };
        });
    const auto opposite = measure (
        [] (int i)
        {
            const auto value = sine (i, 700.0, 0.5f);
            return std::pair { value, -value };
        });

    const auto& same = alike.windows[5].bands[4];
    CHECK (same.getMono() == doctest::Approx (same.getPower()));
    CHECK (same.getSide() == doctest::Approx (0.0f));

    const auto& against = opposite.windows[5].bands[4];
    CHECK (against.getMono() == doctest::Approx (0.0f));
    CHECK (against.getSide() == doctest::Approx (against.getPower()));

    // The low trace is the mono sum below 120 Hz.
    const auto low = measure (
        [] (int i)
        {
            const auto value = sine (i, 50.0, 0.5f);
            return std::pair { value, value };
        });
    const auto lowAgainst = measure (
        [] (int i)
        {
            const auto value = sine (i, 50.0, 0.5f);
            return std::pair { value, -value };
        });
    REQUIRE (low.lows.size() == 2000); // one a millisecond
    CHECK (*std::max_element (low.lows.begin() + 200, low.lows.end()) > 0.4f);
    CHECK (*std::max_element (lowAgainst.lows.begin(), lowAgainst.lows.end()) == doctest::Approx (0.0f));
}

TEST_CASE ("A mix meter finds a peak in its own window, and one between the samples, whatever the blocks")
{
    // A single sample over full scale in the 11th window; and, in the 16th, a sine at a quarter of the rate whose samples
    // lie at 0.707 of its peaks.
    const auto sound = [] (int i)
    {
        const auto value = i == 50000                ? 1.5f
                           : i >= 72000 && i < 76800 ? sine (i, rate / 4.0, 1.2f, juce::MathConstants<double>::pi / 4.0)
                                                     : 0.0f;
        return std::pair { 0.0f, value };
    };

    const auto measured = measure (sound);
    CHECK (measured.windows[10].peak == doctest::Approx (1.5f));
    CHECK (measured.windows[10].truePeak >= 1.5f);
    CHECK (measured.windows[9].peak == doctest::Approx (0.0f));
    CHECK (measured.windows[15].peak == doctest::Approx (1.2f * 0.7071f).epsilon (0.001));
    CHECK (measured.windows[15].truePeak == doctest::Approx (1.2f).epsilon (0.12)); // the burst's edges ring a little over it

    // Blocks of an odd size measure the same, the bands but for what single precision rounds.
    const auto again = measure (sound, 37);
    REQUIRE (again.windows.size() == measured.windows.size());

    for (std::size_t window = 0; window < measured.windows.size(); ++window)
    {
        CHECK (juce::exactlyEqual (again.windows[window].peak, measured.windows[window].peak));
        CHECK (juce::exactlyEqual (again.windows[window].truePeak, measured.windows[window].truePeak));

        for (std::size_t band = 0; band < measured.windows[window].bands.size(); ++band)
            CHECK (again.windows[window].bands[band].right == doctest::Approx (measured.windows[window].bands[band].right));
    }
}

TEST_CASE ("A sound shorter than its windows leaves the rest silent, and what comes after them is dropped")
{
    const auto windows = makeTwoBars();
    juce::AudioBuffer<float> audio (1, 48000);

    for (int i = 0; i < audio.getNumSamples(); ++i)
        audio.setSample (0, i, sine (i, 440.0, 0.5f));

    MixMeter half (windows, {});
    half.process (audio.getArrayOfReadPointers(), 1, audio.getNumSamples());
    const auto measured = half.finish();
    REQUIRE (measured.windows.size() == 20);
    CHECK (measured.windows[9].peak > 0.49f);
    CHECK (juce::exactlyEqual (measured.windows[10].peak, 0.0f));
    CHECK (juce::exactlyEqual (measured.windows[10].loudness, MixMeasure::silent));
    CHECK (measured.lows.empty()); // not asked for

    MixMeter longer (windows, {});

    for (int i = 0; i < 3; ++i)
        longer.process (audio.getArrayOfReadPointers(), 1, audio.getNumSamples());

    CHECK (longer.finish().windows.size() == 20);
}

TEST_CASE ("A sound without lows keeps no trace of them, and one whose lows come later a silent one up to there")
{
    const auto toBoth = [] (float value) { return std::pair (value, value); };

    // Faded in, as what starts all at once has lows for a moment.
    const auto high = [&toBoth] (int sample) { return toBoth (sine (sample, 1000.0, 0.5f * std::min (1.0f, (float) sample / 4800.0f))); };
    CHECK (measure (high).lows.empty());

    const auto later = measure ([&toBoth] (int sample) { return toBoth (sample < 48000 ? 0.0f : sine (sample, 50.0, 0.5f)); });
    REQUIRE (later.lows.size() == 2000); // one a millisecond
    CHECK (std::all_of (later.lows.begin(), later.lows.begin() + 1000, [] (float value) { return std::abs (value) < 1.0e-6f; }));
    CHECK (*std::max_element (later.lows.begin() + 1200, later.lows.end()) == doctest::Approx (0.5f).epsilon (0.05));
}

TEST_CASE ("A sound is heard past a channel as that turns, narrows or moves everything that goes through it")
{
    using Stereo = std::pair<float, float>;
    using Sound = std::function<Stereo (int)>;

    // A wide bass and one in the middle in the same band, and a lead: a channel's sounds, each of whole cycles a window, so that
    // what is measured of them together is the sum of what is of each.
    const Sound wide = [] (int i) { return Stereo { sine (i, 80.0, 0.2f), sine (i, 80.0, 0.2f, 2.0) }; };
    const Sound middle = [] (int i)
    {
        const auto value = sine (i, 100.0, 0.15f);
        return Stereo { value, value };
    };
    const Sound lead = [] (int i) { return Stereo { sine (i, 700.0, 0.1f), sine (i, 700.0, 0.1f, 1.0) }; };

    struct Channel
    {
        const char* name;
        std::function<Stereo (const Stereo&, int)> play;
    };

    // Turns the middle and the sides, each by so much.
    const auto turn = [] (float middleBy, float sidesBy)
    {
        return [middleBy, sidesBy] (const Stereo& in, int)
        {
            const auto sum = (in.first + in.second) / 2.0f * middleBy, side = (in.first - in.second) / 2.0f * sidesBy;
            return Stereo { sum + side, sum - side };
        };
    };

    const std::vector<Channel> channels {
        { "nothing", turn (1.0f, 1.0f) },
        { "far louder", turn (30.0f, 30.0f) },
        { "a fader, or a compressor, that moves every three windows",
          [&turn] (const Stereo& in, int i)
          {
              const auto gain = (i / 14400) % 2 == 1 ? 0.2f : 0.7f;
              return turn (gain, gain) (in, i);
          } },
        { "mono", turn (1.0f, 0.0f) },
        { "narrower", turn (1.0f, 0.5f) },
        { "its sides alone", turn (0.0f, 1.0f) },
    };

    // In decibels, from -50 dB up, under which are only the slopes of the bands beside a sound's own.
    const auto getApart = [] (float is, float should)
    { return 10.0f * std::abs (std::log10 (std::max (is, 1.0e-5f) / std::max (should, 1.0e-5f))); };

    // The power of its lows in a window, by their trace.
    const auto windows = makeTwoBars();
    const auto getLows = [&windows] (const MixMeasure& measured, std::size_t window)
    {
        auto power = 0.0f;
        const auto end = std::min (windows->firstLow[window + 1], (int) measured.lows.size());

        for (auto i = windows->firstLow[window]; i < end; ++i)
            power += measured.lows[(std::size_t) i] * measured.lows[(std::size_t) i] / 100.0f;

        return power;
    };

    for (const auto& channel : channels)
    {
        INFO (std::string (channel.name));
        const auto add = [&] (int i)
        {
            const auto a = wide (i), b = middle (i), c = lead (i);
            return Stereo { a.first + b.first + c.first, a.second + b.second + c.second };
        };
        const auto into = measure (add);
        const auto outOf = measure ([&] (int i) { return channel.play (add (i), i); });

        for (const auto& sound : { wide, middle, lead })
        {
            auto heard = measure (sound);
            phazite::engine::hearThrough (heard, into, outOf, *windows);

            // As it is measured behind such a channel of its own.
            const auto alone = measure ([&] (int i) { return channel.play (sound (i), i); });

            // The last of each three, as a band rings on for a moment after the fader has moved.
            for (std::size_t window = 5; window < heard.windows.size(); window += 3)
            {
                CAPTURE (window);
                const auto& is = heard.windows[window];
                const auto& should = alone.windows[window];
                CHECK (std::abs (is.peak - should.peak) <= 0.1f * should.peak + 0.01f);
                CHECK (getApart (getLows (heard, window), getLows (alone, window)) <= 0.5f);

                if (should.loudness > -50.0f)
                    CHECK (is.loudness == doctest::Approx (should.loudness).epsilon (0.01)); // half an LU

                for (std::size_t band = 0; band < is.bands.size(); ++band)
                {
                    CAPTURE (band);
                    CHECK (getApart (is.bands[band].left, should.bands[band].left) <= 0.5f);
                    CHECK (getApart (is.bands[band].right, should.bands[band].right) <= 0.5f);
                    CHECK (getApart (is.bands[band].getMono(), should.bands[band].getMono()) <= 0.5f);
                }
            }
        }
    }
}

TEST_CASE ("The sides that a channel makes of all that comes in don't count as those of the one sound that was wide before")
{
    using Stereo = std::pair<float, float>;
    using Sound = std::function<Stereo (int)>;

    // In one band, each of whole cycles a window: a lead in the middle, and 12 dB under it a pad whose sides have nothing in
    // common, and a guitar hard left.
    const Sound lead = [] (int i) { return Stereo { sine (i, 650.0, 0.2f), sine (i, 650.0, 0.2f) }; };
    const Sound pad = [] (int i) { return Stereo { sine (i, 700.0, 0.05f), sine (i, 700.0, 0.05f, juce::MathConstants<double>::halfPi) }; };
    const Sound guitar = [] (int i) { return Stereo { sine (i, 750.0, 0.05f), 0.0f }; };
    const Sound all = [&] (int i)
    {
        const auto a = lead (i), b = pad (i), c = guitar (i);
        return Stereo { a.first + b.first + c.first, a.second + b.second + c.second };
    };

    struct Channel
    {
        const char* name;
        std::function<Sound (const Sound&)> put;
    };

    // What is in the middle once more at the sides, 5 ms late and half as loud, as a chorus or a reverb has it many times.
    const auto echo = [] (float gain)
    {
        return [gain] (const Sound& sound)
        {
            return [gain, sound] (int i)
            {
                const auto [left, right] = sound (i);
                const auto [earlierLeft, earlierRight] = sound (i - 240);
                const auto side = (earlierLeft + earlierRight) / 4.0f;
                return Stereo { (left + side) * gain, (right - side) * gain };
            };
        };
    };

    const std::vector<Channel> channels {
        { "panned",
          [] (const Sound& sound)
          {
              return [sound] (int i)
              {
                  const auto [left, right] = sound (i);
                  return Stereo { left, right / 2.0f };
              };
          } },
        { "echoed", echo (1.0f) },
        { "echoed and ducked, its sides quieter than they came in", echo (0.2f) },
    };

    const auto getDecibels = [] (float power) { return 10.0f * std::log10 (power); };
    const auto into = measure (all);

    for (const auto& channel : channels)
    {
        INFO (std::string (channel.name));
        const auto outOf = measure (channel.put (all));
        constexpr std::size_t window = 10, band = 4; // 500 Hz to 1 kHz

        for (const auto& sound : { lead, pad })
        {
            auto measured = measure (sound);
            phazite::engine::hearThrough (measured, into, outOf, *makeTwoBars());
            const auto& is = measured.windows[window].bands[band];
            const auto alone = measure (channel.put (sound));
            const auto& should = alone.windows[window].bands[band];
            CHECK (std::abs (getDecibels (is.getPower() / should.getPower())) <= 1.0f);
            CHECK (std::abs (getDecibels (is.getPower() / is.getMono()) - getDecibels (should.getPower() / should.getMono())) <= 1.0f);
        }

        // No further to the left than that.
        auto measured = measure (guitar);
        phazite::engine::hearThrough (measured, into, outOf, *makeTwoBars());
        const auto& is = measured.windows[window].bands[band];
        CHECK (is.right >= 0.0f);
        CHECK (is.right <= 0.2f * is.left);
    }
}

TEST_CASE ("A channel that pans, makes sides of the middle or plays on by itself gives a sound no more than its share")
{
    using Stereo = std::pair<float, float>;
    const auto windows = makeTwoBars();
    const auto isNear = [] (float is, float should) { return std::abs (is - should) <= 0.05f * should; };

    // A bass in the middle, in the first bar alone, and a quieter one beside it.
    const auto bass = [] (int i) { return i < 48000 ? sine (i, 80.0, 0.2f) : 0.0f; };
    const auto both = [bass] (int i) { return i < 48000 ? bass (i) + sine (i, 100.0, 0.1f) : 0.0f; };
    const auto inMiddle = [] (const std::function<float (int)>& sound)
    { return measure ([&sound] (int i) { return Stereo { sound (i), sound (i) }; }); };
    const auto into = inMiddle (both);
    const auto before = inMiddle (bass);
    const auto& own = before.windows[5].bands[1];
    const auto hearPast = [&] (const MixMeasure& outOf)
    {
        auto heard = before;
        phazite::engine::hearThrough (heard, into, outOf, *windows);
        return heard;
    };

    // Panned: a quarter of it left on the right.
    const auto panned = hearPast (measure ([both] (int i) { return Stereo { both (i), both (i) / 4.0f }; }));
    CHECK (isNear (panned.windows[5].bands[1].left, own.left));
    CHECK (isNear (panned.windows[5].bands[1].right, own.right / 16.0f));

    // Its sides in nothing of each other, as a chorus makes them of it: as much of them the bass's as of the middle before.
    const auto chorus =
        measure ([] (int i) { return i < 48000 ? Stereo { sine (i, 80.0, 0.2f), sine (i, 100.0, 0.2f) } : Stereo { 0.0f, 0.0f }; });
    const auto chorused = hearPast (chorus);
    const auto share = own.getMono() / into.windows[5].bands[1].getMono();
    CHECK (share > 0.6f);
    CHECK (share < 0.9f);
    CHECK (isNear (chorused.windows[5].bands[1].getSide(), share * chorus.windows[5].bands[1].getSide()));
    CHECK (isNear (chorused.windows[5].bands[1].getMono(), share * chorus.windows[5].bands[1].getMono()));

    // A tail that rings on through the second bar, where nothing comes in, is nobody's: not its bands, its peaks or its lows.
    const auto rung = hearPast (measure (
        [] (int i)
        {
            const auto value = sine (i, 80.0, 0.3f);
            return Stereo { value, value };
        }));
    CHECK (rung.windows[12].bands[1].getPower() < 1.0e-9f);
    CHECK (rung.windows[12].peak < 1.0e-6f);
    REQUIRE (rung.lows.size() == 2000);
    CHECK (std::all_of (rung.lows.begin() + 1200, rung.lows.end(), [] (float value) { return std::abs (value) < 1.0e-6f; }));
    CHECK (*std::max_element (rung.lows.begin() + 500, rung.lows.begin() + 900) > 0.2f);

    // One of its sides upside down, which the channel turns back: in the middle again.
    const auto upsideDown = [] (const std::function<float (int)>& sound)
    { return measure ([&sound] (int i) { return Stereo { sound (i), -sound (i) }; }); };
    auto turnedBack = upsideDown (bass);
    phazite::engine::hearThrough (turnedBack, upsideDown (both), into, *windows);
    CHECK (isNear (turnedBack.windows[5].bands[1].getMono(), own.getMono()));
    CHECK (turnedBack.windows[5].bands[1].getSide() < 1.0e-6f);

    // One that another cancels whole on its way in, so that nothing comes in, is what it was.
    const auto nothing = measure ([] (int) { return Stereo {}; });
    auto cancelled = before;
    phazite::engine::hearThrough (cancelled, nothing, nothing, *windows);
    CHECK (isNear (cancelled.windows[5].bands[1].left, own.left));
    CHECK (isNear (cancelled.windows[5].bands[1].getMono(), own.getMono()));
    CHECK (isNear (cancelled.windows[5].peak, before.windows[5].peak));
    CHECK (std::equal (cancelled.lows.begin(), cancelled.lows.end(), before.lows.begin(), before.lows.end(),
                       [] (float is, float was) { return std::abs (is - was) < 1.0e-6f; }));
}

TEST_CASE ("The loudness range runs from the 10th to the 95th percentile, without what the gates leave out")
{
    CHECK_FALSE (phazite::engine::getLoudnessRange ({}).has_value());
    CHECK_FALSE (phazite::engine::getLoudnessRange (std::vector<float> (50, -80.0f)).has_value()); // under -70 LUFS

    // Half quiet, half loud: EBU Tech 3342's first test signal, two tones 10 dB apart.
    std::vector<float> steps (100, -30.0f);
    std::fill (steps.begin() + 50, steps.end(), -20.0f);
    CHECK (phazite::engine::getLoudnessRange (steps).value_or (0.0f) == doctest::Approx (10.0f));

    // A long intro 40 LU down is under the gate: it says nothing of the range.
    std::vector<float> intro (100, -60.0f);
    std::fill (intro.begin() + 50, intro.end(), -20.0f);
    CHECK (phazite::engine::getLoudnessRange (intro).value_or (-1.0f) == doctest::Approx (0.0f));
}
