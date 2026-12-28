// SPDX-License-Identifier: AGPL-3.0-or-later
// The Pitch device as DSP (src/devices/pitch/), measured on sung vowels, chords and hits made here: its parameters; in Voice,
// a voice moved to where Pitch says, to a few cents, with its formants where they were, where Formant puts them, or gone with
// its pitch; every voice from a deep one to a whistle heard at its own octave, and noise left alone; in Bass the same for notes
// too low for Voice, each starting where it did; in Chords, each note of a chord moved, as loud as it was, a hit in its place,
// and what comes out of silence the same whatever rounding left there; in all three, the sound itself where nothing is moved,
// its latency, the same in blocks of any size and after a reset, Glide, Spread, Delay and what it says as it plays.
#include "DspProbe.h"
#include "TestHelpers.h"
#include "devices/pitch/Pitch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
namespace probe = phazite::test::probe;
using devices::Pitch;
using probe::Sound;

constexpr double rate = 48000.0;
constexpr double twoPi = 2.0 * std::numbers::pi;
constexpr int blockSize = 512;

using Values = std::initializer_list<std::pair<std::string_view, float>>;
constexpr float inVoice = 0.0f, inBass = 1.0f, inChords = 2.0f; // Mode's

// A sound through the device, less the device's latency: what came in lies under what came out.
Sound playThrough (const Sound& sound, Values values, double sampleRate = rate, int size = blockSize)
{
    probe::Device device (Pitch::info);

    for (const auto& [id, value] : values)
        device.set (id, value);

    device.prepare (sampleRate, size);
    const auto latency = device.getLatencySamples();
    const auto out = device.played (probe::join (sound, probe::makeSilence (latency)), size);
    return probe::getPart (out, latency, sound.getNumSamples());
}

// A vowel's formants, as frequencies and widths in hertz: the three that make it an ah, and those above them that every voice has.
struct Formant
{
    double hertz, width;
};

using Vowel = std::array<Formant, 8>;
constexpr Vowel ah { { { 700.0, 90.0 },
                       { 1220.0, 110.0 },
                       { 2600.0, 160.0 },
                       { 3500.0, 200.0 },
                       { 4500.0, 250.0 },
                       { 5500.0, 300.0 },
                       { 6500.0, 350.0 },
                       { 7500.0, 400.0 } } };

// How loud a vowel's formants, each moved by as much, let a frequency through.
double getOutline (const Vowel& vowel, double hertz, double moved = 1.0)
{
    auto level = 1.0;

    for (const auto& [centre, width] : vowel)
    {
        const auto f = hertz / moved;
        level *= centre * centre / std::abs (std::complex<double> { centre * centre - f * f, width * f });
    }

    return level;
}

// A vowel sung at a pitch, a function of the time in seconds: its harmonics up to 8 kHz, each falling as a voice's do and
// as loud as its formants let it through.
Sound sing (const std::function<double (double)>& getHertz, double seconds, double sampleRate = rate, const Vowel& vowel = ah)
{
    const auto numSamples = (int) (seconds * sampleRate);
    Sound sound (2, numSamples);
    auto turn = 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto hertz = getHertz (i / sampleRate);
        turn += hertz / sampleRate;
        auto sample = 0.0;

        for (int k = 1; k * hertz < 8000.0; ++k)
            sample += getOutline (vowel, k * hertz) / k * std::cos (twoPi * k * turn + 0.4 * k);

        const auto fade = std::min ({ 1.0, i / (0.02 * sampleRate), (numSamples - i) / (0.02 * sampleRate) });
        sound.setSample (0, i, (float) (0.05 * fade * sample));
        sound.setSample (1, i, (float) (0.05 * fade * sample));
    }

    return sound;
}

Sound sing (double hertz, double seconds, double sampleRate = rate)
{
    return sing ([hertz] (double) { return hertz; }, seconds, sampleRate);
}

// Tones held together, each from 0 to 1.
Sound hold (std::span<const double> hertz, double seconds, float level, double sampleRate = rate)
{
    Sound sound = probe::makeSilence ((int) (seconds * sampleRate));

    for (const auto tone : hertz)
        for (int channel = 0; channel < 2; ++channel)
            sound.addFrom (channel, 0, probe::makeSine (tone, sound.getNumSamples(), sampleRate, level), channel, 0, sound.getNumSamples());

    return sound;
}

double toRatio (double semitones)
{
    return std::exp2 (semitones / 12.0);
}

double inCents (double ratio)
{
    return 1200.0 * std::log2 (ratio);
}

// How loud a tone is in a stretch, by a window that hears next to nothing of its neighbours: a Hann window, whose reach is two
// turns of the stretch either side.
double getTone (const Sound& sound, double hertz, int from, int length, int channel = 0)
{
    const auto* samples = sound.getReadPointer (channel, from);
    const auto toneStep = std::polar (1.0, -twoPi * hertz / rate), windowStep = std::polar (1.0, twoPi / length);
    std::complex<double> tone { 1.0 }, window { 1.0 }, sum;

    for (int i = 0; i < length; ++i)
    {
        sum += (1.0 - window.real()) * (double) samples[i] * tone;
        tone *= toneStep;
        window *= windowStep;
    }

    return 2.0 * std::abs (sum) / length;
}

// How loud the harmonics of a pitch are together, in a stretch.
double getHarmonicsLevel (const Sound& sound, double hertz, double highest, int from, int length, int channel = 0)
{
    auto power = 0.0;

    for (int k = 1; k * hertz < highest; ++k)
        power += std::pow (getTone (sound, k * hertz, from, length, channel), 2.0);

    return std::sqrt (power);
}

// The pitch, up to 70 cents from one expected, whose harmonics are the loudest in a stretch: to 10 cents, then to 1.
double findPitch (const Sound& sound, double expected, int from, int length, int channel = 0)
{
    auto best = 0.0;

    for (const auto step : { 10.0, 1.0 })
    {
        const auto middle = best;
        auto loudest = 0.0;

        for (auto cents = middle - (step > 1.0 ? 60.0 : 10.0); cents <= middle + (step > 1.0 ? 60.0 : 10.0); cents += step)
            if (const auto level = getHarmonicsLevel (sound, expected * std::exp2 (cents / 1200.0), 2500.0, from, length, channel);
                level > loudest)
            {
                loudest = level;
                best = cents;
            }
    }

    return expected * std::exp2 (best / 1200.0);
}

// How far a voice's harmonics are from the levels that a vowel, its formants moved by as much, gives them at its pitch: the
// mean of the differences in decibels up to 3.5 kHz, their level as a whole left out.
double getDistanceFromVowel (const Sound& sound, double hertz, double formantsMoved, int from, int length)
{
    std::vector<double> differences;

    for (int k = 1; k * hertz < 3500.0; ++k)
        differences.push_back (probe::inDecibels (getTone (sound, k * hertz, from, length))
                               - probe::inDecibels (getOutline (ah, k * hertz, formantsMoved) / k));

    auto sorted = differences;
    std::sort (sorted.begin(), sorted.end());
    const auto middle = sorted[sorted.size() / 2];
    auto sum = 0.0;

    for (const auto difference : differences)
        sum += std::abs (difference - middle);

    return sum / (double) differences.size();
}

int toSamples (double seconds)
{
    return (int) (seconds * rate);
}
} // namespace

TEST_CASE ("Pitch describes itself: a voice effect, its Mode for one voice at first, and nothing moved")
{
    CHECK (devices::isValid (Pitch::info));
    CHECK (Pitch::info.family == devices::DeviceFamily::voice);
    CHECK (Pitch::info.parameters.size() == (size_t) Pitch::numParameters);
    CHECK (devices::findParameter (Pitch::info, "mode") == Pitch::mode);
    CHECK (devices::getChoiceName (Pitch::info.parameters[Pitch::mode], 0) == "Voice");
    CHECK (devices::getChoiceName (Pitch::info.parameters[Pitch::mode], 1) == "Bass");
    CHECK (devices::getChoiceName (Pitch::info.parameters[Pitch::mode], 2) == "Chords");
    CHECK (Pitch::info.parameters[Pitch::keepFormants].defaultValue == 1.0f);

    for (const auto place : { Pitch::pitch, Pitch::fine, Pitch::formant, Pitch::glide, Pitch::spread, Pitch::delay })
        CHECK (Pitch::info.parameters[place].defaultValue == 0.0f);
}

TEST_CASE ("Pitch with nothing moved passes the sound itself, later by the latency it reports for its Mode")
{
    for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
        for (const auto& [mode, seconds] : { std::pair { inVoice, 0.034 }, std::pair { inBass, 0.085 }, std::pair { inChords, 0.067 } })
        {
            CAPTURE (sampleRate);
            CAPTURE (mode);
            const auto sound = probe::join (sing (150.0, 0.5, sampleRate), probe::makeNoise ((int) (0.3 * sampleRate), 3));
            CHECK (probe::getLargestDifference (playThrough (sound, { { "mode", mode } }, sampleRate), sound) < 1.0e-6);

            probe::Device device (Pitch::info);
            device.set ("mode", mode);
            device.prepare (sampleRate, blockSize);
            CHECK (device.getProcessor().getLatencySamplesFor (device.values) == device.getLatencySamples());
            CHECK (device.getLatencySamples() / sampleRate == doctest::Approx (seconds).epsilon (0.05));
        }
}

TEST_CASE ("Pitch plays in the Mode set by hand before it was prepared, whatever automation makes of it since")
{
    probe::Device device (Pitch::info);
    device.prepare (rate, blockSize);
    const auto latency = device.getLatencySamples();
    device.set ("mode", inChords);
    const auto sound = sing (150.0, 0.5);
    const auto out = device.played (sound, blockSize);
    CHECK (device.getLatencySamples() == latency);
    CHECK (probe::getLargestDifference (probe::getPart (out, latency, sound.getNumSamples() - latency), sound) < 1.0e-6);
    CHECK (device.getProcessor().getLatencySamplesFor (device.values) > latency); // which has the player make it anew
}

TEST_CASE ("Pitch moves a sung voice to where it says, to a cent, as loud as it was, with its formants where they were")
{
    const auto from = toSamples (0.3), length = toSamples (0.5);

    for (const auto hertz : { 65.4, 98.0, 220.0, 440.0 })
    {
        const auto voice = sing (hertz, 1.0);

        for (const auto semitones : { -12.0f, -5.0f, 3.0f, 7.0f, 12.0f })
        {
            CAPTURE (hertz);
            CAPTURE (semitones);
            const auto wanted = hertz * toRatio (semitones);
            const auto out = playThrough (voice, { { "pitch", semitones } });
            CHECK (std::abs (inCents (findPitch (out, wanted, from, length) / wanted)) <= 1.0);

            // A high voice's harmonics stand too far apart to say where every formant is.
            CHECK (getDistanceFromVowel (out, wanted, 1.0, from, length) < (hertz < 300.0 ? 1.5 : 3.5));

            // An octave up, only every second harmonic is left, whichever the formants had made loud.
            const auto louder = probe::inDecibels (probe::getRms (out, 0, from, length) / probe::getRms (voice, 0, from, length));
            CHECK (louder < 1.5);
            CHECK (louder > (semitones < 12.0f ? -1.5 : -5.0));
        }
    }
}

TEST_CASE ("Pitch follows a voice at its own octave from its first periods on, wherever in the sound it starts")
{
    // As a voice starts, twice its period fits at first as well as its period does: what of it lies before it is silence.
    for (const auto hertz : { 208.0, 330.0, 440.0, 466.0, 494.0, 660.0 })
        for (const auto silence : { 0.0, 0.007, 0.05, 0.3 })
        {
            CAPTURE (hertz);
            CAPTURE (silence);
            const auto start = toSamples (silence);
            const auto voice = probe::join (probe::makeSilence (start), sing (hertz, 0.6));
            const auto wanted = hertz * toRatio (-5.0);
            const auto out = playThrough (voice, { { "pitch", -5.0f } });

            // Nothing of a note an octave under it, neither at its start nor later.
            for (const auto& [from, length] : { std::pair { 0.015, 0.06 }, std::pair { 0.2, 0.3 } })
            {
                CAPTURE (from);
                const auto at = start + toSamples (from), numSamples = toSamples (length);
                const auto note = getHarmonicsLevel (out, wanted, 3000.0, at, numSamples);
                CHECK (probe::inDecibels (getTone (out, 1.5 * wanted, at, numSamples) / note) < -20.0);
                CHECK (probe::inDecibels (getTone (out, 2.5 * wanted, at, numSamples) / note) < -20.0);
            }
        }
}

TEST_CASE ("Pitch moves a voice's formants where Formant says, and with its pitch where Keep Formants is off")
{
    const auto voice = sing (150.0, 1.0);
    const auto from = toSamples (0.3), length = toSamples (0.5);

    for (const auto& [mode, nearest] : { std::pair { inVoice, 1.0 }, std::pair { inBass, 1.0 }, std::pair { inChords, 2.5 } })
        for (const auto semitones : { -7.0f, 5.0f })
        {
            CAPTURE (mode);
            CAPTURE (semitones);
            const auto moved = toRatio (semitones);
            const auto formants = playThrough (voice, { { "mode", mode }, { "formant", semitones } });
            CHECK (std::abs (inCents (findPitch (formants, 150.0, from, length) / 150.0)) <= 1.0);
            CHECK (getDistanceFromVowel (formants, 150.0, moved, from, length) < nearest);
            CHECK (getDistanceFromVowel (formants, 150.0, 1.0, from, length) > 5.0);

            // As a tape played slower or faster: the vowel exactly, at another size.
            const auto both = playThrough (voice, { { "mode", mode }, { "pitch", semitones }, { "keepFormants", 0.0f } });
            CHECK (getDistanceFromVowel (both, 150.0 * moved, moved, from, length) < 0.1);
        }
}

TEST_CASE ("Pitch in Bass moves a bass's notes, which are too low for Voice, to where it says, and starts each where it started")
{
    // The lowest of a bass of four strings, of one of five, and of a deep 808, each struck and let ring: its harmonics, the
    // higher the quieter and the sooner gone.
    const auto pluck = [] (double hertz)
    {
        const auto at = toSamples (0.3);
        auto sound = probe::makeSilence (toSamples (1.6));

        for (int k = 1; k <= 12; ++k)
            for (int i = at; i < sound.getNumSamples(); ++i)
            {
                const auto seconds = (i - at) / rate;
                const auto level = 0.3 / k * std::exp (-seconds * (0.8 + 0.7 * k)) * std::min (1.0, seconds / 0.002);

                for (int channel = 0; channel < 2; ++channel)
                    sound.addSample (channel, i, (float) (level * std::sin (twoPi * k * hertz * seconds)));
            }

        return sound;
    };

    const auto from = toSamples (0.55), length = toSamples (0.7);

    for (const auto hertz : { 41.2, 30.87, 27.5 })
    {
        const auto note = pluck (hertz);

        for (const auto semitones : { -5.0f, 7.0f, 12.0f })
        {
            CAPTURE (hertz);
            CAPTURE (semitones);
            const auto wanted = hertz * toRatio (semitones);
            const auto out = playThrough (note, { { "mode", inBass }, { "pitch", semitones }, { "keepFormants", 0.0f } });
            CHECK (std::abs (inCents (findPitch (out, wanted, from, length) / wanted)) <= 3.0);
            CHECK (std::abs (probe::inDecibels (probe::getRms (out, 0, from, length) / probe::getRms (note, 0, from, length))) < 2.0);

            // Nothing of it before its start, and as loud as it is from its first period on.
            const auto at = toSamples (0.3), period = (int) (rate / hertz);
            CHECK (probe::getPeak (out, 0, at - toSamples (0.004)) < 0.03 * probe::getPeak (note));
            CHECK (probe::getPeak (out, at - toSamples (0.004), period) > 0.6 * probe::getPeak (note, at, period));
        }
    }

    // Voice, which hears no pitch that low, leaves the first as it is.
    const auto note = pluck (41.2);
    CHECK (probe::getLargestDifference (playThrough (note, { { "pitch", 7.0f } }), note) < 0.01);
}

TEST_CASE ("Pitch hears a voice at its own octave, from a deep one to a whistle, a bass in Bass, and a glide from one to the other")
{
    const auto check = [] (float mode, std::initializer_list<double> voices)
    {
        for (const auto hertz : voices)
        {
            CAPTURE (mode);
            CAPTURE (hertz);
            probe::Device device (Pitch::info);
            device.set ("mode", mode);
            device.prepare (rate, blockSize);
            device.played (sing (hertz, 0.7), blockSize);
            const auto& pitch = dynamic_cast<const Pitch&> (device.getProcessor());
            CHECK (pitch.getTone (0).hertz == doctest::Approx (hertz).epsilon (0.01));
            CHECK (pitch.getTone (1).hertz == 0.0f);
        }
    };

    check (inVoice, { 65.0, 82.0, 110.0, 147.0, 196.0, 262.0, 349.0, 466.0, 622.0, 831.0, 1109.0, 1397.0 });
    check (inBass, { 26.0, 31.0, 41.0, 55.0, 73.0, 98.0, 131.0, 175.0, 233.0, 311.0, 415.0, 554.0 });

    // Four octaves in two seconds, an octave down: what comes out is where it should be all the way.
    const auto getHertz = [] (double seconds) { return 80.0 * std::exp2 (2.0 * seconds); };
    const auto out = playThrough (sing (getHertz, 2.0), { { "pitch", -12.0f } });

    for (const auto at : { 0.3, 0.6, 0.9, 1.2, 1.5, 1.8 })
    {
        CAPTURE (at);
        const auto length = toSamples (0.03);
        CHECK (std::abs (inCents (findPitch (out, 0.5 * getHertz (at), toSamples (at) - length / 2, length) / (0.5 * getHertz (at))))
               <= 30.0);
    }
}

TEST_CASE ("Pitch leaves a voice's consonants, which have no pitch, as they are: noise as loud, and no note heard in it")
{
    const auto noise = probe::makeNoise (toSamples (1.0), 7, 0.3f);

    for (const auto mode : { inVoice, inBass })
        for (const auto semitones : { -7.0f, 7.0f })
        {
            CAPTURE (mode);
            CAPTURE (semitones);
            probe::Device device (Pitch::info);
            device.set ("mode", mode);
            device.set ("pitch", semitones);
            device.prepare (rate, blockSize);
            const auto out = device.played (noise, blockSize);
            const auto from = toSamples (0.2), length = toSamples (0.7);
            CHECK (std::abs (probe::inDecibels (probe::getRms (out, 0, from, length) / probe::getRms (noise, 0, from, length))) < 0.5);
            CHECK (dynamic_cast<const Pitch&> (device.getProcessor()).getTone (0).hertz == 0.0f);
        }
}

TEST_CASE ("Pitch in Chords moves each note of a chord, as loud as it was, and leaves none where it was")
{
    constexpr double chord[] = { 220.0, 277.18, 329.63, 440.0 };
    const auto sound = hold (chord, 1.5, 0.1f);
    const auto from = toSamples (0.4), length = toSamples (0.8);

    for (const auto semitones : { -12.0f, -3.0f, 2.0f, 7.0f })
    {
        CAPTURE (semitones);
        const auto out = playThrough (sound, { { "mode", inChords }, { "pitch", semitones }, { "keepFormants", 0.0f } });

        for (const auto tone : chord)
        {
            CAPTURE (tone);
            const auto moved = tone * toRatio (semitones);
            CHECK (std::abs (probe::inDecibels (getTone (out, moved, from, length) / 0.1)) < 0.5);

            if (std::none_of (std::begin (chord), std::end (chord),
                              [&] (double other) { return std::abs (other * toRatio (semitones) - tone) < 3.0; }))
                CHECK (probe::inDecibels (getTone (out, tone, from, length) / 0.1) < -40.0);
        }
    }
}

TEST_CASE ("Pitch in Chords keeps a hit in its place: nothing of it before it, and its strike as sharp as it was")
{
    // A drum: three rings that start at once, a tenth of a second long.
    const auto hitAt = toSamples (0.5);
    auto sound = probe::makeSilence (toSamples (1.2));

    for (int i = hitAt; i < sound.getNumSamples(); ++i)
        for (const auto hertz : { 180.0, 331.0, 2900.0 })
            for (int channel = 0; channel < 2; ++channel)
                sound.addSample (channel, i,
                                 (float) (0.25 * std::exp (-(i - hitAt) / (0.05 * rate)) * std::cos (twoPi * hertz * (i - hitAt) / rate)));

    for (const auto semitones : { -7.0f, 5.0f })
    {
        CAPTURE (semitones);
        const auto out = playThrough (sound, { { "mode", inChords }, { "pitch", semitones } });
        const auto strike = probe::getPeak (out, hitAt - toSamples (0.003), toSamples (0.008));
        CHECK (strike > 0.7 * probe::getPeak (sound));
        CHECK (probe::getPeak (out, 0, hitAt - toSamples (0.003)) < 0.03 * strike);
        CHECK (probe::getPeak (out) <= 1.3 * strike);
    }
}

TEST_CASE ("Pitch in Chords makes the same of what comes out of silence whatever trace of noise lies in it")
{
    // Bursts of noise, as a hi-hat's, and a chord that swells in, over a low tone. Between them the highs hold only what rounding
    // leaves there, which is another with each compiler: a trace 140 dB down stands for it.
    const auto add = [] (Sound& sound, const Sound& part, double seconds)
    {
        for (int channel = 0; channel < 2; ++channel)
            sound.addFrom (channel, toSamples (seconds), part, channel, 0, part.getNumSamples());
    };

    auto sound = probe::makeSine (50.0, toSamples (1.5), rate, 0.4f);
    auto burst = probe::makeNoise (toSamples (0.08), 5, 0.2f);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < burst.getNumSamples(); ++i)
            burst.setSample (channel, i, burst.getSample (channel, i) * (float) std::exp (-i / (0.02 * rate)));

    for (const auto seconds : { 0.25, 0.75, 1.25 })
        add (sound, burst, seconds);

    for (const auto root : { 440.0, 554.4, 659.3 })
        for (int k = 1; k < 20; ++k)
        {
            const double partial[] = { k * root };
            auto part = hold (partial, 0.2, 0.05f / (float) k);
            part.applyGainRamp (0, toSamples (0.02), 0.0f, 1.0f);
            part.applyGainRamp (toSamples (0.18), toSamples (0.02), 1.0f, 0.0f);
            add (sound, part, 0.5);
        }

    auto traced = sound;
    add (traced, probe::makeNoise (sound.getNumSamples(), 7, 1.0e-7f), 0.0);

    for (const auto semitones : { -12.0f, -5.0f, 4.0f, 7.0f })
    {
        CAPTURE (semitones);
        const Values values = { { "mode", inChords }, { "pitch", semitones } };
        CHECK (probe::inDecibels (probe::getLargestDifference (playThrough (sound, values), playThrough (traced, values))) < -50.0);
    }
}

TEST_CASE ("Pitch stays about as loud as what came in however far its formants go, in every mode")
{
    const auto voice = sing (120.0, 1.0);
    const auto from = toSamples (0.3), length = toSamples (0.5);
    const auto before = probe::getRms (voice, 0, from, length);

    for (const auto mode : { inVoice, inBass, inChords })
        for (const auto& [semitones, formants] :
             { std::pair { -24.0f, 12.0f }, std::pair { 24.0f, -12.0f }, std::pair { 0.0f, 12.0f }, std::pair { 0.0f, -12.0f } })
        {
            CAPTURE (mode);
            CAPTURE (semitones);
            CAPTURE (formants);
            const auto out = playThrough (voice, { { "mode", mode }, { "pitch", semitones }, { "formant", formants } });
            CHECK (probe::inDecibels (probe::getRms (out, 0, from, length) / before) < 4.0);
            CHECK (probe::inDecibels (probe::getRms (out, 0, from, length) / before) > -12.0);
        }
}

TEST_CASE ("Pitch plays the same in blocks of any size, after a reset and prepared again, moved in every way at once")
{
    const auto voice = sing ([] (double seconds) { return 180.0 * std::exp2 (0.3 * std::sin (5.0 * seconds)); }, 0.8);

    for (const auto mode : { inVoice, inBass, inChords })
    {
        CAPTURE (mode);
        const Values values { { "mode", mode },    { "pitch", 5.0f },   { "fine", -20.0f },
                              { "formant", 3.0f }, { "spread", 12.0f }, { "delay", 23.0f } };
        const auto whole = playThrough (voice, values);

        for (const auto size : { 1, 37, 480, 4096 })
            CHECK (probe::getLargestDifference (playThrough (voice, values, rate, size), whole) == 0.0);

        probe::Device device (Pitch::info);

        for (const auto& [id, value] : values)
            device.set (id, value);

        device.prepare (96000.0, blockSize);
        device.played (probe::makeNoise (30000, 4), blockSize);
        device.prepare (rate, blockSize);
        const auto first = device.played (voice, blockSize);
        device.reset();
        CHECK (probe::getLargestDifference (device.played (voice, blockSize), first) == 0.0);
        CHECK (probe::getLargestDifference (probe::getPart (first, device.getLatencySamples(), 20000), whole) == 0.0);

        // And a chord that swells in, too slowly for a hit to start it anew, after the same chord cut off in the middle.
        constexpr double chord[] = { 220.0, 277.18, 329.63 };
        const auto held = hold (chord, 0.5, 0.1f);
        auto swelling = hold (chord, 0.8, 0.1f);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < toSamples (0.4); ++i)
                swelling.setSample (channel, i, swelling.getSample (channel, i) * (float) std::pow (10.0, 6.0 * (i / (0.4 * rate) - 1.0)));

        device.prepare (rate, blockSize);
        const auto swelled = device.played (swelling, blockSize);
        device.reset();
        device.played (held, blockSize);
        device.reset();
        CHECK (probe::getLargestDifference (device.played (swelling, blockSize), swelled) == 0.0);
    }
}

TEST_CASE ("Pitch's Glide draws the sound to a new Pitch over its time, evenly, and at 0 it is there at once")
{
    const auto voice = sing (200.0, 2.0);

    for (const auto milliseconds : { 0.0f, 600.0f })
    {
        CAPTURE (milliseconds);
        probe::Device device (Pitch::info);
        device.set ("glide", milliseconds);
        device.prepare (rate, blockSize);
        const auto& pitch = dynamic_cast<const Pitch&> (device.getProcessor());
        const auto changeAt = 96 * blockSize; // a second in

        auto first = probe::getPart (voice, 0, changeAt);
        device.play (first, blockSize);
        CHECK (pitch.getShift (0) == 0.0f);
        device.set ("pitch", 12.0f);

        for (const auto along : { 0.25, 0.5, 0.75 })
        {
            const auto numSamples = toSamples (0.15) / blockSize * blockSize;
            auto part = probe::getPart (voice, changeAt, numSamples);
            device.play (part, blockSize);
            CHECK (std::abs (pitch.getShift (0) - (milliseconds > 0.0f ? 12.0 * along : 12.0)) < 0.25); // a block's way
        }
    }
}

TEST_CASE ("Pitch's Spread moves the left side up and the right side down, by as many cents")
{
    for (const auto mode : { inVoice, inBass, inChords })
    {
        CAPTURE (mode);
        const auto out = playThrough (sing (220.0, 1.5), { { "mode", mode }, { "spread", 20.0f } });
        const auto from = toSamples (0.4), length = toSamples (0.9);
        CHECK (inCents (findPitch (out, 220.0, from, length, 0) / 220.0) == doctest::Approx (20.0).epsilon (0.08));
        CHECK (inCents (findPitch (out, 220.0, from, length, 1) / 220.0) == doctest::Approx (-20.0).epsilon (0.08));
    }
}

TEST_CASE ("Pitch's Delay plays the moved sound later than what came in, and a change of it makes no click")
{
    const auto noise = probe::makeNoiseBelow (2000.0, toSamples (1.0), rate, 5);

    for (const auto milliseconds : { 0.0f, 12.5f, 100.0f })
    {
        CAPTURE (milliseconds);
        const auto out = playThrough (noise, { { "delay", milliseconds } });
        const auto found = probe::findDelay (noise, out, 0, toSamples (0.12));
        CHECK (std::abs (found.samples - milliseconds * 0.001 * rate) < 0.01);
        CHECK (found.likeness > 0.99);
    }

    // At half a Mix, the sound that came in and one 10 ms later, each half as loud.
    const auto both = playThrough (probe::makeImpulse (4800, 1000), { { "delay", 10.0f }, { "mix", 0.5f } });
    CHECK (both.getSample (0, 1000) == doctest::Approx (0.5));
    CHECK (both.getSample (0, 1480) == doctest::Approx (0.5));

    // Turned while a tone plays: no step from sample to sample larger than the tone's own.
    const auto tone = probe::makeSine (200.0, toSamples (1.0), rate, 0.5f);
    probe::Device device (Pitch::info);
    device.prepare (rate, blockSize);
    auto turned = tone;
    Sound first = probe::getPart (turned, 0, 48 * blockSize), second = probe::getPart (turned, 48 * blockSize, 40 * blockSize);
    device.play (first, blockSize);
    device.set ("delay", 60.0f);
    device.play (second, blockSize);
    const auto all = probe::join (first, second);
    auto largest = 0.0;

    for (int i = toSamples (0.1); i + 1 < all.getNumSamples(); ++i)
        largest = std::max (largest, std::abs ((double) all.getSample (0, i + 1) - (double) all.getSample (0, i)));

    CHECK (largest < 1.2 * 0.5 * twoPi * 200.0 / rate);
}

TEST_CASE ("Pitch says how long it sounds on: silent once its tail is over, Delay in it")
{
    for (const auto& [mode, longest] : { std::pair { inVoice, 0.45 }, std::pair { inBass, 0.9 }, std::pair { inChords, 0.45 } })
        for (const auto milliseconds : { 0.0f, 80.0f })
        {
            CAPTURE (mode);
            CAPTURE (milliseconds);
            probe::Device device (Pitch::info);
            device.set ("mode", mode);
            device.set ("pitch", -24.0f);
            device.set ("formant", -12.0f);
            device.set ("keepFormants", 0.0f);
            device.set ("delay", milliseconds);
            device.prepare (rate, blockSize);
            device.played (sing (62.0, 0.6), blockSize);
            const auto tail = device.getTailSeconds();
            const auto after = device.played (probe::makeSilence (toSamples (tail + 0.5)), blockSize);
            CHECK (probe::getPeak (after, 0, toSamples (0.03 + 0.001 * milliseconds)) > 0.0);
            CHECK (probe::getPeak (after, toSamples (tail)) == 0.0);
            CHECK (tail < longest);
        }
}
