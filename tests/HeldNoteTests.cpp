// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes of a measured instrument that is bowed or blown (devices/sampler/HeldNote.h): each repeats without a seam for as
// long as its key is down, at the pitch and the levels it was measured at; slides in and shakes as its numbers say; and a
// section's players stand apart, in pitch and across the sides, in tune together. That a file's words for one are read, and
// bad ones refused, is here too; what holds of every measured instrument is in MeasuredInstrumentTests.cpp.
#include "TestHelpers.h"
#include "devices/dsp/Math.h"
#include "devices/sampler/MeasuredInstrument.h"
#include "model/devices/MeasuredInstrumentFile.h"
#include "model/devices/SamplerInstrumentModel.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace devices = phazite::devices;
using devices::MeasuredInstrument;
using devices::SamplerInstrument;

// A note at A4 of three harmonics, 0, -6 and -20 dB, there from its start on, with no noise to hear.
MeasuredInstrument makePlain (MeasuredInstrument::Held held = {})
{
    const auto steady = [] (float level) { return std::vector<float> (3, level); };
    MeasuredInstrument plain { .times = { 0.0f, 0.1f, 0.5f },
                               .noiseEdges = { 1000.0f, 2000.0f },
                               .noiseTimes = { 0.0f, 0.4f },
                               .release = 0.25f,
                               .held = held };
    plain.layers.push_back (
        { .notes = { { .key = 69,
                       .partials = { { 1.0, 0.25, steady (0.0f) }, { 2.0, 0.5, steady (-6.0f) }, { 3.0, 0.0, steady (-20.0f) } },
                       .noise = { { -200.0f, -200.0f } } } } });
    return plain;
}

struct Held
{
    std::shared_ptr<const SamplerInstrument> instrument {}; // which holds the audio
    const juce::AudioBuffer<float>* audio = nullptr;
    double rate = 0.0;
    SamplerInstrument::Region region {};

    int getRound() const { return (int) (region.loopEnd - region.loopStart); }
    const float* getLoop (int channel) const { return audio->getReadPointer (channel, (int) region.loopStart); }
};

Held make (const MeasuredInstrument& measured, size_t note = 0)
{
    Held held { .instrument = devices::makeInstrument (measured) };
    REQUIRE (held.instrument != nullptr);
    REQUIRE (note < held.instrument->getRegions().size());
    held.region = held.instrument->getRegions()[note];
    const auto* samples = dynamic_cast<const devices::SamplesInMemory*> (held.instrument->getSources()[(size_t) held.region.source].get());
    REQUIRE (samples != nullptr);
    held.audio = &samples->getAudio();
    held.rate = samples->getSampleRate();
    return held;
}

// How much of a wave that turns so many whole times a round is in the loop: its amplitude, in decibels.
double getLevel (const Held& held, int channel, int turns)
{
    const auto* loop = held.getLoop (channel);
    const auto length = held.getRound();
    const auto turn = std::polar (1.0, -juce::MathConstants<double>::twoPi * turns / length);
    std::complex<double> sum, wave = 1.0;

    for (int i = 0; i < length; ++i)
    {
        sum += (double) loop[i] * wave;
        wave *= turn;
    }

    return 20.0 * std::log10 (2.0 * std::abs (sum) / length + 1.0e-9);
}

// How many times the wave turns in a round, which is whole, at its key's pitch as the region tunes it.
double getTurns (const Held& held)
{
    return devices::dsp::noteToFrequency (held.region.rootKey - held.region.tune / 100.0) * held.getRound() / held.rate;
}

// How sharply the sound bends at a sample, against its neighbours before and after.
float getBend (float before, float here, float after)
{
    return std::abs (before - 2.0f * here + after);
}

// Whether the loop's end goes on into its start as smoothly as the sound goes on anywhere in it.
void checkSeam (const Held& held)
{
    const auto length = held.getRound();

    for (int channel = 0; channel < held.audio->getNumChannels(); ++channel)
    {
        const auto* loop = held.getLoop (channel);
        auto sharpest = 0.0f;

        for (int i = 1; i + 1 < length; ++i)
            sharpest = std::max (sharpest, getBend (loop[i - 1], loop[i], loop[i + 1]));

        CHECK (getBend (loop[length - 2], loop[length - 1], loop[0]) <= sharpest * 1.01f);
        CHECK (getBend (loop[length - 1], loop[0], loop[1]) <= sharpest * 1.01f);
    }
}
} // namespace

TEST_CASE ("A held note repeats a round of what it holds, without a seam, at its key's pitch and at the levels measured")
{
    const auto held = make (makePlain());
    CHECK (held.region.loop == SamplerInstrument::Loop::continuous);
    CHECK (held.region.rootKey == 69);
    CHECK (held.region.release == 0.25f);
    CHECK (held.audio->getNumChannels() == 1);
    CHECK (held.region.loopStart >= (int) (0.5 * held.rate));
    CHECK (held.region.loopEnd == held.audio->getNumSamples());
    checkSeam (held);

    // Whole turns, which its tuning puts at the key's pitch: under half a turn a round away.
    const auto turns = getTurns (held);
    CHECK (turns == doctest::Approx (std::round (turns)).epsilon (1.0e-6));
    CHECK (std::abs (held.region.tune) < 2.0f);

    // Each harmonic at its level, 9 dB down for room, and nothing between them.
    const auto whole = (int) std::round (turns);
    CHECK (getLevel (held, 0, whole) == doctest::Approx (-9.0).epsilon (0.005));
    CHECK (getLevel (held, 0, 2 * whole) == doctest::Approx (-15.0).epsilon (0.005));
    CHECK (getLevel (held, 0, 3 * whole) == doctest::Approx (-29.0).epsilon (0.005));
    CHECK (getLevel (held, 0, whole + 7) < -90.0);
    CHECK (getLevel (held, 0, 4 * whole) < -90.0);
}

TEST_CASE ("A held note starts at the levels and slides in at the pitches measured, and holds from its last ones on")
{
    // From silence to its level over its first tenth of a second, a semitone flat until then.
    auto measured = makePlain();
    auto& note = measured.layers[0].notes[0];
    note.partials.resize (1);
    note.partials[0].levels = { -60.0f, 0.0f, 0.0f };
    note.slide = { -100.0f, -100.0f, 0.0f };
    const auto held = make (measured);
    const auto* samples = held.audio->getReadPointer (0);

    const auto peakOver = [&] (double from, double to)
    { return juce::Decibels::gainToDecibels (held.audio->getMagnitude ((int) (from * held.rate), (int) ((to - from) * held.rate))); };

    CHECK (peakOver (0.0, 0.01) < -28.0f); // its wave grows evenly from one time to the next: a tenth of it by then
    CHECK (peakOver (0.1, 0.12) == doctest::Approx (-9.0f).epsilon (0.03));
    CHECK (peakOver (0.5, 0.6) == doctest::Approx (-9.0f).epsilon (0.01));

    // How fast it goes through nothing on its way up, over a stretch.
    const auto pitchOver = [&] (double from, double to)
    {
        std::vector<double> crossings;

        for (auto i = (int) (from * held.rate); i < (int) (to * held.rate); ++i)
            if (samples[i] <= 0.0f && samples[i + 1] > 0.0f)
                crossings.push_back (i + samples[i] / (double) (samples[i] - samples[i + 1]));

        REQUIRE (crossings.size() > 4);
        return (double) (crossings.size() - 1) * held.rate / (crossings.back() - crossings.front());
    };

    const auto semitonesAt = [&] (double from, double to) { return 12.0 * std::log2 (pitchOver (from, to) / 440.0); };
    CHECK (semitonesAt (0.03, 0.1) == doctest::Approx (-1.0).epsilon (0.03));
    CHECK (std::abs (semitonesAt (0.52, 0.9)) < 0.03);
    checkSeam (held);
}

TEST_CASE ("A held note's vibrato moves its pitch as far as it says, after its start, and brings its harmonics up and down")
{
    const auto held = make (makePlain ({ .vibratoRate = 5.0f, .vibratoDepth = 40.0f, .shimmer = 3.0f, .drift = 5.0f, .sway = 0.1f }));
    checkSeam (held);

    // The fundamental's power is spread around it, within what 40 cents, 10 Hz, five times a second take it to (25 Hz, past which
    // a wave that swings so has under a thousandth of its power), and nowhere else.
    const auto whole = (int) std::round (getTurns (held)), reach = (int) (25.0 * held.getRound() / held.rate);
    auto near = 0.0, far = 0.0;

    for (int away = -2 * reach; away <= 2 * reach; ++away)
        (std::abs (away) <= reach ? near : far) += std::pow (10.0, getLevel (held, 0, whole + away) / 10.0);

    CHECK (10.0 * std::log10 (near) == doctest::Approx (-9.0).epsilon (0.35));
    CHECK (far < 0.001 * near);
    CHECK (getLevel (held, 0, whole) < -12.0); // not all of it stays at the key
}

TEST_CASE ("A harmonic that shimmers is as loud over the round as it was measured")
{
    // Shimmering five times a second, its power is at its place and that far to each side. The pitch hardly moves.
    const auto still = make (makePlain());
    const auto held = make (makePlain ({ .vibratoRate = 5.0f, .vibratoDepth = 0.1f, .shimmer = 12.0f }));
    const auto whole = (int) std::round (getTurns (held)), shakes = (int) std::round (5.0 * held.getRound() / held.rate);
    auto most = 0.0; // of a harmonic's power, the part to its sides

    for (int harmonic = 1; harmonic <= 3; ++harmonic)
    {
        CAPTURE (harmonic);
        const auto powerAt = [&] (int away) { return std::pow (10.0, getLevel (held, 0, harmonic * whole + away) / 10.0); };
        const auto beside = powerAt (-shakes) + powerAt (shakes), all = beside + powerAt (0);
        CHECK (std::abs (10.0 * std::log10 (all) - getLevel (still, 0, harmonic * whole)) < 0.2);
        most = std::max (most, beside / all);
    }

    CHECK (most > 0.1);
}

TEST_CASE ("A section's players stand apart, in pitch and across the sides, and are in tune together")
{
    const auto held =
        make (makePlain ({ .players = 5, .detune = 9.0f, .vibratoRate = 5.5f, .vibratoDepth = 15.0f, .drift = 2.0f, .width = 0.8f }));
    REQUIRE (held.audio->getNumChannels() == 2);
    checkSeam (held);

    // As loud on both sides, and together as loud as one player, but not the same.
    const auto levelOf = [&held] (int channel)
    { return juce::Decibels::gainToDecibels (held.audio->getRMSLevel (channel, (int) held.region.loopStart, held.getRound())); };
    CHECK (std::abs (levelOf (0) - levelOf (1)) < 3.0f);
    CHECK (0.5f * (levelOf (0) + levelOf (1)) == doctest::Approx (-11.0f).epsilon (0.2));
    juce::AudioBuffer<float> difference (*held.audio);
    difference.addFrom (0, 0, *held.audio, 1, 0, difference.getNumSamples(), -1.0f);
    CHECK (juce::Decibels::gainToDecibels (difference.getRMSLevel (0, (int) held.region.loopStart, held.getRound())) > -20.0f);

    // The middle of the fundamental's power at the key's pitch, within three cents: 0.8 Hz.
    const auto turns = getTurns (held);
    auto power = 0.0, moment = 0.0;

    for (int each = (int) turns - 60; each <= (int) turns + 60; ++each)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto here = std::pow (10.0, getLevel (held, channel, each) / 10.0);
            power += here;
            moment += here * each;
        }
    }

    CHECK (std::abs (1200.0 * std::log2 (moment / power / turns)) < 3.0);
}

TEST_CASE ("A held note's noise is one of its own on each side of a section, and one alone without a width")
{
    auto measured = makePlain ({ .players = 3, .width = 0.5f });
    auto& note = measured.layers[0].notes[0];

    for (auto& partial : note.partials)
        partial.levels = { -200.0f, -200.0f, -200.0f };

    note.noise = { { -10.0f, -10.0f } };
    const auto wide = make (measured);
    REQUIRE (wide.audio->getNumChannels() == 2);
    checkSeam (wide);
    auto product = 0.0;

    for (int i = 0; i < wide.getRound(); ++i)
        product += (double) wide.getLoop (0)[i] * wide.getLoop (1)[i];

    const auto left = wide.audio->getRMSLevel (0, (int) wide.region.loopStart, wide.getRound()),
               right = wide.audio->getRMSLevel (1, (int) wide.region.loopStart, wide.getRound());
    CHECK (juce::Decibels::gainToDecibels (left) == doctest::Approx (-19.0f).epsilon (0.02));
    CHECK (std::abs (product / wide.getRound() / (left * right)) < 0.1);
    measured.held->width = 0.0f;
    CHECK (make (measured).audio->getNumChannels() == 1);
}

TEST_CASE ("A held instrument takes the bytes its loader judged it by")
{
    for (const auto players : { 1, 4 })
    {
        CAPTURE (players);
        auto measured = makePlain ({ .players = players, .width = 1.0f });
        auto high = measured.layers[0].notes[0]; // one that needs a higher rate
        high.key = 100;
        measured.layers[0].notes.push_back (high);
        std::int64_t samples = 0;

        for (size_t note = 0; note < 2; ++note)
        {
            const auto held = make (measured, note);
            samples += (std::int64_t) held.audio->getNumSamples() * held.audio->getNumChannels();
        }

        CHECK (samples * (std::int64_t) sizeof (float) == devices::getBytesMade (measured));
    }
}

TEST_CASE ("A held instrument's file says how its notes are held, and is refused where a number of that is wrong")
{
    const std::string good =
        R"({ "name": "Held", "source": "", "release": 0.1, "spread": 0, "held": { "players": 4, "detune": 7, "vibratoRate": 5.5,
        "vibratoDepth": 12, "shimmer": 1, "drift": 2, "sway": 0.1, "width": 0.8 }, "times": [0, 20, 400], "noiseBands": [60, 200],
        "noiseTimes": [0, 300], "layers": [ { "velocities": [1, 127], "notes": [ { "key": 60, "level": 4, "slide": [-40, 5.5, 0],
        "partials": ["1 0.5 AAA", "2 0 CDE"], "noise": ["ZZ"] }, { "key": 64, "level": 0, "partials": ["1 0 AAA"], "noise": ["AB"] } ] } ] })";
    const auto read = phazite::readMeasuredInstrument (good);
    REQUIRE (read.has_value());
    REQUIRE (read->held.has_value());
    CHECK (read->held->players == 4);
    CHECK (read->held->detune == 7.0f);
    CHECK (read->held->vibratoRate == 5.5f);
    CHECK (read->held->vibratoDepth == 12.0f);
    CHECK (read->held->shimmer == 1.0f);
    CHECK (read->held->drift == 2.0f);
    CHECK (read->held->sway == 0.1f);
    CHECK (read->held->width == 0.8f);
    CHECK (read->layers[0].notes[0].slide == std::vector { -40.0f, 5.5f, 0.0f });
    CHECK (read->layers[0].notes[1].slide.empty());

    for (const auto& [from, to] :
         std::vector<std::pair<std::string, std::string>> { { R"("players": 4)", R"("players": 0)" },
                                                            { R"("players": 4)", R"("players": 2.5)" },
                                                            { R"("players": 4)", R"("players": 1000)" },
                                                            { R"("detune": 7, )", "" },
                                                            { R"("detune": 7)", R"("detune": -7)" },
                                                            { R"("vibratoRate": 5.5)", R"("vibratoRate": 0)" },
                                                            { R"("vibratoDepth": 12)", R"("vibratoDepth": "12")" },
                                                            { R"("shimmer": 1)", R"("shimmer": 1e999)" },
                                                            { R"("drift": 2)", R"("drift": -2)" },
                                                            { R"("sway": 0.1)", R"("sway": 2)" },
                                                            { R"("width": 0.8)", R"("width": 1.8)" },
                                                            { "[-40, 5.5, 0]", "[-40, 5.5]" },
                                                            { "[-40, 5.5, 0]", "[-5000, 5.5, 0]" },
                                                            { "[-40, 5.5, 0]", "[-40, 5.5, 7]" }, // never settled
                                                            { "[-40, 5.5, 0]", "7" },
                                                            { "2 0 CDE", "2.5 0 CDE" },           // no harmonic
                                                            { "[0, 300]", "[0, 500]" },           // past the partials' last
                                                            { R"("held": {)", R"("hold": {)" } }) // and so a slide without one
    {
        CAPTURE (from);
        CAPTURE (to);
        const auto at = good.find (from);
        REQUIRE (at != std::string::npos);
        auto changed = good;
        CHECK_FALSE (phazite::readMeasuredInstrument (changed.replace (at, from.size(), to)).has_value());
    }
}

TEST_CASE ("Each of Phazite's own held notes holds its level through its round and repeats without a seam")
{
    auto numHeld = 0;

    for (const auto& file : phazite::getOwnInstrumentsFolder().findChildFiles (juce::File::findFiles, false,
                                                                               juce::String ("*") + phazite::measuredInstrumentExtension))
    {
        const auto measured = phazite::readMeasuredInstrument (file.loadFileAsString().toStdString());
        REQUIRE (measured.has_value());

        if (! measured->held.has_value())
            continue;

        CAPTURE (file.getFileName().toStdString());
        ++numHeld;
        const auto instrument = devices::makeInstrument (*measured);
        REQUIRE (instrument != nullptr);

        // None slides in from further than 20 cents, and each is in tune by 0.2 s.
        for (const auto& layer : measured->layers)
        {
            for (const auto& note : layer.notes)
            {
                CAPTURE (note.key);

                for (size_t time = 0; time < note.slide.size(); ++time)
                    CHECK (std::abs (note.slide[time]) <= (measured->times[time] < 0.2f ? 20.0f : 0.0f));
            }
        }

        for (const auto& region : instrument->getRegions())
        {
            CAPTURE (region.rootKey);
            const auto* samples = dynamic_cast<const devices::SamplesInMemory*> (instrument->getSources()[(size_t) region.source].get());
            REQUIRE (samples != nullptr);
            const Held held { instrument, &samples->getAudio(), samples->getSampleRate(), region };
            checkSeam (held);
            CHECK (std::abs (region.tune) < 12.0f);

            // As loud as every other over its round, and never swelling or thinning far from that within it.
            for (int channel = 0; channel < held.audio->getNumChannels(); ++channel)
            {
                const auto start = (int) region.loopStart, quarter = held.getRound() / 4;
                CHECK (juce::Decibels::gainToDecibels (held.audio->getRMSLevel (channel, start, held.getRound()))
                       == doctest::Approx (-12.0f).epsilon (0.2));

                for (int part = 0; part < 4; ++part)
                    CHECK (juce::Decibels::gainToDecibels (held.audio->getRMSLevel (channel, start + part * quarter, quarter))
                           == doctest::Approx (-12.0f).epsilon (0.35));
            }
        }
    }

    CHECK (numHeld > 0);
}
