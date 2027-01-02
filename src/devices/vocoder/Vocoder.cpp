// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Vocoder.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-vocoder.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::vocoder;

    constexpr std::string_view carriers[] = { words::carriers::buzz, words::carriers::noise, words::carriers::voice,
                                              words::carriers::track };
    constexpr std::string_view carrierIDs[] = { "Buzz", "Noise", "Voice", "Track" }; // the names saved in projects
    constexpr std::string_view bandCounts[] = { "8", "12", "16", "24", "32", "40" };
    constexpr int bandCountValues[] = { 8, 12, 16, 24, 32, 40 };

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Vocoder::numParameters> ({
        { Vocoder::carrier,
          { .id = "carrier",
            .name = words::parameters::carrier,
            .maximum = 3.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = carriers,
            .choiceIDs = carrierIDs } },
        { Vocoder::pitch,
          { .id = "pitch",
            .name = words::parameters::pitch,
            .minimum = -24.0f,
            .maximum = 24.0f,
            .defaultValue = 0.0f,
            .unit = Unit::semitones } },
        { Vocoder::bands,
          { .id = "bands",
            .name = words::parameters::bands,
            .maximum = 5.0f,
            .defaultValue = 2.0f,
            .unit = Unit::choice,
            .choices = bandCounts,
            .choiceIDs = bandCounts,
            .choicesAreAScale = true } },
        { Vocoder::lowFrequency,
          { .id = "lowFrequency",
            .name = words::parameters::lowFrequency,
            .minimum = 40.0f,
            .maximum = 1000.0f,
            .defaultValue = 100.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Vocoder::highFrequency,
          { .id = "highFrequency",
            .name = words::parameters::highFrequency,
            .minimum = 2000.0f,
            .maximum = 18000.0f,
            .defaultValue = 10000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Vocoder::bandWidth,
          { .id = "bandWidth",
            .name = words::parameters::bandWidth,
            .minimum = 0.25f,
            .maximum = 2.0f,
            .defaultValue = 1.0f,
            .unit = Unit::percent } },
        { Vocoder::formant,
          { .id = "formant",
            .name = words::parameters::formant,
            .minimum = -12.0f,
            .maximum = 12.0f,
            .defaultValue = 0.0f,
            .unit = Unit::semitones } },
        { Vocoder::attack,
          { .id = "attack",
            .name = words::parameters::attack,
            .minimum = 0.5f,
            .maximum = 50.0f,
            .defaultValue = 2.0f,
            .unit = Unit::milliseconds,
            .midpoint = 5.0f } },
        { Vocoder::release,
          { .id = "release",
            .name = words::parameters::release,
            .minimum = 5.0f,
            .maximum = 500.0f,
            .defaultValue = 20.0f,
            .unit = Unit::milliseconds,
            .midpoint = 50.0f } },
        { Vocoder::unvoiced, { .id = "unvoiced", .name = words::parameters::unvoiced, .defaultValue = 0.5f, .unit = Unit::percent } },
        { Vocoder::brightness,
          { .id = "brightness",
            .name = words::parameters::brightness,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::percent } },
        { Vocoder::stereo, { .id = "stereo", .name = words::parameters::stereo, .defaultValue = 0.0f, .unit = Unit::percent } },
        { Vocoder::output,
          { .id = "output",
            .name = words::parameters::output,
            .minimum = -24.0f,
            .maximum = 24.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Vocoder::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

    constexpr double buzzHertz = 130.8127826502993; // C3
    constexpr double sectionShare = 0.6435942529;   // each band's two sections' Q, of the band's: sqrt (sqrt (2) - 1)
    constexpr float closed = 3.16e-4f;              // -70 dB: a band of the voice quieter than this plays nothing
    constexpr float leastCarrier = 1.0e-3f;         // -60 dB: the quietest a carrier is evened out from
    constexpr float leastItself = 1.0e-5f;          // -100 dB, for a voice that carries itself: a quiet room stays as it is
    constexpr double consonantHertz = 4000.0;       // above it, a voice's consonants
    constexpr double pinkOctaves = 6.907755;        // ln (1000): pink noise's power over 20 Hz to 20 kHz, in octaves of e
    constexpr double mostRaised = 0.25;             // 12 dB: the most a band is raised over its share of pink noise
    constexpr double mostRaisedItself = 0.01;       // 40 dB, for a voice that carries itself, whose highs are that quiet
    constexpr float meanToRms = 1.25f;              // a level as it is averaged (rectified) to its RMS, about
    constexpr float followedToRms = 1.05f;          // a voice's band's level as followed (at the first attack and release)
                                                    // to its RMS, about: measured with pink noise
    constexpr float carrierSeconds = 0.02f;         // over how long a carrier's level in a band is averaged

    // A carrier comes in where it is so many times as loud (12 dB) as the loudest it has been until so many seconds ago, which
    // is remembered for longer than a low note's cycle: its wave's own peaks are none louder than the last cycle's.
    constexpr float comesIn = 4.0f, justNowSeconds = 0.005f, rememberedSeconds = 0.04f;

    // How a voice that carries itself is read (followShape()).
    constexpr float highestPitch = 1500.0f;                    // hertz: over a high soprano's highest note
    constexpr float strongShare = 0.05f;                       // -26 dB: how near the loudest low band its first harmonic is
    constexpr float leastReach = 50.0f, mostReach = 600.0f;    // hertz
    constexpr float firstReach = 110.0f, reachSeconds = 0.02f; // until it has heard one, and over how long it follows it
    constexpr float mostHeld = 4.0f;                           // 12 dB: the most it is turned up or down to keep its level

    constexpr double fadeSeconds = 0.01;      // out and in, when the number of bands changes
    constexpr std::uint32_t noiseSeed = 1939; // the noise, the same at every render (Dudley's vocoder, 1939)

    double getSectionQ (std::span<const float> values)
    {
        // Neighbouring bands meet at their -3 dB points at 100 % width.
        const auto count = Vocoder::getNumBands (values);
        const auto ratio = Vocoder::getBandFrequency (values, 1) / Vocoder::getBandFrequency (values, 0);
        const auto spread = std::sqrt (ratio) - 1.0 / std::sqrt (ratio);
        const auto q = count > 1 && spread > 0.0 ? 1.0 / (std::max (0.05, (double) values[Vocoder::bandWidth]) * spread) : 1.0;
        return std::clamp (q * sectionShare, 0.3, 40.0);
    }

    double getBuzzHertz (std::span<const float> values)
    {
        return buzzHertz * std::exp2 ((double) values[Vocoder::pitch] / 12.0);
    }
} // namespace

const DeviceInfo Vocoder::info { .typeID = typeID,
                                 .presetFolder = "Vocoder",
                                 .name = words::name,
                                 .kind = DeviceKind::effect,
                                 .family = DeviceFamily::voice,
                                 .parameters = parameters,
                                 .hasSidechain = true };

int Vocoder::getNumBands (std::span<const float> values)
{
    return bandCountValues[choice<size_t> (values, bands, (int) std::size (bandCountValues))];
}

double Vocoder::getBandFrequency (std::span<const float> values, int band)
{
    const auto count = getNumBands (values);
    const auto low = (double) values[lowFrequency];
    const auto high = std::max ((double) values[highFrequency], 1.5 * low);
    return low * std::pow (high / low, count > 1 ? (double) band / (count - 1) : 0.0);
}

double Vocoder::getCarrierBandFrequency (std::span<const float> values, int band, double rate)
{
    return std::min (getBandFrequency (values, band) * std::exp2 ((double) values[formant] / 12.0), 0.45 * rate);
}

Vocoder::BandShape Vocoder::getBandShape (std::span<const float> values, int band, double rate)
{
    return { dsp::makeFilter (dsp::FilterShape::bandPass, getCarrierBandFrequency (values, band, rate), rate, getSectionQ (values)) };
}

double Vocoder::BandShape::getMagnitude (double frequency, double rate) const
{
    const auto magnitude = dsp::getMagnitude (section, frequency, rate);
    return magnitude * magnitude;
}

Vocoder::Carrier Vocoder::getCarrier (std::span<const float> values)
{
    return choice<Carrier> (values, carrier, (int) Carrier::track + 1);
}

void Vocoder::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    fadeStep = (float) (1.0 / (fadeSeconds * sampleRate));
    consonantCoefficients = dsp::makeFilter (dsp::FilterShape::highPass, consonantHertz, sampleRate, 0.70710678);

    for (auto* follower : { &highLevel, &wholeLevel })
    {
        follower->prepare (sampleRate);
        follower->setTimes (0.001f, 0.02f);
    }

    // How loud the carrier has been lately: at once as it rises, falling over a second, so that a pause in it doesn't lower
    // the floor its bands are evened out from.
    carrierLevel.prepare (sampleRate);
    carrierLevel.setTimes (0.01f, 1.0f);

    for (auto* follower : { &carrierMean, &carrierHeard })
    {
        follower->prepare (sampleRate);
        follower->setTimes (carrierSeconds, carrierSeconds);
    }

    justNow = std::max (1, juce::roundToInt (justNowSeconds * sampleRate));
    carrierUntilNow.prepare (justNow);
    loudestBefore.prepare (sampleRate);
    loudestBefore.setTimes (0.0f, rememberedSeconds);

    for (auto& band : bandsInUse)
    {
        for (auto* follower : { &band.follower, &band.carrierFollower, &band.pitchFollower })
            follower->prepare (sampleRate);
    }

    reset();
}

void Vocoder::reset()
{
    for (auto& band : bandsInUse)
    {
        for (auto& filter : band.voiceFilters)
            filter.reset();

        for (auto& filter : band.carrierFilters)
            filter.reset();

        for (auto* follower : { &band.follower, &band.carrierFollower, &band.pitchFollower })
            follower->reset();

        band.turned = band.turnedStep = 0.0f;
    }

    grid.reset();
    reach = firstReach;
    consonantHighPass.reset();
    highLevel.reset();
    wholeLevel.reset();
    forgetCarrier();
    buzz.setPhase (0.0f);
    noise.setSeed (noiseSeed);
    fade = 1.0f;
    pendingBands = numBands = 0;
    made = false; // the bands are made at the next block
}

void Vocoder::makeBands (std::span<const float> values, int count)
{
    const auto next = getCarrier (values);
    const auto fresh = count != numBands || next != playing;
    numBands = count;
    const auto sectionQ = getSectionQ (values);
    const auto carriesItself = next == Carrier::voice;

    for (int k = 0; k < numBands; ++k)
    {
        auto& band = bandsInUse[(size_t) k];
        const auto hertz = getBandFrequency (values, k);
        const auto carrierHertz = getCarrierBandFrequency (values, k, sampleRate);
        band.heardAt = (float) hertz;
        band.playedAt = (float) carrierHertz;
        band.analysis = dsp::makeFilter (dsp::FilterShape::bandPass, hertz, sampleRate, sectionQ);
        band.synthesis = dsp::makeFilter (dsp::FilterShape::bandPass, carrierHertz, sampleRate, sectionQ);

        // Each band's level followed no faster than two cycles of its centre: its level, not its wave.
        const auto shortest = (float) (2.0 / hertz);
        const auto rise = std::max (values[attack] * 0.001f, shortest), fall = std::max (values[release] * 0.001f, shortest);
        band.follower.setTimes (rise, fall);

        // The carrier's, an average, as quick to rise as to fall. But a voice that carries itself is followed there as it is
        // where the band listens: a voice is a train of pulses, whose peaks a quick follower reads and whose average a slow one
        // does, and two that fell at different times would raise the room after every word.
        band.carrierFollower.setTimes (carriesItself ? rise : carrierSeconds, carriesItself ? fall : carrierSeconds);

        // And its pitch is read from levels that fall at once, or after a leap up it would be the last note's for as long as a
        // long Release holds that.
        band.pitchFollower.setTimes (rise, std::clamp (reachSeconds, shortest, fall));

        // Brightness tilts the bands by up to 3 dB an octave around 1 kHz.
        band.gain = (float) std::pow (carrierHertz / 1000.0, 0.5 * (double) values[brightness]);
        band.pan = k % 2 == 0 ? -1.0f : 1.0f;

        // Every other band upside down: neighbouring bands are half a cycle apart where they overlap, and would cancel.
        band.polarity = k % 2 == 0 ? 1.0f : -1.0f;

        if (fresh)
        {
            for (auto& filter : band.voiceFilters)
                filter.reset();

            for (auto& filter : band.carrierFilters)
                filter.reset();

            band.follower.reset();
            band.pitchFollower.reset();
            band.turned = band.turnedStep = 0.0f;
        }
    }

    if (fresh)
        startCarrierAverages();

    // How loud the last carrier was says nothing of the next.
    if (next != playing)
        forgetCarrier();

    playing = next;

    // A band's share of pink noise (its RMS, of the whole's): its noise-equivalent width, pi f / (4 Q) for its two sections,
    // of the octaves of e that pink noise spreads its power over.
    bandFloor = (float) ((carriesItself ? mostRaisedItself : mostRaised)
                         * std::sqrt (juce::MathConstants<double>::pi / (4.0 * sectionQ) / pinkOctaves));

    // How long it sounds on: its slowest band's release, falling by 60 dB.
    const auto slowest = std::max ((double) values[release] * 0.001, 2.0 / getBandFrequency (values, 0));
    tailSeconds.store (6.9 * slowest + 0.02, std::memory_order_relaxed);
}

// Where a carrier comes in, as it starts or after a rest, its averages begin anew, of what it plays from there. With the rest
// in them they would say, for their first 20 ms, that it is quiet, and a chord would come in with a crack.
void Vocoder::startCarrierAverages()
{
    for (int k = 0; k < numBands; ++k)
        bandsInUse[(size_t) k].carrierFollower.reset();

    carrierMean.reset();
    carrierHeard.reset();
}

void Vocoder::forgetCarrier()
{
    startCarrierAverages();
    carrierLevel.reset();
    carrierUntilNow.reset();
    loudestBefore.reset();
}

// A voice's shape around a band, where it listens or where it plays: the loudest level of the bands within half the space
// between two of the voice's harmonics, fading to nothing at the whole of it. So the space between two isn't taken for a quiet
// place in the voice, nor a harmonic for a formant.
float Vocoder::getShape (int band, float Band::* centre, float Band::* level) const
{
    const auto at = bandsInUse[(size_t) band].*centre, perReach = 1.0f / reach;
    auto shape = bandsInUse[(size_t) band].*level;

    for (const auto step : { -1, 1 })
    {
        for (int k = band + step; k >= 0 && k < numBands; k += step)
        {
            const auto away = std::abs (bandsInUse[(size_t) k].*centre - at) * perReach;

            if (away >= 2.0f)
                break;

            shape = std::max (shape, bandsInUse[(size_t) k].*level * std::min (1.0f, 2.0f - away));
        }
    }

    return shape;
}

// For a voice that carries itself: each band's gain over the next samples, which glides to the voice's shape where the band
// listens over its shape where it plays. What the bands play is held as loud as what they hear: where a voice's few harmonics
// fall on its formants, or beside them, is not how loud it is sung.
void Vocoder::followShape (float floor, int samples)
{
    // The space between its harmonics is its pitch, and its first harmonic its lowest strong band.
    auto loudest = 0.0f;
    auto numLow = 0;

    for (; numLow < numBands && bandsInUse[(size_t) numLow].heardAt < highestPitch; ++numLow)
        loudest = std::max (loudest, bandsInUse[(size_t) numLow].sung);

    if (loudest > closed)
    {
        size_t first = 0;

        while (bandsInUse[first].sung < loudest * strongShare)
            ++first;

        while ((int) first + 1 < numLow && bandsInUse[first + 1].sung > bandsInUse[first].sung)
            ++first;

        const auto wanted = std::clamp (0.5f * bandsInUse[first].heardAt, leastReach, mostReach);
        reach += (wanted - reach) * std::min (1.0f, (float) samples / (reachSeconds * (float) sampleRate));
    }

    std::array<float, maxBands> wanted {};
    auto heard = 0.0f, played = 0.0f; // the power of what the bands hear, and of what they would play

    for (int k = 0; k < numBands; ++k)
    {
        const auto& band = bandsInUse[(size_t) k];
        wanted[(size_t) k] = getShape (k, &Band::heardAt, &Band::level) / std::max (floor, getShape (k, &Band::playedAt, &Band::carried));
        heard += band.level * band.level;
        played += juce::square (wanted[(size_t) k] * band.carried);
    }

    const auto held = played > 0.0f ? std::clamp (std::sqrt (heard / played), 1.0f / mostHeld, mostHeld) : 1.0f;

    for (int k = 0; k < numBands; ++k)
    {
        auto& band = bandsInUse[(size_t) k];
        band.turnedStep = (wanted[(size_t) k] * held - band.turned) / (float) samples;
    }
}

// Whether the voice, as it is followed, has been quieter than any band plays.
bool Vocoder::isSilent() const
{
    const auto inUse = std::span (bandsInUse).first ((size_t) numBands);
    return wholeLevel.getValue() < closed
           && std::all_of (inUse.begin(), inUse.end(), [] (const Band& band) { return band.follower.getValue() * followedToRms < closed; });
}

float Vocoder::getCarrierSample (Carrier kind, float voice, const ProcessContext& block, int sample)
{
    switch (kind)
    {
        case Carrier::buzz:
            return buzz.next (dsp::Waveform::saw);
        case Carrier::noise:
            return noise.nextBipolar();
        case Carrier::voice:
            return voice;
        case Carrier::track:
            if (block.sidechain == nullptr || block.numSidechainChannels <= 0)
                return 0.0f;

            return block.numSidechainChannels > 1 ? 0.5f * (soundOf (block.sidechain[0][sample]) + soundOf (block.sidechain[1][sample]))
                                                  : soundOf (block.sidechain[0][sample]);
    }

    return 0.0f;
}

Played Vocoder::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels <= 0)
        return { .tailSeconds = getTailSeconds() };

    // The bands, made again when what they depend on changes. When their number changes, or the carrier, they begin anew, once the
    // sound has faded out: at once where there is none, so that a change made while the voice rests isn't heard on its next word.
    decltype (madeFrom) wanted;

    for (size_t i = 0; i < wanted.size(); ++i)
        wanted[i] = values[(size_t) shapingParameters[i]];

    if (! made || std::memcmp (wanted.data(), madeFrom.data(), sizeof (wanted)) != 0)
    {
        const auto count = getNumBands (values);
        const auto fadesFirst = (count != numBands || getCarrier (values) != playing) && ! isSilent();
        madeFrom = wanted;
        made = true;

        // A change back before the fade is over cancels the one waiting.
        pendingBands = fadesFirst ? count : 0;

        if (! fadesFirst)
            makeBands (values, count);
    }

    const auto unvoicedAmount = values[unvoiced];
    const auto widthAmount = values[stereo];
    const auto outputGain = dsp::decibelsToGain (values[output]);
    buzz.setFrequency (getBuzzHertz (values), sampleRate);
    grid.startBlock (block.isPlaying, block.songSample);

    auto* left = block.channels[0];
    auto* right = numChannels > 1 ? block.channels[1] : nullptr;
    auto loudestConsonant = 0.0f;

    for (int i = 0; i < block.numSamples; ++i)
    {
        // Out, the new bands or the new carrier, and in again.
        if (pendingBands > 0)
        {
            fade -= fadeStep;

            if (fade <= 0.0f)
            {
                fade = 0.0f;
                makeBands (values, pendingBands);
                pendingBands = 0;
            }
        }
        else if (fade < 1.0f)
        {
            fade = std::min (1.0f, fade + fadeStep);
        }

        const auto voice = right != nullptr ? 0.5f * (left[i] + right[i]) : left[i];

        // Consonants: how much of the voice is above 4 kHz, from none at 30 % to all at 60 %.
        const auto high = highLevel.process (std::abs (consonantHighPass.process (voice, consonantCoefficients)));
        const auto whole = wholeLevel.process (std::abs (voice));
        const auto consonant = whole > closed ? std::clamp ((high / whole - 0.3f) / 0.3f, 0.0f, 1.0f) : 0.0f;
        loudestConsonant = std::max (loudestConsonant, consonant);

        const auto carriesItself = playing == Carrier::voice;
        auto carrierSample = getCarrierSample (playing, voice, block, i);
        const auto carrierNow = std::abs (carrierSample);

        carrierUntilNow.push (carrierNow);

        if (carrierNow > comesIn * loudestBefore.process (carrierUntilNow.read (justNow)) && ! carriesItself)
        {
            startCarrierAverages();
            loudestBefore.reset (carrierNow);
        }

        // An average that has had some of its time only is of that much. (All but a thousandth of it is all.)
        if (carrierHeard.process (1.0f) > 0.999f)
            carrierHeard.reset (1.0f);

        const auto heard = carrierHeard.getValue();
        const auto carriedToRms = carriesItself ? followedToRms : meanToRms / heard; // as its level in a band is followed

        // How loud what the bands play is: the consonants' noise is as loud, and a share of it is the least a band is evened out
        // from. A carrier's is of the last second, so that its tail isn't brought up. That of a voice that carries itself is of
        // now: else its last word would hiss on in the room, and a soft word after a loud one lose its highs.
        const auto lately = std::max (carrierLevel.process (carrierNow), carrierMean.process (carrierNow) / heard) * meanToRms;
        const auto loud = carriesItself ? whole * meanToRms : lately;
        carrierSample += unvoicedAmount * consonant * loud * noise.nextBipolar();
        const auto floor = std::max (loud * bandFloor, carriesItself ? leastItself : leastCarrier);

        for (int k = 0; k < numBands; ++k)
        {
            auto& band = bandsInUse[(size_t) k];
            band.played = band.carrierFilters[1].process (band.carrierFilters[0].process (carrierSample, band.synthesis), band.synthesis);
            band.carried = band.carrierFollower.process (std::abs (band.played)) * carriedToRms;
            const auto voiced = band.voiceFilters[1].process (band.voiceFilters[0].process (voice, band.analysis), band.analysis);
            band.level = band.follower.process (std::abs (voiced)) * followedToRms;

            if (carriesItself)
                band.sung = band.pitchFollower.process (std::abs (voiced)) * followedToRms;
        }

        // The steps go on with any carrier, so that the voice's begin where the song is, wherever in a block it takes over.
        if (grid.startsStep())
        {
            const auto samples = grid.startStep();

            if (carriesItself)
                followShape (floor, samples);
        }

        grid.advance (1);

        auto sumLeft = 0.0f, sumRight = 0.0f;

        for (int k = 0; k < numBands; ++k)
        {
            auto& band = bandsInUse[(size_t) k];
            auto y = band.polarity * band.played;

            if (carriesItself)
            {
                band.turned += band.turnedStep;
                y *= band.turned * band.gain;
            }
            else
            {
                if (band.level < closed)
                    continue;

                // The carrier evened out by the louder of the band and its neighbours, above the floor.
                auto carried = std::max (band.carried, floor);

                if (k > 0)
                    carried = std::max (carried, bandsInUse[(size_t) k - 1].carried);

                if (k + 1 < numBands)
                    carried = std::max (carried, bandsInUse[(size_t) k + 1].carried);

                y = y * band.level * band.gain / carried;
            }

            const auto pan = band.pan * widthAmount;
            sumLeft += (1.0f - pan) * y;
            sumRight += (1.0f + pan) * y;
        }

        const auto gain = outputGain * fade;

        if (right != nullptr)
        {
            left[i] = sumLeft * gain;
            right[i] = sumRight * gain;
        }
        else
        {
            left[i] = 0.5f * (sumLeft + sumRight) * gain;
        }
    }

    for (int k = 0; k < maxBands; ++k)
        bandLevels[(size_t) k].set (k < numBands ? bandsInUse[(size_t) k].follower.getValue() * followedToRms : 0.0f);

    shownCarrierLevel.set (carrierLevel.getValue() * meanToRms);
    shownConsonant.set (loudestConsonant);
    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
