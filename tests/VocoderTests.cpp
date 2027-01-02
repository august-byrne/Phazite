// SPDX-License-Identifier: AGPL-3.0-or-later
// The vocoder's DSP (src/devices/vocoder/Vocoder.h): its bands following the voice, the voice's tone on the carrier and
// Formant moving it, silence for silence, a track's sound as the carrier only when one feeds it, the consonants' noise, a
// level about the voice's, from the moment the carrier comes in, Stereo keeping the mono sum, the same at each render, and a
// change of its bands while it plays.
#include "TestHelpers.h"
#include "devices/dsp/Filters.h"
#include "devices/vocoder/Vocoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
using devices::Vocoder;

constexpr double rate = 48000.0;
constexpr int blockSize = 480;
constexpr double twoPi = juce::MathConstants<double>::twoPi;
constexpr double c3 = 130.8127826502993;

std::vector<float> getDefaults()
{
    std::vector<float> values;

    for (const auto& parameter : Vocoder::info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

void setCarrier (std::vector<float>& values, Vocoder::Carrier carrier)
{
    values[Vocoder::carrier] = (float) carrier;
}

// Plays a voice (the same on both sides) through a vocoder in blocks of 10 ms, with a sidechain if given; `beforeBlock` is
// called with each block's number first.
juce::AudioBuffer<float> play (Vocoder& vocoder, const std::vector<float>& values, const std::vector<float>& voice,
                               const std::vector<float>* sidechain = nullptr, const std::function<void (int)>& beforeBlock = {})
{
    const auto numSamples = (int) voice.size();
    juce::AudioBuffer<float> out (2, numSamples);

    for (int i = 0; i < numSamples; ++i)
        for (int channel = 0; channel < 2; ++channel)
            out.setSample (channel, i, voice[(size_t) i]);

    for (int start = 0, number = 0; start < numSamples; start += blockSize, ++number)
    {
        if (beforeBlock)
            beforeBlock (number);

        const auto length = std::min (blockSize, numSamples - start);
        float* channels[] = { out.getWritePointer (0, start), out.getWritePointer (1, start) };
        const float* key[] = { sidechain != nullptr ? sidechain->data() + start : nullptr,
                               sidechain != nullptr ? sidechain->data() + start : nullptr };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = values;

        if (sidechain != nullptr)
        {
            block.sidechain = key;
            block.numSidechainChannels = 2;
        }

        vocoder.process (block);
    }

    return out;
}

juce::AudioBuffer<float> play (const std::vector<float>& values, const std::vector<float>& voice,
                               const std::vector<float>* sidechain = nullptr)
{
    Vocoder vocoder;
    vocoder.prepare (rate, blockSize);
    return play (vocoder, values, voice, sidechain);
}

std::vector<float> makeNoise (int numSamples, float level = 0.5f, int seed = 1)
{
    std::vector<float> sound ((size_t) numSamples);
    juce::Random random (seed);

    for (auto& sample : sound)
        sample = level * (random.nextFloat() * 2.0f - 1.0f);

    return sound;
}

// Pink noise (Paul Kellet's filters over white noise), at an RMS level in decibels.
std::vector<float> makePinkNoise (int numSamples, float rmsDecibels)
{
    auto white = makeNoise (numSamples, 1.0f, 5);
    std::vector<float> pink ((size_t) numSamples);
    auto b0 = 0.0, b1 = 0.0, b2 = 0.0, b3 = 0.0, b4 = 0.0, b5 = 0.0, b6 = 0.0, sum = 0.0;

    for (size_t i = 0; i < white.size(); ++i)
    {
        const auto w = (double) white[i];
        b0 = 0.99886 * b0 + w * 0.0555179;
        b1 = 0.99332 * b1 + w * 0.0750759;
        b2 = 0.96900 * b2 + w * 0.1538520;
        b3 = 0.86650 * b3 + w * 0.3104856;
        b4 = 0.55000 * b4 + w * 0.5329522;
        b5 = -0.7616 * b5 - w * 0.0168980;
        pink[i] = (float) (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362);
        b6 = w * 0.115926;
        sum += (double) pink[i] * pink[i];
    }

    const auto scale = juce::Decibels::decibelsToGain (rmsDecibels) / std::sqrt (sum / numSamples);

    for (auto& sample : pink)
        sample = (float) (sample * scale);

    return pink;
}

std::vector<float> makeSine (double hertz, int numSamples, float level = 0.5f)
{
    std::vector<float> sound ((size_t) numSamples);

    for (int i = 0; i < numSamples; ++i)
        sound[(size_t) i] = level * (float) std::sin (twoPi * hertz * i / rate);

    return sound;
}

std::vector<float> makeSaw (double hertz, int numSamples, float level = 0.5f)
{
    std::vector<float> sound ((size_t) numSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        const auto phase = hertz * i / rate;
        sound[(size_t) i] = level * (float) (2.0 * (phase - std::floor (phase)) - 1.0);
    }

    return sound;
}

// A sound through a filter of a shape.
std::vector<float> filtered (std::vector<float> sound, phazite::devices::dsp::FilterShape shape, double hertz, double q, double gain = 0.0)
{
    const auto coefficients = phazite::devices::dsp::makeFilter (shape, hertz, rate, q, gain);
    phazite::devices::dsp::Filter filter;

    for (auto& sample : sound)
        sample = filter.process (sample, coefficients);

    return sound;
}

// An "a": how loud its four formants make a harmonic at a frequency, in decibels, and one sung at a pitch, with the harmonics
// there are under 12 kHz.
double getVowelLevel (double hertz)
{
    struct VowelFormant
    {
        double hertz, width;
    };

    constexpr VowelFormant formants[] { { 730.0, 90.0 }, { 1090.0, 110.0 }, { 2440.0, 170.0 }, { 3400.0, 250.0 } };
    auto decibels = -20.0 * std::log10 (hertz / 100.0);

    for (const auto& [centre, width] : formants)
        decibels -= 20.0 * std::log10 (std::hypot (1.0 - hertz * hertz / (centre * centre), hertz * width / (centre * centre)));

    return decibels;
}

std::vector<float> makeVowel (double pitch, int numSamples)
{
    std::vector<float> voice ((size_t) numSamples);

    for (int harmonic = 1; harmonic * pitch < 12000.0; ++harmonic)
    {
        const auto amplitude = 0.07 * juce::Decibels::decibelsToGain (getVowelLevel (harmonic * pitch), -200.0);

        for (size_t i = 0; i < voice.size(); ++i)
            voice[i] += (float) (amplitude * std::cos (twoPi * harmonic * pitch * (double) i / rate));
    }

    return voice;
}

// A pulse wave without an offset, high for a share of each cycle (at the least for one sample).
std::vector<float> makePulse (double hertz, double share, int numSamples)
{
    const auto period = rate / hertz, high = std::max (1.0, share * period);
    std::vector<float> sound ((size_t) numSamples);

    for (size_t i = 0; i < sound.size(); ++i)
        sound[i] = (float) (0.8 * ((std::fmod ((double) i, period) < high ? 1.0 : 0.0) - high / period));

    return sound;
}

// A chord of four saws.
std::vector<float> makeChord (int numSamples, float level = 0.2f)
{
    std::vector<float> chord ((size_t) numSamples);

    for (const auto hertz : { 130.81, 155.56, 196.0, 261.63 })
    {
        const auto note = makeSaw (hertz, numSamples, level);

        for (size_t i = 0; i < chord.size(); ++i)
            chord[i] += note[i];
    }

    return chord;
}

// A sound as it goes in, the same on both sides.
juce::AudioBuffer<float> toBothSides (const std::vector<float>& sound)
{
    juce::AudioBuffer<float> sides (2, (int) sound.size());

    for (int channel = 0; channel < 2; ++channel)
        sides.copyFrom (channel, 0, sound.data(), (int) sound.size());

    return sides;
}

double rmsDecibels (const juce::AudioBuffer<float>& sound, int channel, int from, int to)
{
    auto sum = 0.0;

    for (int i = from; i < to; ++i)
        sum += (double) sound.getSample (channel, i) * sound.getSample (channel, i);

    return juce::Decibels::gainToDecibels (std::sqrt (sum / std::max (1, to - from)), -200.0);
}

// The left side's level around a frequency over the second half, in decibels: through a narrow band-pass.
double levelNear (const juce::AudioBuffer<float>& sound, double hertz)
{
    std::vector<float> left ((size_t) sound.getNumSamples());

    for (int i = 0; i < sound.getNumSamples(); ++i)
        left[(size_t) i] = sound.getSample (0, i);

    left = filtered (left, phazite::devices::dsp::FilterShape::bandPass, hertz, 8.0);
    left = filtered (left, phazite::devices::dsp::FilterShape::bandPass, hertz, 8.0);
    auto sum = 0.0;

    for (auto i = left.size() / 2; i < left.size(); ++i)
        sum += (double) left[i] * left[i];

    return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) (left.size() / 2)), -200.0);
}

// How strong one frequency is in the left side over the second half (its amplitude), from one bin of a Fourier transform.
double amplitudeAt (const juce::AudioBuffer<float>& sound, double hertz)
{
    const auto half = sound.getNumSamples() / 2;
    const auto length = std::max (1, (int) std::lround (std::floor (half * hertz / rate) * rate / hertz));
    auto re = 0.0, im = 0.0;

    for (int i = 0; i < length; ++i)
    {
        const auto sample = (double) sound.getSample (0, half + i);
        re += sample * std::cos (twoPi * hertz * (half + i) / rate);
        im += sample * std::sin (twoPi * hertz * (half + i) / rate);
    }

    return 2.0 * std::sqrt (re * re + im * im) / length;
}
} // namespace

TEST_CASE ("The vocoder describes itself: a sidechain for its carrier, and its bands log-spaced from low to high")
{
    CHECK (devices::isValid (Vocoder::info));
    CHECK (Vocoder::info.hasSidechain);
    CHECK (devices::findParameter (Vocoder::info, devices::mixParameterID) >= 0);

    auto values = getDefaults();
    REQUIRE (Vocoder::getNumBands (values) == 16);
    CHECK (Vocoder::getBandFrequency (values, 0) == doctest::Approx (100.0));
    CHECK (Vocoder::getBandFrequency (values, 15) == doctest::Approx (10000.0));
    CHECK (Vocoder::getBandFrequency (values, 1) / Vocoder::getBandFrequency (values, 0)
           == doctest::Approx (Vocoder::getBandFrequency (values, 9) / Vocoder::getBandFrequency (values, 8)));

    // Formant moves where the carrier's bands are, not the voice's.
    values[Vocoder::formant] = 12.0f;
    CHECK (Vocoder::getCarrierBandFrequency (values, 3, rate) == doctest::Approx (2.0 * Vocoder::getBandFrequency (values, 3)));
    values[Vocoder::bands] = 5.0f;
    CHECK (Vocoder::getNumBands (values) == 40);
}

TEST_CASE ("The vocoder's bands follow the voice: up as it speaks, down as it stops, and only near what it says")
{
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::noise);

    // A 1 kHz tone for 200 ms, then silence.
    std::vector<float> voice (48000, 0.0f);

    for (int i = 0; i < 9600; ++i)
        voice[(size_t) i] = 0.3f * (float) std::sin (twoPi * 1000.0 * i / rate);

    const auto out = play (values, voice);
    const auto speaking = rmsDecibels (out, 0, 4800, 9600);
    CHECK (speaking > -40.0);
    CHECK (rmsDecibels (out, 0, 9600 + 4800, 9600 + 9600) < speaking - 30.0); // 100 ms after: five releases of 20 ms

    // Near 1 kHz, much louder than two octaves away, either way.
    std::vector<float> held (48000);

    for (int i = 0; i < 48000; ++i)
        held[(size_t) i] = 0.3f * (float) std::sin (twoPi * 1000.0 * i / rate);

    const auto steady = play (values, held);
    CHECK (levelNear (steady, 1000.0) > levelNear (steady, 4000.0) + 25.0);
    CHECK (levelNear (steady, 1000.0) > levelNear (steady, 250.0) + 25.0);
}

TEST_CASE ("The vocoder puts the voice's tone on the buzz, and Formant moves it up")
{
    auto values = getDefaults();
    values[Vocoder::unvoiced] = 0.0f; // the buzz alone

    // A voice of noise with a strong peak at 2 kHz: the buzz comes out louder near 2 kHz than near 500 Hz, in its harmonics.
    const auto voice = filtered (makeNoise (96000, 0.2f), phazite::devices::dsp::FilterShape::bell, 2000.0, 2.0, 18.0);
    const auto out = play (values, voice);
    CHECK (levelNear (out, 2000.0) > levelNear (out, 500.0) + 10.0);
    CHECK (amplitudeAt (out, 15.0 * c3) > 0.01); // a harmonic of C3, near 2 kHz

    // An octave up: the peak near 4 kHz.
    values[Vocoder::formant] = 12.0f;
    const auto moved = play (values, voice);
    CHECK (levelNear (moved, 4000.0) > levelNear (moved, 2000.0) + 6.0);
    CHECK (levelNear (moved, 4000.0) > levelNear (out, 4000.0) + 6.0);
}

TEST_CASE ("The vocoder is silent for silence, whatever its carrier, and with Track until a track feeds it")
{
    const std::vector<float> silence (48000, 0.0f);
    const auto saw = makeSaw (220.0, 48000);

    for (int carrier = 0; carrier <= (int) Vocoder::Carrier::track; ++carrier)
    {
        CAPTURE (carrier);
        auto values = getDefaults();
        values[Vocoder::carrier] = (float) carrier;
        const auto out = play (values, silence, &saw);
        CHECK (out.getMagnitude (0, 48000) < 1.0e-5f);
    }

    // Track, with a voice but no sidechain: nothing.
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::track);
    CHECK (play (values, makeNoise (48000)).getMagnitude (0, 48000) < 1.0e-5f);
}

TEST_CASE ("The vocoder plays the track that feeds its sidechain, at that track's pitch")
{
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::track);
    values[Vocoder::unvoiced] = 0.0f; // the track alone
    const auto saw = makeSaw (220.0, 96000);
    const auto out = play (values, makeNoise (96000, 0.3f), &saw);

    // The saw's harmonics, and nothing of the buzz's C3.
    const auto harmonics = amplitudeAt (out, 440.0) + amplitudeAt (out, 880.0);
    const auto buzz = amplitudeAt (out, 4.0 * c3) + amplitudeAt (out, 7.0 * c3);
    CHECK (juce::Decibels::gainToDecibels (harmonics / std::max (buzz, 1.0e-9)) > 20.0);
}

TEST_CASE ("The vocoder's Unvoiced lets an \"s\" through on a dull carrier, and leaves a vowel alone")
{
    // A low sine as the carrier: it has nothing up where an "s" is.
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::track);
    const auto dull = makeSine (110.0, 48000);
    const auto ess = filtered (filtered (makeNoise (48000, 0.3f), phazite::devices::dsp::FilterShape::highPass, 5000.0, 0.7),
                               phazite::devices::dsp::FilterShape::highPass, 5000.0, 0.7);
    const auto vowel = makeSaw (180.0, 48000, 0.3f);

    const auto level = [&values, &dull] (const std::vector<float>& voice, float unvoiced)
    {
        values[Vocoder::unvoiced] = unvoiced;
        const auto out = play (values, voice, &dull);
        return rmsDecibels (out, 0, 24000, 48000);
    };

    CHECK (level (ess, 1.0f) > level (ess, 0.0f) + 6.0);
    CHECK (std::abs (level (vowel, 1.0f) - level (vowel, 0.0f)) < 1.0);
}

TEST_CASE ("The vocoder is about as loud as the voice, with any carrier")
{
    const auto voice = makePinkNoise (96000, -18.0f);

    for (int carrier = 0; carrier <= (int) Vocoder::Carrier::voice; ++carrier)
    {
        CAPTURE (carrier);
        auto values = getDefaults();
        values[Vocoder::carrier] = (float) carrier;
        const auto out = play (values, voice);
        CHECK (std::abs (rmsDecibels (out, 0, 48000, 96000) + 18.0) < 3.0);
    }

    // A quiet track as the carrier is evened out too, and so is a lone tone, which no band raises around it.
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::track);
    const auto quietSaw = makeSaw (110.0, 96000, 0.02f);
    CHECK (std::abs (rmsDecibels (play (values, voice, &quietSaw), 0, 48000, 96000) + 18.0) < 4.0);
    const auto tone = makeSine (1000.0, 96000);
    CHECK (rmsDecibels (play (values, voice, &tone), 0, 48000, 96000) < -18.0);

    // And a pulse wave as thin as a synth's gets: each of its cycles is a peak far over its average, and none of them the
    // carrier coming in, which would play it 3 to 9 dB quieter.
    for (const auto& [hertz, share] :
         std::initializer_list<std::pair<double, double>> { { 110.0, 0.05 }, { 55.0, 0.08 }, { 32.7, 0.05 }, { 32.7, 0.0 } })
    {
        CAPTURE (hertz);
        CAPTURE (share);
        const auto pulse = makePulse (hertz, share, 96000);
        const auto level = rmsDecibels (play (values, voice, &pulse), 0, 48000, 96000);
        CAPTURE (level);
        CHECK (std::abs (level + 18.0) < 3.0);
    }
}

TEST_CASE ("The vocoder's carrier comes in no louder than it goes on: as it starts, and after a rest")
{
    // A voice that speaks all along, and a chord as the track's sound: from the start, from a second on, and with a quarter of a
    // second's rest before that. A carrier evened out as if its first milliseconds were as quiet as the rest before them came in
    // by up to 24 dB over what followed (2027-01-02).
    const auto voice = makePinkNoise (96000, -18.0f);
    const auto chord = makeChord (96000);
    auto late = chord, rested = chord;
    std::fill (late.begin(), late.begin() + 48000, 0.0f);
    std::fill (rested.begin() + 36000, rested.begin() + 48000, 0.0f);

    struct Case
    {
        std::string name;
        Vocoder::Carrier carrier;
        const std::vector<float>* key;
        int start;
    };

    for (const auto& [name, carrier, key, start] :
         { Case { "the buzz", Vocoder::Carrier::buzz, nullptr, 0 }, Case { "the noise", Vocoder::Carrier::noise, nullptr, 0 },
           Case { "a track from the start", Vocoder::Carrier::track, &chord, 0 },
           Case { "a track from a second on", Vocoder::Carrier::track, &late, 48000 },
           Case { "a track after a rest", Vocoder::Carrier::track, &rested, 48000 } })
    {
        CAPTURE (name);
        auto values = getDefaults();
        setCarrier (values, carrier);
        const auto out = play (values, voice, key);

        // In decibels of what it plays once it goes on: its first 5 ms, its loudest peak of 20 ms, and from there to 60 ms.
        const auto goesOn = rmsDecibels (out, 0, 72000, 96000);
        CHECK (rmsDecibels (out, 0, start, start + 240) < goesOn + 3.0);
        CHECK (juce::Decibels::gainToDecibels (out.getMagnitude (0, start, 960) / out.getMagnitude (0, 72000, 24000)) < 6.0f);
        CHECK (std::abs (rmsDecibels (out, 0, start + 960, start + 2880) - goesOn) < 3.0);
    }
}

TEST_CASE ("The vocoder plays a voice that carries itself as it came, as loud in each octave, and its room no louder after it")
{
    // A buzz, as a voice's vowels are: a train of pulses, of which a quick follower reads the peaks and a slow one the average.
    const auto voice = makeSaw (110.0, 96000, 0.25f);
    const auto spoken = toBothSides (voice);

    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::voice);

    for (const auto& [attack, release] : std::initializer_list<std::pair<float, float>> { { 1.0f, 20.0f },
                                                                                          { 2.0f, 20.0f },
                                                                                          { 10.0f, 20.0f },
                                                                                          { 2.0f, 5.0f },
                                                                                          { 2.0f, 100.0f },
                                                                                          { 2.0f, 500.0f } })
    {
        CAPTURE (attack);
        CAPTURE (release);
        values[Vocoder::attack] = attack;
        values[Vocoder::release] = release;
        const auto out = play (values, voice);

        for (const auto hertz : { 250.0, 500.0, 1000.0, 2000.0, 4000.0 })
        {
            const auto change = levelNear (out, hertz) - levelNear (spoken, hertz);
            CAPTURE (hertz);
            CAPTURE (change);
            CHECK (std::abs (change) < 2.0);
        }

        // A word of it in a room, whose noise sounds on: from a tenth of a second after the word.
        for (const auto noise : { -50.0f, -75.0f })
        {
            auto word = makePinkNoise (48000, noise);

            for (size_t i = 0; i < 24000; ++i)
                word[i] += voice[i];

            const auto room = rmsDecibels (play (values, word), 0, 28800, 48000) - rmsDecibels (toBothSides (word), 0, 28800, 48000);
            CAPTURE (noise);
            CAPTURE (room);
            CHECK (std::abs (room) < 3.0);
        }
    }

    // And 20 dB softer after a second of it: its first half second has lost nothing, its highs neither.
    auto softer = voice;

    for (size_t i = 48000; i < softer.size(); ++i)
        softer[i] *= 0.1f;

    values = getDefaults();
    setCarrier (values, Vocoder::Carrier::voice);
    const auto getSoftHalf = [] (const juce::AudioBuffer<float>& sound)
    {
        juce::AudioBuffer<float> half (2, 24000);

        for (int channel = 0; channel < 2; ++channel)
            half.copyFrom (channel, 0, sound, channel, 50400, 24000);

        return half;
    };
    const auto wentIn = getSoftHalf (toBothSides (softer)), cameOut = getSoftHalf (play (values, softer));

    for (const auto hertz : { 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0 })
    {
        const auto change = levelNear (cameOut, hertz) - levelNear (wentIn, hertz);
        CAPTURE (hertz);
        CAPTURE (change);
        CHECK (std::abs (change) < 2.0);
    }
}

TEST_CASE ("The vocoder plays a voice that carries itself as loud right after a leap")
{
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::voice);
    values[Vocoder::bands] = 5.0f; // 40
    values[Vocoder::bandWidth] = 0.7f;

    // An octave up, with a Release that holds the note before: its level from 60 ms after the leap.
    for (const auto release : { 15.0f, 100.0f, 200.0f })
    {
        for (const auto moved : { -5.0f, 5.0f })
        {
            for (const auto from : { 110.0, 220.0 })
            {
                CAPTURE (release);
                CAPTURE (moved);
                CAPTURE (from);
                values[Vocoder::release] = release;
                values[Vocoder::formant] = moved;
                auto voice = makeVowel (from, 24000);
                const auto higher = makeVowel (2.0 * from, 24000);
                voice.insert (voice.end(), higher.begin(), higher.end());
                const auto after = rmsDecibels (play (values, voice), 0, 26880, 31680) - rmsDecibels (toBothSides (voice), 0, 26880, 31680);
                CAPTURE (after);
                CHECK (std::abs (after) < 3.0);
            }
        }
    }
}

TEST_CASE ("The vocoder's carriers take over from each other without a crack, and as loud as they go on")
{
    // To a voice that carries itself, ten times, from the buzz and from a track that plays nothing: the peak of the first 20 ms,
    // in which the one fades out and the other in, beside the loudest of the 50 ms after them. At the defaults, as Formant Down
    // and Up set the vocoder, and as loading one of them does, which changes the number of bands at once with the carrier.
    struct Case
    {
        std::string name;
        float bandsBefore, bands, formant, release;
    };

    const auto vowel = makeVowel (130.0, 10 * 9600), noise = makePinkNoise (10 * 9600, -18.0f);

    for (const auto& [name, bandsBefore, bands, formant, release] :
         { Case { "the defaults", 2.0f, 2.0f, 0.0f, 20.0f }, Case { "Formant Up", 5.0f, 5.0f, 5.0f, 15.0f },
           Case { "Formant Down", 5.0f, 5.0f, -5.0f, 15.0f }, Case { "a long Release", 5.0f, 5.0f, 5.0f, 200.0f },
           Case { "Formant Up, loaded", 2.0f, 5.0f, 5.0f, 15.0f } })
    {
        for (const auto before : { Vocoder::Carrier::buzz, Vocoder::Carrier::track })
        {
            for (const auto* voice : { &vowel, &noise })
            {
                CAPTURE (name);
                CAPTURE ((int) before);
                CAPTURE ((voice == &vowel));
                auto values = getDefaults();
                values[Vocoder::bandWidth] = 0.7f;
                values[Vocoder::release] = release;
                Vocoder vocoder;
                vocoder.prepare (rate, blockSize);
                const auto out = play (vocoder, values, *voice, nullptr,
                                       [&] (int block)
                                       {
                                           const auto isVoice = block % 20 >= 10;
                                           setCarrier (values, isVoice ? Vocoder::Carrier::voice : before);
                                           values[Vocoder::bands] = isVoice ? bands : bandsBefore;
                                           values[Vocoder::formant] = isVoice ? formant : 0.0f;
                                       });
                auto first = 0.0f, later = 0.0f;

                for (int back = 4800; back < out.getNumSamples(); back += 9600)
                {
                    first = std::max (first, out.getMagnitude (0, back, 960));
                    later = std::max (later, out.getMagnitude (0, back + 960, 2400));
                }

                CAPTURE (first);
                CAPTURE (later);
                MESSAGE (name << ", from " << (int) before << ", " << std::string (voice == &vowel ? "a vowel" : "noise") << ": "
                              << first / later);
                CHECK (first < 1.5f * later);
            }
        }
    }

    // To a soft track, from the buzz, which is louder: as loud at once as a second later.
    const auto voice = makePinkNoise (192000, -18.0f);
    const auto chord = makeChord (192000, 0.04f);
    auto values = getDefaults();
    Vocoder vocoder;
    vocoder.prepare (rate, blockSize);
    const auto out = play (vocoder, values, voice, &chord,
                           [&values] (int block) { setCarrier (values, block < 100 ? Vocoder::Carrier::buzz : Vocoder::Carrier::track); });
    const auto goesOn = rmsDecibels (out, 0, 144000, 192000), atOnce = rmsDecibels (out, 0, 48960, 52800);
    CAPTURE (goesOn);
    CAPTURE (atOnce);
    CHECK (std::abs (atOnce - goesOn) < 3.0);
}

TEST_CASE ("The vocoder changes its carrier in the song at the same place however the samples are cut into blocks")
{
    // From the buzz to the voice, as Formant Up sets it, in the middle of a step of its control grid: in blocks of 512 and of 333.
    const auto voice = makeVowel (130.0, 24000);

    for (const auto change : { 3003, 3008, 5001 })
    {
        CAPTURE (change);
        const auto playIn = [&] (int length)
        {
            auto values = getDefaults();
            values[Vocoder::bands] = 5.0f;
            values[Vocoder::bandWidth] = 0.7f;
            values[Vocoder::formant] = 5.0f;
            values[Vocoder::release] = 15.0f;
            Vocoder vocoder;
            vocoder.prepare (rate, 512);
            auto out = toBothSides (voice);

            for (int start = 0; start < out.getNumSamples();)
            {
                setCarrier (values, start < change ? Vocoder::Carrier::buzz : Vocoder::Carrier::voice);
                const auto end = std::min (start + length, start < change ? change : out.getNumSamples());
                float* channels[] = { out.getWritePointer (0, start), out.getWritePointer (1, start) };
                devices::ProcessContext block;
                block.channels = channels;
                block.numChannels = 2;
                block.numSamples = end - start;
                block.parameters = values;
                block.isPlaying = true;
                block.songSample = start;
                vocoder.process (block);
                start = end;
            }

            return out;
        };

        const auto first = playIn (512), second = playIn (333);

        for (int channel = 0; channel < 2; ++channel)
            CHECK (std::memcmp (first.getReadPointer (channel), second.getReadPointer (channel), sizeof (float) * 24000) == 0);
    }
}

TEST_CASE ("The vocoder's next word is all in a carrier or a number of bands chosen while the voice rested")
{
    // Two words with a rest between them, and a change in the rest, or with the second word's first block, as a vocoder gets it
    // that its runner lets sleep through the rest: the second word is as loud from its first milliseconds.
    auto words = makeVowel (130.0, 24000);
    words.resize (48000);
    const auto word = makeVowel (130.0, 24000);
    words.insert (words.end(), word.begin(), word.end());

    for (const auto& [parameter, to] :
         std::initializer_list<std::pair<Vocoder::Parameter, float>> { { Vocoder::carrier, (float) Vocoder::Carrier::voice },
                                                                       { Vocoder::carrier, (float) Vocoder::Carrier::noise },
                                                                       { Vocoder::bands, 5.0f } })
    {
        CAPTURE ((int) parameter);
        CAPTURE (to);
        const auto playWithChangeAt = [&, index = (size_t) parameter, after = to] (int change)
        {
            auto values = getDefaults();
            Vocoder vocoder;
            vocoder.prepare (rate, blockSize);
            return play (vocoder, values, words, nullptr,
                         [&] (int block)
                         {
                             if (block == change)
                                 values[index] = after;
                         });
        };
        const auto inTheRest = playWithChangeAt (80), onTheWord = playWithChangeAt (100);

        for (const auto from : { 48000, 48480, 48960 })
        {
            CAPTURE (from);
            CHECK (std::abs (rmsDecibels (onTheWord, 0, from, from + 480) - rmsDecibels (inTheRest, 0, from, from + 480))
                   < 2.0); // another stretch of noise: 1.4
        }
    }
}

TEST_CASE ("The vocoder moves the formants of a voice that carries itself, and leaves its pitch and its level")
{
    // An "a", sung from a low A to one three octaves up.
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::voice);
    values[Vocoder::bands] = 5.0f; // 40
    values[Vocoder::bandWidth] = 0.7f;
    values[Vocoder::attack] = 1.0f;

    for (const auto pitch : { 110.0, 220.0, 262.0, 330.0, 392.0, 523.0, 660.0, 880.0 })
    {
        CAPTURE (pitch);
        const auto voice = makeVowel (pitch, 48000);
        const auto sung = toBothSides (voice);

        // How far a sound's harmonics lie from the vowel's shape moved by so many semitones (RMS, in decibels), its level
        // aside: those that the shape has within 45 dB of its loudest.
        const auto getDistance = [&] (const juce::AudioBuffer<float>& sound, double semitones)
        {
            const auto wantedAt = [&] (int harmonic) { return getVowelLevel (harmonic * pitch * std::exp2 (-semitones / 12.0)); };
            const auto first = (int) std::ceil (150.0 / pitch), last = (int) (6000.0 / pitch);
            auto loudest = -200.0;

            for (int harmonic = first; harmonic <= last; ++harmonic)
                loudest = std::max (loudest, wantedAt (harmonic));

            std::vector<double> off;

            for (int harmonic = first; harmonic <= last; ++harmonic)
                if (wantedAt (harmonic) > loudest - 45.0)
                    off.push_back (juce::Decibels::gainToDecibels (amplitudeAt (sound, harmonic * pitch), -200.0) - wantedAt (harmonic));

            std::sort (off.begin(), off.end());
            const auto middle = off[off.size() / 2];
            auto sum = 0.0;

            for (const auto each : off)
                sum += (each - middle) * (each - middle);

            return std::sqrt (sum / (double) off.size());
        };

        for (const auto moved : { -5.0, 5.0 })
        {
            CAPTURE (moved);
            values[Vocoder::formant] = (float) moved;
            const auto out = play (values, voice);
            const auto louder = rmsDecibels (out, 0, 24000, 48000) - rmsDecibels (sung, 0, 24000, 48000);
            CAPTURE (louder);
            CHECK (std::abs (louder) < 3.0);

            // Nearer the shape moved, where the voice has harmonics enough to show one: a high note's two or three don't.
            if (pitch <= 220.0)
            {
                const auto before = getDistance (sung, moved), after = getDistance (out, moved);
                CAPTURE (before);
                CHECK (before > 8.0);
                CHECK (after < 6.0);
            }

            // Next to nothing between two of its harmonics.
            const auto loudest = std::max (1.0, std::round (730.0 * std::exp2 (moved / 12.0) / pitch));
            CHECK (amplitudeAt (out, (loudest + 0.5) * pitch) < 0.05 * amplitudeAt (out, loudest * pitch));
        }
    }
}

TEST_CASE ("The vocoder's Stereo sends its bands left and right in turn, its mono sum as it was")
{
    auto values = getDefaults();
    const auto voice = makePinkNoise (48000, -18.0f);
    const auto narrow = play (values, voice);
    values[Vocoder::stereo] = 1.0f;
    const auto wide = play (values, voice);

    auto largest = 0.0f;

    for (int i = 0; i < 48000; ++i)
        largest = std::max (
            largest, std::abs ((wide.getSample (0, i) + wide.getSample (1, i)) - (narrow.getSample (0, i) + narrow.getSample (1, i))));

    CHECK (largest < 1.0e-4f);
    CHECK (std::abs (rmsDecibels (wide, 0, 24000, 48000) - rmsDecibels (wide, 1, 24000, 48000)) < 6.0);
    CHECK (rmsDecibels (narrow, 0, 0, 48000) == doctest::Approx (rmsDecibels (narrow, 1, 0, 48000)));
}

TEST_CASE ("The vocoder renders the same each time, and changes its bands or its carrier while it plays without a jump")
{
    auto values = getDefaults();
    setCarrier (values, Vocoder::Carrier::noise);
    const auto voice = makePinkNoise (48000, -12.0f);
    const auto first = play (values, voice), second = play (values, voice);

    for (int channel = 0; channel < 2; ++channel)
        CHECK (std::memcmp (first.getReadPointer (channel), second.getReadPointer (channel), sizeof (float) * 48000) == 0);

    // From 16 bands to 40, and from the noise to the buzz, a quarter of a second in: it fades out and in, and stays finite.
    for (const auto& [parameter, to, lastBand] :
         std::initializer_list<std::tuple<Vocoder::Parameter, float, int>> { { Vocoder::bands, 5.0f, 39 },
                                                                             { Vocoder::carrier, (float) Vocoder::Carrier::buzz, 15 } })
    {
        CAPTURE ((int) parameter);
        auto turned = values;
        Vocoder vocoder;
        vocoder.prepare (rate, blockSize);
        const auto changed = play (vocoder, turned, voice, nullptr,
                                   [&, index = (size_t) parameter, after = to] (int block)
                                   {
                                       if (block == 25)
                                           turned[index] = after;
                                   });

        for (int i = 0; i < 48000; ++i)
            REQUIRE (std::isfinite (changed.getSample (0, i)));

        CHECK (std::abs (changed.getSample (0, 12000 + (int) (0.01 * rate) - 1)) < 0.05f); // faded out as it changes
        CHECK (rmsDecibels (changed, 0, 36000, 48000) > -30.0);                            // and back
        CHECK (vocoder.getBandLevel (lastBand).get() > 0.0f);
    }
}

TEST_CASE ("The vocoder keeps its bands and its carrier when they change and change back before the fade is over, and takes a change "
           "that a reset cuts off")
{
    auto values = getDefaults();
    Vocoder vocoder;
    vocoder.prepare (rate, blockSize);
    const auto voice = makePinkNoise (48000, -12.0f);
    juce::AudioBuffer<float> buffer (2, 100);

    // Blocks of 100 samples: 16 bands and the buzz; 40, or a track that plays nothing, for one block (the fade, 480 samples,
    // still going); then as before. And at the end 40 bands, with a reset after the change's first block.
    for (int block = 0; block < 400; ++block)
    {
        values[Vocoder::bands] = block == 100 || block >= 380 ? 5.0f : 2.0f;
        setCarrier (values, block == 200 ? Vocoder::Carrier::track : Vocoder::Carrier::buzz);

        if (block == 380)
        {
            CHECK (vocoder.getBandLevel (15).get() > 0.0f);
            CHECK (vocoder.getBandLevel (16).get() == doctest::Approx (0.0f));
            CHECK (buffer.getRMSLevel (0, 0, 100) > 0.01f);
        }
        else if (block == 381)
        {
            vocoder.reset();
        }

        for (int channel = 0; channel < 2; ++channel)
            buffer.copyFrom (channel, 0, voice.data() + (block % 400) * 100, 100);

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext context;
        context.channels = channels;
        context.numChannels = 2;
        context.numSamples = 100;
        context.parameters = values;
        vocoder.process (context);
    }

    CHECK (vocoder.getBandLevel (39).get() > 0.0f);
}
