// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Compressor.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/FastMath.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-compressor.h>
#include <PhaziteText/devices-curves.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::compressor;

    constexpr std::string_view modes[] = { words::modes::compress, words::modes::duck, words::modes::transient };
    constexpr std::string_view modeIDs[] = { "Compress", "Duck", "Transient" }; // the names saved in projects
    constexpr std::string_view characters[] = { words::characters::clean, words::characters::vca, words::characters::fet,
                                                words::characters::opto, words::characters::tube };
    constexpr std::string_view characterIDs[] = { "Clean", "VCA", "FET", "Opto", "Tube" }; // the names saved in projects

    // Each point's parameters' names ("Point 1 X").
    namespace curveTexts = ::phazite::text::devices::curves;
    constexpr std::string_view pointFieldNames[] = { curveTexts::fields::x, curveTexts::fields::y, curveTexts::fields::tension,
                                                     curveTexts::fields::type };
    constexpr auto pointNames = curves::makePointNames (curveTexts::pointField_text, pointFieldNames);

    constexpr std::string_view getPointName (int point, int field) noexcept
    {
        return pointNames[(std::size_t) (point * (int) curves::pointFields + field)].view();
    }

    // A point of its curve. At first it compresses 4:1 over -18 dB (curves::makeCompression(), as a test checks): level in
    // level out to -18 dB, then a straight line to the axes' end.
#define PHAZITE_COMPRESSOR_POINT(n, x, y, t)                                                                                               \
    { curves::getPointPlace (Compressor::points, n - 1, curves::pointX),                                                                   \
      { .id = "point" #n "X", .name = getPointName (n - 1, curves::pointX), .defaultValue = x, .unit = Unit::percent } },                  \
        { curves::getPointPlace (Compressor::points, n - 1, curves::pointY),                                                               \
          { .id = "point" #n "Y", .name = getPointName (n - 1, curves::pointY), .defaultValue = y, .unit = Unit::percent } },              \
        { curves::getPointPlace (Compressor::points, n - 1, curves::pointTension),                                                         \
          { .id = "point" #n "Tension",                                                                                                    \
            .name = getPointName (n - 1, curves::pointTension),                                                                            \
            .minimum = -1.0f,                                                                                                              \
            .maximum = 1.0f,                                                                                                               \
            .defaultValue = t,                                                                                                             \
            .unit = Unit::percent } },                                                                                                     \
    {                                                                                                                                      \
        curves::getPointPlace (Compressor::points, n - 1, curves::pointType),                                                              \
        {                                                                                                                                  \
            .id = "point" #n "Type", .name = getPointName (n - 1, curves::pointType),                                                      \
            .maximum = (float) std::size (curves::pointTypeNames) - 1.0f, .unit = Unit::choice, .choices = curves::pointTypeNames,         \
            .choiceIDs = curves::pointTypeIDs                                                                                              \
        }                                                                                                                                  \
    }

    // Each at its place in Compressor::Parameter. The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Compressor::numParameters> ({
        { Compressor::mode,
          { .id = "mode",
            .name = words::parameters::mode,
            .maximum = (float) std::size (modes) - 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = modes,
            .choiceIDs = modeIDs } },
        { Compressor::character,
          { .id = "character",
            .name = words::parameters::character,
            .maximum = (float) std::size (characters) - 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = characters,
            .choiceIDs = characterIDs } },
        { Compressor::inputGain,
          { .id = "inputGain", .name = words::parameters::inputGain, .minimum = -24.0f, .maximum = 24.0f, .unit = Unit::decibels } },
        { Compressor::lookahead,
          { .id = "lookahead",
            .name = words::parameters::lookahead,
            .minimum = 0.0f,
            .maximum = Compressor::mostLookaheadMilliseconds,
            .defaultValue = 0.0f,
            .unit = Unit::milliseconds } },
        { Compressor::threshold,
          { .id = "threshold",
            .name = words::parameters::threshold,
            .minimum = -60.0f,
            .maximum = 0.0f,
            .defaultValue = -24.0f,
            .unit = Unit::decibels } },
        { Compressor::depth,
          { .id = "depth",
            .name = words::parameters::depth,
            .minimum = 0.0f,
            .maximum = 60.0f,
            .defaultValue = 12.0f,
            .unit = Unit::decibels,
            .midpoint = 15.0f } },
        { Compressor::attack,
          { .id = "attack",
            .name = words::parameters::attack,
            .minimum = 0.1f,
            .maximum = 200.0f,
            .defaultValue = 10.0f,
            .unit = Unit::milliseconds,
            .midpoint = 10.0f,
            .help = words::help::attack } },
        { Compressor::hold,
          { .id = "hold",
            .name = words::parameters::hold,
            .minimum = 0.0f,
            .maximum = 1000.0f,
            .defaultValue = 0.0f,
            .unit = Unit::milliseconds,
            .midpoint = 100.0f } },
        { Compressor::levelHold,
          { .id = "levelHold",
            .name = words::parameters::levelHold,
            .minimum = 0.0f,
            .maximum = (float) Compressor::mostLevelHoldMilliseconds,
            .defaultValue = 0.0f,
            .unit = Unit::milliseconds,
            .midpoint = 60.0f } },
        // From a tenth of a millisecond, as the Attack, so that a gate drawn on the curve opens at once (it opens at the Release);
        // its midpoint where it was, so that the settings from about 50 ms up sit where they sat on the knob's travel.
        { Compressor::release,
          { .id = "release",
            .name = words::parameters::release,
            .minimum = 0.1f,
            .maximum = 2000.0f,
            .defaultValue = 120.0f,
            .unit = Unit::milliseconds,
            .midpoint = 100.0f,
            .help = words::help::release } },
        { Compressor::releaseCurve,
          { .id = "releaseCurve",
            .name = words::parameters::releaseCurve,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::percent } },
        { Compressor::makeup,
          { .id = "makeup",
            .name = words::parameters::makeup,
            .minimum = -12.0f,
            .maximum = 24.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Compressor::autoMakeup,
          { .id = "autoMakeup", .name = words::parameters::autoMakeup, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Compressor::drive, { .id = "drive", .name = words::parameters::drive, .defaultValue = 0.0f, .unit = Unit::percent } },
        { Compressor::punch,
          { .id = "punch",
            .name = words::parameters::punch,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::percent } },
        { Compressor::sustain,
          { .id = "sustain",
            .name = words::parameters::sustain,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::percent } },
        { Compressor::speed,
          { .id = "speed",
            .name = words::parameters::speed,
            .minimum = 1.0f,
            .maximum = 50.0f,
            .defaultValue = 10.0f,
            .unit = Unit::milliseconds,
            .midpoint = 10.0f } },
        { Compressor::keyLowCut,
          { .id = "keyLowCut",
            .name = words::parameters::keyLowCut,
            .minimum = 20.0f,
            .maximum = 500.0f,
            .defaultValue = 20.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Compressor::keyHighCut,
          { .id = "keyHighCut",
            .name = words::parameters::keyHighCut,
            .minimum = 100.0f,
            .maximum = 20000.0f,
            .defaultValue = 20000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Compressor::points,
          { .id = "points",
            .name = words::parameters::points,
            .minimum = 2.0f,
            .maximum = (float) curves::maxPoints,
            .defaultValue = 3.0f } },
        PHAZITE_COMPRESSOR_POINT (1, 0.0f, 0.0f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (2, 0.58299973f, 0.58299973f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (3, 1.0f, 0.6872498f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (4, 1.0f, 0.6872498f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (5, 1.0f, 0.6872498f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (6, 1.0f, 0.6872498f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (7, 1.0f, 0.6872498f, 0.0f),
        PHAZITE_COMPRESSOR_POINT (8, 1.0f, 0.6872498f, 0.0f),
        { Compressor::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

#undef PHAZITE_COMPRESSOR_POINT

    static_assert (std::size (modes) == (size_t) Compressor::Mode::transient + 1);
    static_assert (std::size (characters) == (size_t) Compressor::Character::tube + 1);

    constexpr double makeupSeconds = 0.02;   // how long a change of the input or makeup gain, or of the drive, takes, about
    constexpr float highCutOff = 19999.0f;   // the key's high cut at its top: off
    constexpr double keyFadeSeconds = 0.005; // between the key and the sound, as Listen turns on or off

    // The characters' ears and their timing.
    constexpr double rmsSeconds = 0.01;                                // the average a VCA, Opto or Tube hears, over about this long
    constexpr float opticalSlowdown = 6.0f;                            // after its first half, an Opto lets go this many times slower...
    constexpr float opticalMemorySlowdown = 12.0f;                     // ...and up to this many more times, after holding for a while
    constexpr double memoryRiseSeconds = 2.0, memoryFallSeconds = 6.0; // how long holding takes to count, and to be forgotten
    constexpr float memoryHold = 3.0f;                                 // decibels of reduction that count as holding

    // Drive: up to this many decibels into the curve, and how much of the even harmonics' curve each character adds to the
    // odd harmonics' (none for Clean and FET, a little for VCA, more for Opto and the most for Tube).
    constexpr float mostDrive = 18.0f;
    constexpr float evenShares[] = { 0.0f, 0.05f, 0.0f, 0.15f, 0.3f };
    constexpr double dcBlockerFrequency = 10.0; // under what the even harmonics leave

    // FET's and Tube's own colour: as much drive as this, added to the knob's, once they turn down by colourReduction
    // decibels, and as much less as they turn down less (an 1176's distortion grows with its gain reduction, and a variable-mu
    // tube's with how far its bias shifts).
    constexpr float colourShares[] = { 0.0f, 0.0f, 0.1f, 0.0f, 0.1f };
    constexpr float colourReduction = 12.0f;

    // Duck: how far over its threshold the key has to be for the whole depth (less, a share of it), and the most samples a
    // hit is counted from (a hold of a second at 384 kHz, and more).
    constexpr float duckKnee = 6.0f;
    constexpr int mostSinceHit = 1 << 30;

    // Transient, as the differential-envelope shapers work (the SPL Transient Designer's principle), all in decibels of the
    // level its ear hears, from transientFloor up: two followers that differ in how fast they rise (in transientFastRise, and
    // in its Speed) take the attack, while a hit rises; two that differ in how fast they fall (in transientLongFall, and in
    // its Speed's fall) take what follows it, after a hit has passed; on a steady sound each pair agrees, so nothing turns.
    // Each part of transientWhole decibels or more gives its knob's whole amount, and one of transientUnheard or less none (a
    // sine that starts through the low cut rings a few tenths of a decibel over its level, which the long follower held for a
    // second, and a steady sound came out that much louder or quieter); its gain glides over transientGlideSeconds
    // and is kept within transientMost decibels.
    constexpr float transientFloor = -90.0f;
    constexpr float transientFastRise = 0.0002f, transientSustainRise = 0.001f, transientLongFall = 0.6f; // seconds
    constexpr float transientFallPerSpeed = 4.0f, transientFallAdded = 0.02f; // both fall in 4 times Speed, and 20 ms more
    constexpr float mostPunch = 15.0f, mostSustain = 18.0f, transientWhole = 12.0f, transientMost = 24.0f;
    constexpr float transientUnheard = 1.0f;

    // How far the place a gain is read from moves a sample, as automation moves the Look-Ahead (or the mode): an eighth of a
    // sample, so that reading towards what is newer plays the gain's own moves an eighth faster at most, and never a step.
    constexpr float curveGlide = 0.125f;

    // Over how long a change of mode fades from one mode's gain to the other's, in decibels, from the first sample of the new
    // mode's as it reaches its place; and the shortest release Duck plays
    // (its Release goes down to a tenth of a millisecond for Compress's gates: Duck, letting its whole depth go that fast,
    // would click).
    constexpr double modeFadeSeconds = 0.005;
    constexpr float changeSlew = 0.25f;         // decibels a sample, about a change of mode: 12 dB a millisecond
    constexpr float duckShortestRelease = 1.0f; // milliseconds
    constexpr double transientGlideSeconds = 0.001;

    // Drive's curve, the odd harmonics' tanh with some of the even harmonics' tanh squared: f (x) = tanh x + e tanh^2 x, and
    // its antiderivative, F (x) = ln cosh x + e (x - tanh x), written so that cosh never overflows (dsp/Saturation.h plays a
    // curve that has these two).
    struct DriveCurve
    {
        float even = 0.0f;

        float value (float x) const noexcept
        {
            const auto t = std::tanh (x);
            return t + even * t * t;
        }

        double integral (double x) const noexcept
        {
            const auto a = std::abs (x);
            return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994531 + (double) even * (x - std::tanh (x));
        }
    };

    // How long the fade between the plain delay and the drive takes, either way: 64 samples at 44.1 kHz.
    constexpr double driveFadeSeconds = 0.00145;

    // Samples the drive plays, from silence, before it is faded in: what its half-band filters start with has rung out by
    // then, to the bit (after 64 samples it was still 53 dB under a 10 kHz tone, after 128, 94). A curve with even harmonics
    // plays longer, for the filter that takes their offset out of what it adds to settle (a 10 Hz high-pass: after 150 ms
    // it has taken out all but a thousandth of the offset; after 256 samples, less than a third of it): its offset came in with
    // the fade, a thump.
    constexpr int driveWarmUp = 256;
    constexpr double evenWarmUpSeconds = 0.15;

    // How much of the drive's travel fades its curve in from a straight line (1.8 dB into the curve): at the curve's whole
    // at once, the first touch of Drive took a full-scale peak 2.4 dB down. FET's and Tube's colour fades its curve in over
    // their first 3 dB of reduction, so that they sound as they were tuned from there on (their colour adds at most a tenth
    // of Drive's travel, all of it inside the knob's fade) and nothing jumps as they begin to turn down.
    constexpr float curveFadeDrive = 0.1f;
    constexpr float colourCurveReduction = 3.0f;
} // namespace

// A sample through the drive: its gain into the curve and back out, the curve faded in as far as its share says, the DC that
// the even harmonics leave filtered out of what the curve adds. While the share is none, and nothing has an offset to take out,
// the straight line alone: the curve's antiderivative is the costly part, and its averaging starts again as the share leaves 0.
template <typename Curve>
float Compressor::Drive::play (float sample, float gain, const Curve& curve, float share, const dsp::FilterCoefficients& dc,
                               bool blocksDc) noexcept
{
    const auto [first, second] = oversampler.up (sample);
    std::array<float, 2> played {};
    const auto curveRests = share <= 0.0f && ! blocksDc;

    if (! curveRests && std::exchange (curveRested, false))
        bent.reset();

    curveRested = curveRested || curveRests;

    for (size_t k = 0; k < 2; ++k)
    {
        const auto x = k == 0 ? first : second;
        const auto plain = straight.process (x, dsp::StraightCurve {});

        if (curveRests)
        {
            played[k] = plain;
            continue;
        }

        auto added = bent.process (x * gain, curve) / gain - plain;

        if (blocksDc)
            added = dcBlocker.process (added, dc);

        played[k] = plain + share * added;
    }

    return rest.process (oversampler.down (played[0], played[1]));
}

void Compressor::Drive::reset() noexcept
{
    oversampler.reset();
    bent.reset();
    straight.reset();
    dcBlocker.reset();
    rest.reset();
    curveRested = false;
}

int Compressor::getDriveWarmUp (float even, float share) const noexcept
{
    return even > 0.0f && share > 0.0f ? evenWarmUp : driveWarmUp;
}

int Compressor::getDriveLatency()
{
    return dsp::AlignedShaper::getLatencySamples();
}

const DeviceInfo Compressor::info { .typeID = typeID,
                                    .presetFolder = "Compressor",
                                    .name = words::name,
                                    .kind = DeviceKind::effect,
                                    .family = DeviceFamily::dynamics,
                                    .parameters = parameters,
                                    .hasSidechain = true,
                                    .traits = { .delaysDry = true } }; // its copy for the mix as late, turned as its drive turns it

void Compressor::prepare (double newSampleRate, int maximumBlockSize)
{
    sampleRate = newSampleRate;
    trail.prepare (sampleRate);

    for (auto* scratch : { &trailInputs, &trailTurns, &trailHeard })
        scratch->assign ((size_t) std::max (1, maximumBlockSize), 0.0f);

    reduction.prepare (sampleRate);
    makeupSmoothing = (float) (1.0 - std::exp (-1.0 / (makeupSeconds * sampleRate)));
    keyStep = (float) std::min (1.0, 1.0 / (keyFadeSeconds * sampleRate));
    rmsSmoothing = (float) (1.0 - std::exp (-1.0 / (rmsSeconds * sampleRate)));
    memoryRise = (float) (1.0 - std::exp (-1.0 / (memoryRiseSeconds * sampleRate)));
    memoryFall = (float) (1.0 - std::exp (-1.0 / (memoryFallSeconds * sampleRate)));
    const auto samplesPerPeak = std::max (1, (int) std::lround (sampleRate * 0.001));
    keyPeak.samplesPerPeak = samplesPerPeak;
    levelPeak.samplesPerPeak = samplesPerPeak;
    transientPeak.samplesPerPeak = samplesPerPeak;
    transientGlide = (float) (1.0 - std::exp (-1.0 / (transientGlideSeconds * sampleRate)));

    for (auto* follower : { &fastFollower, &slowFollower, &longFollower, &shortFollower })
        follower->prepare (sampleRate);

    driveLatency = getDriveLatency();
    latency = getLatencyFor (preparedMode, preparedLookahead);

    for (auto* delays : { &soundDelays, &keyDelays, &dryDelays, &dryRests })
        for (auto& delay : *delays)
            delay.prepare (std::max (1, latency));

    for (auto& delay : undriven)
        delay.prepare (std::max (1, driveLatency));

    for (auto* set : { &drives, &nextDrives })
        for (auto& each : *set)
            each.rest.setDelay ((float) driveLatency - dsp::AntialiasedShaper::getLatencySamples());

    driveBlendStep = (float) std::min (1.0, 1.0 / (driveFadeSeconds * sampleRate));
    evenWarmUp = std::max (driveWarmUp, (int) std::lround (evenWarmUpSeconds * sampleRate));
    for (auto* delay : { &gainDelay, &curveGainDelay, &reductionDelay, &makeupDelay, &owners, &shares, &curvesTurned })
        delay->prepare (std::max (1, latency));

    shareStep = (float) std::min (1.0, 1.0 / (modeFadeSeconds * sampleRate));
    worked = {}; // at this rate, all to be worked out again
    driveDcBlocker = dsp::makeFilter (dsp::FilterShape::highPass, dcBlockerFrequency, 2.0 * sampleRate, 0.70710678);

    prepared = true;
    reset();
}

int Compressor::getLatencyFor (Mode shownMode, float lookaheadMilliseconds) const noexcept
{
    const auto driven = getDriveLatency();

    switch (shownMode)
    {
        case Mode::duck:
            return std::max (driven, (int) std::lround (duckLookaheadSeconds * sampleRate));
        case Mode::compress:
            return driven + (int) std::lround (std::clamp (lookaheadMilliseconds, 0.0f, mostLookaheadMilliseconds) * 0.001 * sampleRate);
        case Mode::transient:
            break;
    }

    return driven;
}

int Compressor::getLatencySamplesFor (std::span<const float> values) const
{
    if (values.size() <= (size_t) lookahead)
        return getDriveLatency();

    return getLatencyFor (getMode (values[(size_t) mode]), values[(size_t) lookahead]);
}

void Compressor::takeValuesBeforePrepare (std::span<const float> values)
{
    preparedMode = values.size() > (size_t) mode ? getMode (values[(size_t) mode]) : Mode::compress;
    preparedLookahead = values.size() > (size_t) lookahead ? values[(size_t) lookahead] : 0.0f;
}

void Compressor::reset()
{
    reduction.reset();

    keyPeak.reset();
    levelPeak.reset();
    transientPeak.reset();
    lastKeyPeak = -1.0f;
    keyDecibels = -120.0f;
    ducked = 0.0f;
    lastDucked = -1.0f;
    duckGain = 1.0f;
    sinceHit = mostSinceHit;
    sinceUnder = mostSinceHit;
    releaseFrom = 0.0f;
    releaseAlong = 0.0;
    releasing = false;
    wasOver = false;

    for (auto* filters : { &lowCuts, &transientCuts })
        for (auto& filter : *filters)
            filter.reset();

    for (auto* follower : { &fastFollower, &slowFollower, &longFollower, &shortFollower })
        follower->reset (transientFloor);

    transientDecibels = 0.0f;
    transientLevel = transientFloor;
    lastMode = Mode::compress;
    playedYet = false;

    for (auto& channel : highCuts)
        for (auto& filter : channel)
            filter.reset();

    for (auto* delays : { &soundDelays, &keyDelays, &dryDelays, &dryRests, &undriven })
        for (auto& delay : *delays)
            delay.reset();

    for (auto* set : { &drives, &nextDrives })
        for (auto& each : *set)
            each.reset();

    for (auto& shaper : dryDrives)
        shaper.reset();

    driveBlend = 0.0f;
    curveShare = 0.0f;
    knobShare.value = 0.0f;
    lastDriveAmount = -1.0f;
    drivesRan = false;
    driveWarm = 0;
    warmUp = driveWarmUp;
    isFresh = true;
    playingEven = 0.0f;
    changesCurve = false;
    nextBlend = 0.0f;
    clearGainDelays();
    curveLate = -1.0f;
    curveTarget = -1.0f;
    duckLate = latency;
    ownedShare = -1.0f;
    changeLeft = 0;
    changing = false;
    changedDecibels = 0.0f;
    lastTurned = 1.0f;
    transientHeld = 0.0f;
    keyShare = 0.0f;
    meanSquare = 0.0f;
    releaseStart = 0.0f;
    memory = 0.0f;
    lastLevel = -1.0f;
    lastWanted = 0.0f;
    colourAmount = 0.0f;

    for (auto* glide : { &makeupDecibels, &inputDecibels, &driveAmount, &knobShare })
        glide->reset();
}

void Compressor::clearGainDelays() noexcept
{
    // None, unity, in every place a mode reads from, so that nothing reads a gain of silence; Compress's reduction none, and
    // its makeup unity.
    reductionDelay.reset();

    if (! prepared)
        return;

    for (int i = 0; i <= latency + 3; ++i)
    {
        gainDelay.push (1.0f);
        curveGainDelay.push (1.0f);
        makeupDelay.push (1.0f);
    }
}

const dsp::FilterCoefficients& Compressor::getLowCut (float frequency) noexcept
{
    if (! juce::exactlyEqual (frequency, worked.lowCutAt))
    {
        worked.lowCutAt = frequency;
        worked.lowCut = dsp::makeFilter (dsp::FilterShape::highPass, frequency, sampleRate, 0.70710678);
    }

    return worked.lowCut;
}

const std::array<dsp::FilterCoefficients, 2>& Compressor::getHighCut (float frequency) noexcept
{
    if (! juce::exactlyEqual (frequency, worked.highCutAt))
    {
        worked.highCutAt = frequency;
        worked.highCut = { dsp::makeFilter (dsp::FilterShape::lowPass, frequency, sampleRate, dsp::getButterworthQ (4, 0)),
                           dsp::makeFilter (dsp::FilterShape::lowPass, frequency, sampleRate, dsp::getButterworthQ (4, 1)) };
    }

    return worked.highCut;
}

void Compressor::setReductionTimes (float attackMilliseconds, float releaseMilliseconds) noexcept
{
    if (juce::exactlyEqual (attackMilliseconds, worked.attackAt) && juce::exactlyEqual (releaseMilliseconds, worked.releaseAt))
        return;

    worked.attackAt = attackMilliseconds;
    worked.releaseAt = releaseMilliseconds;
    reduction.setTimes (attackMilliseconds * 0.001f, releaseMilliseconds * 0.001f);
}

void Compressor::setFollowerTimes (float speedMilliseconds) noexcept
{
    if (juce::exactlyEqual (speedMilliseconds, worked.speedAt))
        return;

    // The fast follower rises at once and the slow one in its Speed, both falling in four times that and 20 ms more; the long
    // and short ones rise alike, the long one falling over 600 ms, the short one as the other two.
    worked.speedAt = speedMilliseconds;
    const auto speedSeconds = speedMilliseconds * 0.001f;
    const auto fall = transientFallPerSpeed * speedSeconds + transientFallAdded;
    fastFollower.setTimes (transientFastRise, fall);
    slowFollower.setTimes (speedSeconds, fall);
    longFollower.setTimes (transientSustainRise, transientLongFall);
    shortFollower.setTimes (transientSustainRise, fall);
}

void Compressor::startRoute (bool curveOwns) noexcept
{
    // Every sample on its way as the mode that plays first owns it, as if it had always played.
    for (int i = 0; i <= latency + 3; ++i)
    {
        owners.push (curveOwns ? 1.0f : 0.0f);
        shares.push (curveOwns ? 1.0f : 0.0f);
    }

    ownedShare = curveOwns ? 1.0f : 0.0f;
}

Compressor::Turned Compressor::route (bool curveOwns, float curveGainNow, float makeupNow, float amountNow, float duckGainNow) noexcept
{
    // Each mode's gains for this moment, the ones it holds for the mode not playing: Duck's held while Compress or Transient
    // play, theirs while Duck plays. And the sample coming in now, owned by the mode playing. With no delay before the
    // drive's (no Look-Ahead was prepared for, nor Duck's), nothing reads the owners or Compress's and Transient's gains
    // later than now: their read place stays at 0 (curveLate, under rest), and the owner coming is the mode playing. So they
    // are kept only where there is that delay, which only prepare() sets.
    const auto rest = latency - driveLatency;

    if (rest > 0)
    {
        owners.push (curveOwns ? 1.0f : 0.0f);
        curveGainDelay.push (curveGainNow);
        makeupDelay.push (makeupNow);
        reductionDelay.push (amountNow);
    }

    gainDelay.push (duckGainNow);

    if (curveTarget >= 0.0f)
        curveLate += std::clamp (curveTarget - curveLate, -curveGlide, curveGlide);

    // The share of the sample leaving the first delay that its curve's gain turns (the rest Duck's, as it leaves the drive's
    // delay): towards its owner's, 1 for Compress or Transient, 0 for Duck, over 5 ms from the first sample of another
    // owner, which the mode before turns meanwhile by the gain it had as it stopped, faded out: so that a change of mode never
    // steps the gain. (A fade begun before that sample would fade to the new mode's gain for samples it never worked one out
    // for: what it held from long ago.)
    const auto next = rest > 0 ? owners.read (rest) : (curveOwns ? 1.0f : 0.0f);
    ownedShare += std::clamp (next - ownedShare, -shareStep, shareStep);
    shares.push (ownedShare);

    Turned turned;
    const auto isLate = curveLate > 0.0f;
    const auto curve = isLate ? curveGainDelay.read (curveLate) : curveGainNow;
    const auto lateMakeup = isLate ? makeupDelay.read (curveLate) : makeupNow;
    turned.amount = isLate ? reductionDelay.read (curveLate) : amountNow;

    if (ownedShare >= 1.0f)
    {
        turned.curve = curve;
        turned.makeup = lateMakeup;
    }
    else if (ownedShare > 0.0f)
    {
        turned.curve = std::pow (curve, ownedShare);
        turned.makeup = std::pow (lateMakeup, ownedShare);
    }

    const auto duckShare = 1.0f - shares.read (driveLatency); // of the sample leaving the drive's delay
    const auto duck = duckLate > 0 ? gainDelay.read (duckLate) : duckGainNow;

    if (duckShare >= 1.0f)
        turned.duck = duck;
    else if (duckShare > 0.0f)
        turned.duck = std::pow (duck, duckShare);

    // About a change of mode, what the two modes' gains make of the sample going out moves no further a sample than a change
    // may (changeSlew): what each mode works out for what it hears is its own, and the gain one starts from, or holds for
    // what the other turns, can be some way from where the sound was. From the change until the fade is done and the gain
    // has caught up; at no other time, so that a mode's own moves are its own.
    curvesTurned.push (turned.curve);

    if (changeLeft > 0 || changing)
    {
        const auto wanted = dsp::fastGainToDecibels (curvesTurned.read (driveLatency) * turned.duck);
        const auto moved = changedDecibels + std::clamp (wanted - changedDecibels, -changeSlew, changeSlew);
        turned.duck *= dsp::fastDecibelsToGain (moved - wanted);
        changedDecibels = moved;
        changeLeft = std::max (0, changeLeft - 1);
        changing = changeLeft > 0 || std::abs (wanted - moved) > 1.0e-3f;
    }
    else
    {
        lastTurned = curvesTurned.read (driveLatency) * turned.duck;
    }

    return turned;
}

void Compressor::startGlides (std::span<const float> values, float targetMakeup) noexcept
{
    makeupDecibels.jump (targetMakeup);
    inputDecibels.jump (values[inputGain]);
    driveAmount.jump (values[drive]);
    knobShare.jump (std::clamp (values[drive] / curveFadeDrive, 0.0f, 1.0f));
    curveShare = knobShare.value;
}

float Compressor::hearLevel (float left, float right, const dsp::FilterCoefficients& lowCut) noexcept
{
    const auto l = transientCuts[0].process (left, lowCut), r = transientCuts[1].process (right, lowCut);
    transientHeard = { l, r };
    transientHeld = transientPeak.process (std::max (std::abs (l), std::abs (r)), keyPeakMilliseconds);
    return transientHeld;
}

void Compressor::startFollowers() noexcept
{
    transientLevel = std::max (transientFloor, dsp::fastGainToDecibels (transientHeld));

    for (auto* follower : { &fastFollower, &slowFollower, &longFollower, &shortFollower })
        follower->reset (transientLevel);
}

void Compressor::hearTransients (float left, float right, const dsp::FilterCoefficients& lowCut) noexcept
{
    transientLevel = std::max (transientFloor, dsp::fastGainToDecibels (hearLevel (left, right, lowCut)));

    for (auto* follower : { &fastFollower, &slowFollower, &longFollower, &shortFollower })
        follower->process (transientLevel);
}

float Compressor::getShareAhead() const noexcept
{
    // The share goes on towards the owner of each sample on its way, as it reaches the first delay's end (route()).
    auto share = ownedShare;

    for (auto k = latency - driveLatency - 1; k >= 0; --k)
        share += std::clamp (owners.read (k) - share, -shareStep, shareStep);

    return share;
}

void Compressor::handOver (Mode to, std::span<const float> values) noexcept
{
    changeLeft = latency + 2 * (int) std::lround (modeFadeSeconds * sampleRate);

    if (! std::exchange (changing, true))
        changedDecibels = dsp::fastGainToDecibels (lastTurned);

    // The gain goes on so that the sound doesn't jump, each mode then moving as its own times say. In decibels, Compress's is
    // its makeup less its reduction, Transient's its makeup and its own: the one gain they share, which one goes on from where
    // the other left it. Between them and Duck, the share each turns of the first sample the new mode owns decides
    // (getShareAhead()): where the mode before still turns some of it (a change back within the fade), the new mode's own
    // gain goes on from where it held it, which that sample's share is turned by already; where it turns none of it, from
    // where the mode before left its own, as the fade starts there.
    const auto from = lastMode;
    const auto curveGain = from == Mode::compress    ? makeupDecibels.value - reduction.getValue()
                           : from == Mode::transient ? makeupDecibels.value + transientDecibels
                                                     : (getShareAhead() > 0.0f ? lastGainDecibels : -ducked);

    switch (to)
    {
        case Mode::compress:
            reduction.reset (makeupDecibels.value - curveGain);
            break;
        case Mode::transient:
            transientDecibels = curveGain - makeupDecibels.value;
            startFollowers();
            break;
        case Mode::duck:
            if (getShareAhead() >= 1.0f)
            {
                ducked = std::clamp (-curveGain, 0.0f, std::max (0.0f, values[depth]));
                releasing = false;
            }

            break;
    }

    // From Duck, Compress's or Transient's read place goes at once to where they want it: what Duck pushed there is the gain
    // they had as it took over, which the samples they own on their way are turned by (route()).
    if (from == Mode::duck && to != Mode::duck)
    {
        const auto rest = latency - driveLatency;
        const auto ahead = to == Mode::compress ? std::clamp ((int) std::lround (values[lookahead] * 0.001 * sampleRate), 0, rest) : 0;
        curveLate = (float) (rest - ahead);
    }
}

Played Compressor::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto shownMode = getMode (values[mode]);

    // A first block of Compress or Transient sets its glides where they are set, before a hand-over reads its makeup.
    if (! makeupDecibels.isAimed() && shownMode != Mode::duck)
    {
        gains.update (getCurve (values));
        startGlides (values,
                     values[makeup] + (shownMode == Mode::compress && isOn (values, autoMakeup) ? getAutoMakeupDecibels (gains) : 0.0f));
    }

    if (! playedYet)
        startRoute (shownMode != Mode::duck);
    else if (shownMode != lastMode)
        handOver (shownMode, values);

    lastMode = shownMode;
    playedYet = true;
    startTrail (block);

    // Transient's ear hears the level in every mode (two filters and a comparison), so that it has it when it switches to
    // Transient; its followers run in Transient alone.
    if (shownMode != Mode::transient && block.numChannels > 0)
    {
        const auto lowCut = getLowCut (values[keyLowCut]);
        const auto* left = block.channels[0];
        const auto* right = block.numChannels > 1 ? block.channels[1] : left;

        for (int i = 0; i < block.numSamples; ++i)
            hearLevel (left[i], right[i], lowCut);
    }

    switch (shownMode)
    {
        case Mode::duck:
            duck (block);
            break;
        case Mode::transient:
            shapeTransients (block);
            break;
        case Mode::compress:
            compress (block);
            break;
    }

    endTrail (block);
    workOutTail (shownMode, values);
    isFresh = false;
    return { .tailSeconds = getTailSeconds() };
}

void Compressor::startTrail (const ProcessContext& block) noexcept
{
    // While a display listens, and for a block no longer than it was prepared for (no other comes): what came in, before the
    // mode turns it.
    trailing = trail.wantsReadings() && block.numChannels > 0 && block.numSamples <= (int) trailInputs.size();

    if (! trailing)
        return;

    const auto* left = block.channels[0];
    const auto* right = block.numChannels > 1 ? block.channels[1] : left;

    for (int i = 0; i < block.numSamples; ++i)
    {
        trailInputs[(size_t) i] = std::max (std::abs (left[i]), std::abs (right[i]));
        trailTurns[(size_t) i] = 0.0f;
        trailHeard[(size_t) i] = 0.0f;
    }
}

void Compressor::endTrail (const ProcessContext& block) noexcept
{
    if (! trailing)
        return;

    // What went out, as its runner mixes it with the copy of what came in (DeviceRunner::mixWithDry()), unless it plays its key
    // whole.
    const auto wet = block.dry != nullptr && ! overridesMix() ? std::clamp (block.parameters[mix], 0.0f, 1.0f) : 1.0f;
    const auto channels = std::min (block.numChannels, 2);

    for (int i = 0; i < block.numSamples; ++i)
    {
        auto out = 0.0f;

        for (int channel = 0; channel < channels; ++channel)
        {
            const auto played = block.channels[channel][i];
            out = std::max (out, std::abs (wet < 1.0f ? wet * played + (1.0f - wet) * block.dry[channel][i] : played));
        }

        const auto turned = trailTurns[(size_t) i];
        trail.add (trailInputs[(size_t) i], out, std::max (0.0f, turned), std::max (0.0f, -turned), trailHeard[(size_t) i]);
    }

    trailing = false;
}

void Compressor::workOutTail (Mode shownMode, std::span<const float> values) noexcept
{
    // Seconds for a gain that moves by its time constant to come within a tenth of a decibel across a span of decibels.
    const auto settle = [] (float seconds, float span) { return seconds * std::log (std::max (1.0f, span / 0.1f)); };
    auto seconds = 0.0f;

    switch (shownMode)
    {
        case Mode::compress:
        {
            const auto slowRelease = values[release]
                                     * (choice<Character> (values, character, (int) std::size (characters)) == Character::opto
                                            ? opticalSlowdown + opticalMemorySlowdown
                                            : 1.0f);
            const auto slowest = 0.001f * std::max (values[attack], slowRelease);
            seconds = 0.001f * (values[levelHold] + values[lookahead]) + (float) rmsSeconds + settle (slowest, gains.getSpan());
            break;
        }
        case Mode::duck:
            seconds =
                0.001f * (values[hold] + std::max (duckShortestRelease, values[release]) + values[attack] + (float) keyPeakMilliseconds);
            break;
        case Mode::transient:
            seconds = settle (transientLongFall, -transientFloor) + 0.001f * (float) keyPeakMilliseconds;
            break;
    }

    tail.store (std::min (maxTailSeconds, seconds), std::memory_order_relaxed);
}

// What compress() works out once for a block, which its steps read for each sample.
struct Compressor::Compressing
{
    const ProcessContext& block;
    std::span<const float> values;
    int numChannels = 0;
    Character type = Character::clean;

    // What the detector hears, and through what.
    const float* const* heard = nullptr;
    int numHeard = 0;
    bool keyed = false;

    // Where its gains go, how its character hears, its cuts, the drive's colour and its Hold.
    float targetMakeup = 0.0f, targetInput = 0.0f;
    bool hearsAverage = false;
    dsp::FilterCoefficients lowCut {};
    bool cutsHigh = false;
    std::array<dsp::FilterCoefficients, 2> highCut {};
    float keyWanted = 0.0f; // 1 while it plays what it hears, to listen to
    float colourOf = 0.0f, even = 0.0f;
    dsp::FilterCoefficients dcBlocker {};
    int holdMilliseconds = 0;
    float knobShareWanted = 0.0f;

    // Whether the sound goes through the drive, and its curves (startDrive()).
    bool shaped = false, drivesRun = false;
    DriveCurve curve {}, nextCurve {};

    // The rest of the latency over the drive's, and whether the copy of what came in goes through the drive's filters.
    int rest = 0;
    bool turnsDry = false;
};

// What compress() works out once for a block: what its detector hears and through what, where its gains go, and their
// times.
Compressor::Compressing Compressor::startCompressing (const ProcessContext& block)
{
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);
    const auto type = choice<Character> (values, character, (int) std::size (characters));

    // What the detector hears: the track its sidechain listens to (its key), as it comes in, while one feeds it, as a keyed
    // compressor hears; else the sound itself as it comes in, after the input gain, which doesn't drive a key. Through the
    // key's low cut, as a bus compressor's sidechain high-pass keeps the bass from pumping it, and its high cut.
    const float* const* heard = block.channels;
    auto numHeard = numChannels;
    const auto keyed = block.sidechain != nullptr && block.numSidechainChannels > 0;

    if (keyed)
    {
        heard = block.sidechain;
        numHeard = std::min (block.numSidechainChannels, 2);
    }

    // A curve changed: what a level heard wants is worked out again, though the level heard is the same.
    if (gains.update (getCurve (values)))
        lastLevel = -1.0f;

    const auto targetMakeup = values[makeup] + (isOn (values, autoMakeup) ? getAutoMakeupDecibels (gains) : 0.0f);
    const auto targetInput = values[inputGain];
    const auto hearsAverage = type == Character::vca || type == Character::opto || type == Character::tube;
    const auto lowCut = getLowCut (values[keyLowCut]);
    const auto cutsHigh = values[keyHighCut] < highCutOff;
    const auto highCut = cutsHigh ? getHighCut (values[keyHighCut]) : std::array<dsp::FilterCoefficients, 2> {};
    const auto keyWanted = isPlayingKey() ? 1.0f : 0.0f;
    const auto colourOf = colourShares[(size_t) type];
    const auto even = evenShares[(size_t) type];
    setReductionTimes (values[attack], values[release]);

    // Its Hold: the detector hears the loudest level over the last so many milliseconds (none at 0, which plays as without).
    const auto holdMilliseconds =
        values[levelHold] > 0.0f ? std::clamp ((int) std::ceil (values[levelHold]), 1, mostLevelHoldMilliseconds) : 0;

    // Opto's slow stage, after its first half: slower still the longer it has held lately (read by Opto alone).
    if (type == Character::opto)
    {
        const auto slowRelease = values[release] * 0.001f * (opticalSlowdown + opticalMemorySlowdown * memory);
        opticalCoefficient = (float) std::exp (-1.0 / ((double) slowRelease * sampleRate));
    }

    // How far the drive's curve is in: the knob's share over its first tenth, or FET's and Tube's colour's over their first
    // 3 dB of reduction, the more of the two; the knob's glides, and the colour's follows how far it turns down, smoothly,
    // sample by sample, so that it plays the same however its blocks are cut.
    const auto knobShareWanted = std::clamp (values[drive] / curveFadeDrive, 0.0f, 1.0f);

    if (! makeupDecibels.isAimed())
        startGlides (values, targetMakeup);

    return { .block = block,
             .values = values,
             .numChannels = numChannels,
             .type = type,
             .heard = heard,
             .numHeard = numHeard,
             .keyed = keyed,
             .targetMakeup = targetMakeup,
             .targetInput = targetInput,
             .hearsAverage = hearsAverage,
             .lowCut = lowCut,
             .cutsHigh = cutsHigh,
             .highCut = highCut,
             .keyWanted = keyWanted,
             .colourOf = colourOf,
             .even = even,
             .dcBlocker = driveDcBlocker,
             .holdMilliseconds = holdMilliseconds,
             .knobShareWanted = knobShareWanted };
}

// Whether the sound goes through the drive, and which curves it plays.
void Compressor::startDrive (Compressing& compressing) noexcept
{
    const auto& values = compressing.values;
    const auto even = compressing.even;

    // Whether the sound goes through the drive: while its knob is up or the character has a colour of its own, whether or not
    // that colours the sound now (the straight line alone meanwhile), and until a drive turned off has faded out. Coming on,
    // it starts from silence, plays a while for what its filters start with to ring out (longer for a curve with an offset to
    // take out, unless the curve's share starts at none, so that the filter settles as it comes in), and is faded in; from a
    // reset, with silence in all of it, at once. Another curve, while the drive is heard, warms up beside the one playing,
    // on the same sound, and the sound fades from one to the other: it stays driven all through, and no offset comes in.
    const auto shaped = values[drive] > 0.0f || compressing.colourOf > 0.0f || driveAmount.value > 1.0e-4f;
    const auto drivesRun = shaped || driveBlend > 0.0f;

    if (drivesRun && ! drivesRan)
    {
        for (auto& each : drives)
            each.reset();

        for (auto& shaper : dryDrives)
            shaper.reset();

        driveWarm = 0;
        warmUp = getDriveWarmUp (even, curveShare);
        playingEven = even;
        changesCurve = false;
    }

    if (isFresh)
    {
        driveBlend = shaped ? 1.0f : 0.0f;
        playingEven = even;
        warmUp = getDriveWarmUp (even, curveShare);
        driveWarm = warmUp;
        changesCurve = false;
    }

    drivesRan = drivesRun;

    // A curve still warming that is no longer wanted is dropped; one fading in fades in whole, and another is warmed after.
    if (changesCurve && nextBlend <= 0.0f && ! juce::exactlyEqual (even, nextEven))
        changesCurve = false;

    if (! juce::exactlyEqual (even, playingEven) && ! changesCurve)
    {
        if (driveBlend > 0.0f)
        {
            for (auto& each : nextDrives)
                each.reset();

            nextEven = even;
            nextWarm = 0;
            nextWarmUp = getDriveWarmUp (even, curveShare);
            nextBlend = 0.0f;
            changesCurve = true;
        }
        else
        {
            // Not heard: its averaging starts again, its offset's filter from nothing, and its warm-up from the start.
            for (auto& each : drives)
            {
                each.bent.restartAveraging();
                each.dcBlocker.reset();
            }

            playingEven = even;
            driveWarm = 0;
            warmUp = getDriveWarmUp (even, curveShare);
        }
    }

    compressing.shaped = shaped;
    compressing.drivesRun = drivesRun;
    compressing.curve = DriveCurve { playingEven };
    compressing.nextCurve = DriveCurve { nextEven };
}

// The per-sample steps of compress() below are forced inline, each reading what it needs of the block's working state into
// locals before it stores anything, so that the loop does no more a sample than one function would.

// The level its detector hears in a sample, through its cuts, as its character's ear hears it, held over its Hold; and what
// it heard on each channel, to listen to.
forcedinline float Compressor::hear (const Compressing& compressing, int i, std::array<float, 2>& key) noexcept
{
    const auto* const* heard = compressing.heard;
    const auto numHeard = compressing.numHeard;
    const auto keyed = compressing.keyed, cutsHigh = compressing.cutsHigh, hearsAverage = compressing.hearsAverage;
    const auto& lowCut = compressing.lowCut;
    const auto& highCut = compressing.highCut;
    const auto holdMilliseconds = compressing.holdMilliseconds;
    const auto input = lastInput;

    // What it hears, through its cuts.
    auto peak = 0.0f, squares = 0.0f;

    for (int channel = 0; channel < numHeard; ++channel)
    {
        auto& cut = highCuts[(size_t) channel];
        auto x = lowCuts[(size_t) channel].process (keyed ? soundOf (heard[channel][i]) : heard[channel][i] * input, lowCut);

        if (cutsHigh)
            x = cut[1].process (cut[0].process (x, highCut[0]), highCut[1]);

        key[(size_t) channel] = x;
        peak = std::max (peak, std::abs (x));
        squares = std::max (squares, x * x);
    }

    // An average ear hears the mean square, as loud as a sine's peak is for a steady sine (twice its mean square).
    auto level = peak;

    if (hearsAverage)
    {
        meanSquare += (squares - meanSquare) * rmsSmoothing;
        level = std::sqrt (2.0f * meanSquare);
    }

    // Held: the loudest it heard over the Hold, as Duck's ear holds its key's, so that its reduction stays down that long
    // after a peak, and a curve that gates stays open that long after the sound falls under it.
    if (const auto held = levelPeak.process (level, std::max (1, holdMilliseconds)); holdMilliseconds > 0)
        level = held;

    return level;
}

// How far it turns a level heard down (below 0, up): as far as its curve wants, through its attack and release.
forcedinline float Compressor::reduce (const Compressing& compressing, float level) noexcept
{
    const auto isOpto = compressing.type == Character::opto;

    // How far its curve turns the level down (below 0, up), worked out again only when the level changes.
    if (! juce::exactlyEqual (level, lastLevel))
    {
        lastLevel = level;
        lastWanted = -gains.getDecibels (level);
    }

    const auto wanted = lastWanted;
    const auto previous = reduction.getValue();
    auto amount = reduction.process (wanted);

    // Opto lets go of a reduction at the release set for the first half of the way, as the LA-2A's cell does in its first
    // 60 ms, then slowly.
    if (isOpto)
    {
        if (amount >= previous)
            releaseStart = amount; // gripping, or holding: where a release would start from
        else if (previous > 0.0f && previous < 0.5f * releaseStart)
            amount = wanted + (previous - wanted) * opticalCoefficient;

        reduction.reset (amount);
        const auto holds = amount > memoryHold;
        memory += ((holds ? 1.0f : 0.0f) - memory) * (holds ? memoryRise : memoryFall);
    }

    return amount;
}

// The gain for a sample: its makeup gliding, and the gain its reduction and makeup make (and the makeup's own, which it
// leaves in makeupGain).
forcedinline float Compressor::turnGain (const Compressing& compressing, float amount) noexcept
{
    makeupDecibels.step (compressing.targetMakeup, makeupSmoothing);

    if (const auto gainDecibels = makeupDecibels.value - amount; ! juce::exactlyEqual (gainDecibels, lastGainDecibels))
    {
        lastGainDecibels = gainDecibels;
        lastGain = dsp::fastDecibelsToGain (gainDecibels);
    }

    if (! juce::exactlyEqual (makeupDecibels.value, lastMakeupDecibels))
    {
        lastMakeupDecibels = makeupDecibels.value;
        makeupGain = dsp::fastDecibelsToGain (makeupDecibels.value);
    }

    return lastGain;
}

// What each mode turns the sample going out by, from its gain, makeup and reduction; and its drive gliding.
forcedinline Compressor::Turned Compressor::turnGains (const Compressing& compressing, float gain, float makeupNow, float amount) noexcept
{
    driveAmount.step (compressing.values[drive], makeupSmoothing);

    // The gain for the sound as late as the Look-Ahead leaves it, the place it is read from gliding to where the Look-Ahead
    // puts it; and as late, its reduction, which FET's and Tube's colour follows, and its makeup, which the drive takes off
    // and puts back, so that each is the one worked out for the sound it turns.
    // Duck's gain is the one it had, held, for samples Duck owns that are still on their way, which it turns as they leave
    // the drive's delay (route()).
    const auto turned = route (true, gain, makeupNow, amount, duckGain);
    colourAmount += (std::max (0.0f, turned.amount) - colourAmount) * makeupSmoothing;
    return turned;
}

// The drive a sample on: how hard it drives, how far its curve is in, and how far it is faded in, and another curve faded to.
forcedinline void Compressor::moveDrive (const Compressing& compressing) noexcept
{
    const auto colourOf = compressing.colourOf, knobShareWanted = compressing.knobShareWanted;
    const auto drivesRun = compressing.drivesRun, shaped = compressing.shaped;

    // The drive: the knob's, and FET's and Tube's colour's as far as they turn down.
    const auto colouring = std::min (1.0f, colourAmount / colourReduction);
    const auto drivenBy = std::min (1.0f, driveAmount.value + colourOf * colouring);

    if (! juce::exactlyEqual (drivenBy, lastDriveAmount))
    {
        lastDriveAmount = drivenBy;
        driveGain = dsp::fastDecibelsToGain (drivenBy * mostDrive);
    }

    knobShare.stepAndRest (knobShareWanted, makeupSmoothing, 1.0e-6f);

    curveShare = colourOf > 0.0f ? std::max (knobShare.value, std::min (1.0f, colourAmount / colourCurveReduction)) : knobShare.value;

    // Faded in once it has warmed up; and another curve, once it has, faded to.
    driveWarm = std::min (driveWarm + (drivesRun ? 1 : 0), warmUp);
    const auto blendTarget = shaped && driveWarm >= warmUp ? 1.0f : 0.0f;
    driveBlend += std::clamp (blendTarget - driveBlend, -driveBlendStep, driveBlendStep);

    if (changesCurve)
    {
        nextWarm = std::min (nextWarm + 1, nextWarmUp);

        if (nextWarm >= nextWarmUp)
            nextBlend = std::min (1.0f, nextBlend + driveBlendStep);
    }
}

// Each channel's sample, turned: the sound, turned down and driven into its curve (the makeup after it), then by Duck's gain;
// or what it hears, to listen to, faded in and out; and the copy of what came in, as late, the same way. What it reads of the
// working state and of the compressor, which nothing here changes, is read before the first sample it stores.
forcedinline void Compressor::playChannels (const Compressing& compressing, int i, float input, const Turned& turned,
                                            const std::array<float, 2>& key) noexcept
{
    auto* const* channels = compressing.block.channels;
    auto* const* dry = compressing.block.dry;
    const auto numChannels = compressing.numChannels, numHeard = compressing.numHeard;
    const auto rest = compressing.rest;
    const auto drivesRun = compressing.drivesRun, turnsDry = compressing.turnsDry;
    const auto curve = compressing.curve, nextCurve = compressing.nextCurve;
    const auto& dcBlocker = compressing.dcBlocker;
    const auto drivenGain = driveGain, share = curveShare, blend = driveBlend, toNext = nextBlend;
    const auto heardShare = keyShare;
    const auto playingBlocks = playingEven > 0.0f, nextBlocks = nextEven > 0.0f, warmsNext = changesCurve;
    const auto keyLatency = latency, drivesLatency = driveLatency;
    const auto gain = turned.curve;
    const auto lateMakeup = turned.makeup;
    const auto duckedBefore = turned.duck;

    for (int channel = 0; channel < numChannels; ++channel)
    {
        // The sound, as late as the rest of the latency, turned down, and as late again as the drive plays it.
        const auto c = (size_t) channel;
        auto in = channels[channel][i] * input;

        if (rest > 0)
        {
            soundDelays[c].push (in);
            in = soundDelays[c].read (rest);
        }

        const auto turnedDown = in * gain;
        undriven[c].push (turnedDown);
        auto sound = undriven[c].read (drivesLatency);

        if (drivesRun)
        {
            // Without the makeup, into the curve and back out at the level it came in at, as far as the drive has faded
            // the curve in; then the makeup. While nothing drives it, the straight line alone, through the same filters.
            const auto plain = turnedDown / lateMakeup;
            auto y = drives[c].play (plain, drivenGain, curve, share, dcBlocker, playingBlocks);

            if (warmsNext)
                y += toNext * (nextDrives[c].play (plain, drivenGain, nextCurve, share, dcBlocker, nextBlocks) - y);

            sound += blend * (y * lateMakeup - sound);
        }

        sound *= duckedBefore;

        // What it hears, as late, to listen to.
        keyDelays[c].push (key[(size_t) std::min (channel, numHeard - 1)]);
        channels[channel][i] = sound + heardShare * (keyDelays[c].read (keyLatency) - sound);

        // The copy of what came in, as late, the same way; and turned as the drive's filters turn the sound.
        if (dry != nullptr)
        {
            auto& came = dry[channel][i];
            auto early = came;

            if (rest > 0)
            {
                dryRests[c].push (early);
                early = dryRests[c].read (rest);
            }

            dryDelays[c].push (early);
            auto late = dryDelays[c].read (drivesLatency);

            if (turnsDry)
                late += blend * (dryDrives[c].process (early, dsp::StraightCurve {}) - late);

            came = late;
        }
    }
}

// A stretch of each channel's samples, as playChannels() plays them while the drive plays no part (playing as it would at
// rest: none of it heard, none fading in or out, no other curve warming): the sound, turned down, as late as the drive would
// play it, then by Duck's gain; or what it hears, to listen to; and the copy of what came in, as late. A channel at a time,
// each sample by the gains the stretch worked out for it (Stretch), which is what playChannels() would do sample by sample.
void Compressor::playUndriven (const Compressing& compressing, int start, int length) noexcept
{
    const auto rest = compressing.rest, numHeard = compressing.numHeard;
    const auto keyLatency = latency, drivesLatency = driveLatency;

    for (int channel = 0; channel < compressing.numChannels; ++channel)
    {
        const auto c = (size_t) channel;
        auto* samples = compressing.block.channels[channel] + start;
        auto& soundDelay = soundDelays[c];
        auto& undrivenDelay = undriven[c];
        auto& keyDelay = keyDelays[c];
        const auto heardChannel = (size_t) std::min (channel, numHeard - 1);

        for (int k = 0; k < length; ++k)
        {
            const auto at = (size_t) k;
            auto in = samples[k] * stretch.inputs[at];

            if (rest > 0)
            {
                soundDelay.push (in);
                in = soundDelay.read (rest);
            }

            undrivenDelay.push (in * stretch.curves[at]);
            const auto sound = undrivenDelay.read (drivesLatency) * stretch.ducks[at];
            keyDelay.push (stretch.keys[at][heardChannel]);
            samples[k] = sound + stretch.keyShares[at] * (keyDelay.read (keyLatency) - sound);
        }

        if (compressing.block.dry != nullptr)
        {
            auto* came = compressing.block.dry[channel] + start;
            auto& dryRest = dryRests[c];
            auto& dryDelay = dryDelays[c];

            for (int k = 0; k < length; ++k)
            {
                auto early = came[k];

                if (rest > 0)
                {
                    dryRest.push (early);
                    early = dryRest.read (rest);
                }

                dryDelay.push (early);
                came[k] = dryDelay.read (drivesLatency);
            }
        }
    }
}

void Compressor::compress (const ProcessContext& block)
{
    auto compressing = startCompressing (block);
    startDrive (compressing);

    // The sound, after the input gain, goes through a delay for the rest of the latency over the drive's (its Look-Ahead, or
    // Duck's look-ahead while automation has it compress), and is turned by the gain the detector worked out as many samples
    // after it less the Look-Ahead: so that the gain is down as a peak the detector heard ahead plays. The copy of what came in
    // for the mix goes through the same delay, then through filters like the drive's with the sound, while the drive plays,
    // so that they are ready whenever the mix leaves 100 %.
    compressing.rest = latency - driveLatency;
    const auto ahead = std::clamp ((int) std::lround (compressing.values[lookahead] * 0.001 * sampleRate), 0, compressing.rest);
    const auto targetLate = (float) (compressing.rest - ahead);

    if (curveLate < 0.0f)
        curveLate = targetLate;

    curveTarget = targetLate;
    compressing.turnsDry = block.dry != nullptr && compressing.drivesRun;
    const auto targetInput = compressing.targetInput, keyWanted = compressing.keyWanted;
    const auto numSamples = block.numSamples;

    // The gain is worked out again only when it changes (docs/archive/performance-audit.md, A5), and its decibels, as each
    // mode's every sample, by the fast maths (dsp/FastMath.h): within 1.2e-5 dB, a gain within a thousandth of a percent.
    auto loudestPeak = 0.0f, most = 0.0f, least = 0.0f;

    // The drive at rest all through the block: not playing nor fading, no other curve warming, no colour of the character's,
    // and its knob's share where it is set, so that each of moveDrive()'s steps would leave everything as it is (the share
    // rests on its target), but for how far the curve is in, the knob's share, and how long it has warmed, which it would set
    // at the first step and keep: set here instead. The sound then plays as playChannels() plays it undriven
    // (playUndriven()). How hard it would drive needn't rest: a drive faded out glides towards 0 and stops just short of
    // it (its last step too small to be a float), and what it gives, driveGain, is read only by the drive playing, once
    // moveDrive() has worked it out again from that sample's drive (by an exact compare with the one it was worked out for).
    const auto driveRests = ! compressing.drivesRun && ! changesCurve && compressing.colourOf <= 0.0f
                            && juce::exactlyEqual (knobShare.value, compressing.knobShareWanted);

    if (driveRests)
    {
        curveShare = knobShare.value;
        driveWarm = std::min (driveWarm, warmUp);
    }

    // A stretch at a time, each step over all of its samples (Stretch).
    for (int start = 0; start < numSamples; start += stretchLength)
    {
        const auto length = std::min (stretchLength, numSamples - start);

        // The input gain, gliding to where it is set; and the level the detector hears.
        for (int k = 0; k < length; ++k)
        {
            inputDecibels.step (targetInput, makeupSmoothing);

            if (! juce::exactlyEqual (inputDecibels.value, lastInputDecibels))
            {
                lastInputDecibels = inputDecibels.value;
                lastInput = dsp::fastDecibelsToGain (inputDecibels.value);
            }

            stretch.inputs[(size_t) k] = lastInput;
            stretch.keys[(size_t) k] = {};
            stretch.levels[(size_t) k] = hear (compressing, start + k, stretch.keys[(size_t) k]);
        }

        // How far it turns each down, and the gain that makes.
        for (int k = 0; k < length; ++k)
            stretch.amounts[(size_t) k] = reduce (compressing, stretch.levels[(size_t) k]);

        for (int k = 0; k < length; ++k)
        {
            stretch.gains[(size_t) k] = turnGain (compressing, stretch.amounts[(size_t) k]);
            stretch.makeups[(size_t) k] = makeupGain;
        }

        if (driveRests)
        {
            // The gains each sample is turned by, then each channel's stretch by them.
            for (int k = 0; k < length; ++k)
            {
                const auto i = start + k;
                const auto level = stretch.levels[(size_t) k], amount = stretch.amounts[(size_t) k];
                const auto turned = turnGains (compressing, stretch.gains[(size_t) k], stretch.makeups[(size_t) k], amount);
                keyShare += std::clamp (keyWanted - keyShare, -keyStep, keyStep);
                stretch.curves[(size_t) k] = turned.curve;
                stretch.ducks[(size_t) k] = turned.duck;
                stretch.keyShares[(size_t) k] = keyShare;
                loudestPeak = std::max (loudestPeak, level);
                most = std::max (most, amount);
                least = std::min (least, amount);
                note (i, amount, level);
            }

            playUndriven (compressing, start, length);
            continue;
        }

        for (int k = 0; k < length; ++k)
        {
            const auto i = start + k;
            const auto level = stretch.levels[(size_t) k], amount = stretch.amounts[(size_t) k];
            const auto turned = turnGains (compressing, stretch.gains[(size_t) k], stretch.makeups[(size_t) k], amount);

            // The sound, turned down and driven into its curve (the makeup after it); or what it hears, to listen to, faded
            // in and out.
            keyShare += std::clamp (keyWanted - keyShare, -keyStep, keyStep);

            moveDrive (compressing);
            playChannels (compressing, i, stretch.inputs[(size_t) k], turned, stretch.keys[(size_t) k]);

            // Faded to the other curve whole: it plays on.
            if (changesCurve && nextBlend >= 1.0f)
            {
                std::swap (drives, nextDrives);
                playingEven = nextEven;
                compressing.curve.even = nextEven;
                changesCurve = false;
                nextBlend = 0.0f;
            }

            loudestPeak = std::max (loudestPeak, level);
            most = std::max (most, amount);
            least = std::min (least, amount);
            note (i, amount, level);
        }
    }

    levelMeter.raise (dsp::gainToDecibels (loudestPeak));
    reductionMeter.raise (most);
    boostMeter.raise (-least);
    gainReduction.push (most);
}

void Compressor::duck (const ProcessContext& block)
{
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    // What the detector hears: the key, the track the sidechain listens to, else the sound itself, as each comes in.
    const float* const* heard = block.channels;
    auto numHeard = numChannels;

    if (block.sidechain != nullptr && block.numSidechainChannels > 0)
    {
        heard = block.sidechain;
        numHeard = std::min (block.numSidechainChannels, 2);
    }

    const auto lowCut = getLowCut (values[keyLowCut]);
    const auto cutsHigh = values[keyHighCut] < highCutOff;
    const auto highCut = cutsHigh ? getHighCut (values[keyHighCut]) : std::array<dsp::FilterCoefficients, 2> {};
    const auto keyWanted = isPlayingKey() ? 1.0f : 0.0f;

    // The whole depth over the attack, a straight line in decibels (at once without one); held at least the hold from a hit;
    // then back over the release, its way bent by the release curve.
    const auto mostDucked = std::max (0.0f, values[depth]);
    const auto attackSamples = (double) values[attack] * 0.001 * sampleRate;
    const auto attackStep = attackSamples >= 1.0 ? (float) (mostDucked / attackSamples) : mostDucked;

    // Looking ahead: the gain worked out from the key now turns the sound that comes this much later, by the attack, or by the
    // whole look-ahead if the attack is longer, so that it is down as the hit plays; its hold, counted from the key's hit, is
    // as much longer, and it lets go only once the key has been under its threshold as long, so that in what is heard it
    // still holds from the hit and while the key is over.
    // (Prepared to compress, a mode that automation changed, it doesn't look ahead: its sound and its gain as late alike.)
    const auto ahead = std::clamp ((int) std::ceil (attackSamples), 0, preparedMode == Mode::duck ? latency : 0);
    const auto gainLate = latency - ahead;
    const auto rest = latency - driveLatency; // what the sound is late by after the drive's own delay
    duckLate = gainLate;
    curveTarget = -1.0f; // Compress's and Transient's read place stays where it was: what they own on its way is read there
    const auto shortestRelease = std::max (duckShortestRelease, values[release]);
    const auto holdSamples =
        (int) std::min ((double) mostSinceHit, std::max (0.0, (double) values[hold] * 0.001 * sampleRate) + (double) ahead);
    const auto releaseStep = 1.0 / std::max (1.0, (double) shortestRelease * 0.001 * sampleRate);
    const auto curve = (double) juce::jlimit (-1.0f, 1.0f, values[releaseCurve]);
    const auto thresholdDecibels = values[Compressor::threshold];

    // Compress's drive starts again, from silence, when it compresses again.
    drivesRan = false;
    driveBlend = 0.0f;
    changesCurve = false;
    nextBlend = 0.0f;
    auto loudestKey = 0.0f, most = 0.0f;

    for (int i = 0; i < block.numSamples; ++i)
    {
        // The key, through its cuts, and its loudest over the last few milliseconds.
        auto peak = 0.0f;
        std::array<float, 2> key {};

        for (int channel = 0; channel < numHeard; ++channel)
        {
            auto& cut = highCuts[(size_t) channel];
            auto x = lowCuts[(size_t) channel].process (soundOf (heard[channel][i]), lowCut);

            if (cutsHigh)
                x = cut[1].process (cut[0].process (x, highCut[0]), highCut[1]);

            key[(size_t) channel] = x;
            peak = std::max (peak, std::abs (x));
        }

        if (const auto level = keyPeak.process (peak, keyPeakMilliseconds); ! juce::exactlyEqual (level, lastKeyPeak))
        {
            lastKeyPeak = level;
            keyDecibels = dsp::fastGainToDecibels (level);
        }

        // How far it wants the sound down: the whole depth 6 dB over the threshold, a share of it less far over. A hit is
        // the key rising over the threshold.
        const auto over = keyDecibels > thresholdDecibels;
        const auto wanted = over ? mostDucked * std::min (1.0f, (keyDecibels - thresholdDecibels) / duckKnee) : 0.0f;

        if (over && ! wasOver)
        {
            sinceHit = 0;
            releasing = false;
        }

        wasOver = over;
        sinceUnder = over ? 0 : std::min (sinceUnder + 1, mostSinceHit);

        if (wanted > ducked)
        {
            // Gripping, from where it is.
            ducked = std::min (wanted, ducked + attackStep);
            releasing = false;
        }
        else if (! releasing && ! over && sinceUnder > ahead && ducked > 0.0f && sinceHit >= holdSamples)
        {
            // Held long enough, and the key under the threshold: letting go, from where it is.
            releasing = true;
            releaseFrom = ducked;
            releaseAlong = 0.0;
        }

        if (releasing)
        {
            releaseAlong = std::min (1.0, releaseAlong + releaseStep);
            ducked = releaseFrom * (float) (1.0 - dsp::getEasedProgress (releaseAlong, curve));

            if (releaseAlong >= 1.0)
            {
                releasing = false;
                ducked = 0.0f;
            }
        }

        sinceHit = std::min (sinceHit + 1, mostSinceHit);

        if (! juce::exactlyEqual (ducked, lastDucked))
        {
            lastDucked = ducked;
            duckGain = dsp::fastDecibelsToGain (-ducked);
        }

        // The sound, turned down, as late as the look-ahead; or what it hears, to listen to, as late, faded in and out.
        keyShare += std::clamp (keyWanted - keyShare, -keyStep, keyStep);
        // Its gain for what it owns as it leaves the drive's delay; and Compress's or Transient's, the one they had, held, for
        // what they own still on its way, as it leaves the first (route()).
        const auto turned = route (false, lastGain, makeupGain, reduction.getValue(), duckGain);
        const auto gain = turned.duck;
        const auto curvedBefore = turned.curve;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            // The sound through the delays Compress sends it through, one for the rest of the latency and then the drive's, so
            // that a change of mode plays on what is on its way through them: nothing lost, nothing played again.
            const auto c = (size_t) channel;
            auto sound = block.channels[channel][i];

            if (rest > 0)
            {
                soundDelays[c].push (sound);
                sound = soundDelays[c].read (rest);
            }

            sound *= curvedBefore;
            undriven[c].push (sound);
            sound = undriven[c].read (driveLatency);

            keyDelays[c].push (key[(size_t) std::min (channel, numHeard - 1)]);
            const auto keyHeard = keyDelays[c].read (latency);
            const auto turnedDown = sound * gain;
            block.channels[channel][i] = turnedDown + keyShare * (keyHeard - turnedDown);

            // The copy of what came in for the mix, as late as the sound and the same way (as Compress sends it), so that a
            // change of mode plays on what is on its way.
            if (block.dry != nullptr)
            {
                auto& came = block.dry[channel][i];
                auto late = came;

                if (rest > 0)
                {
                    dryRests[c].push (late);
                    late = dryRests[c].read (rest);
                }

                dryDelays[c].push (late);
                came = dryDelays[c].read (driveLatency);
            }
        }

        loudestKey = std::max (loudestKey, lastKeyPeak);
        most = std::max (most, ducked);
        note (i, ducked, lastKeyPeak);
    }

    levelMeter.raise (dsp::gainToDecibels (loudestKey));
    reductionMeter.raise (most);
    gainReduction.push (most);
    colourAmount = 0.0f; // Compress's colour, which nothing turned down for
}

void Compressor::shapeTransients (const ProcessContext& block)
{
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (numChannels <= 0)
        return;

    // It hears its own sound, through the key's low cut, never a key; and turns both channels alike by its punch over the
    // attack and its sustain over what follows it, each part of 12 dB or more giving the whole amount, and its makeup.
    const auto lowCut = getLowCut (values[keyLowCut]);
    setFollowerTimes (values[speed]);
    const auto targetMakeup = values[makeup];
    const auto punchDecibels = std::clamp (values[punch], -1.0f, 1.0f) * mostPunch;
    const auto sustainDecibels = std::clamp (values[sustain], -1.0f, 1.0f) * mostSustain;
    const auto keyWanted = isPlayingKey() ? 1.0f : 0.0f;
    const auto rest = latency - driveLatency; // its sound as late as Compress's, with no look-ahead

    if (curveLate < 0.0f)
        curveLate = (float) rest;

    curveTarget = (float) rest;
    const auto share = [] (float part) { return std::clamp ((part - transientUnheard) / (transientWhole - transientUnheard), 0.0f, 1.0f); };

    if (! makeupDecibels.isAimed())
        startGlides (values, targetMakeup);

    // Compress's drive starts again, from silence, when it compresses again.
    drivesRan = false;
    driveBlend = 0.0f;
    changesCurve = false;
    nextBlend = 0.0f;
    colourAmount = 0.0f;

    const auto* left = block.channels[0];
    const auto* right = numChannels > 1 ? block.channels[1] : left;
    auto loudest = transientFloor, most = 0.0f, least = 0.0f;

    for (int i = 0; i < block.numSamples; ++i)
    {
        hearTransients (left[i], right[i], lowCut);

        // The attack: how far the fast follower is over the slow one, while a hit rises; what follows it: how far the long
        // follower is over the short one, after a hit has passed. Both nothing on a steady sound, at any level.
        const auto attackPart = fastFollower.getValue() - slowFollower.getValue();
        const auto sustainPart = longFollower.getValue() - shortFollower.getValue();
        const auto wanted =
            std::clamp (punchDecibels * share (attackPart) + sustainDecibels * share (sustainPart), -transientMost, transientMost);
        transientDecibels += (wanted - transientDecibels) * transientGlide;
        makeupDecibels.step (targetMakeup, makeupSmoothing);

        if (const auto gainDecibels = makeupDecibels.value + transientDecibels; ! juce::exactlyEqual (gainDecibels, lastGainDecibels))
        {
            lastGainDecibels = gainDecibels;
            lastGain = dsp::fastDecibelsToGain (gainDecibels);
        }

        if (! juce::exactlyEqual (makeupDecibels.value, lastMakeupDecibels))
        {
            lastMakeupDecibels = makeupDecibels.value;
            makeupGain = dsp::fastDecibelsToGain (makeupDecibels.value);
        }

        // As late as Compress turns its sound, the place it is read from gliding there from Compress's; and Duck's gain, held,
        // for what Duck owns still on its way, as it leaves the drive's delay (route()).
        const auto turned = route (true, lastGain, makeupGain, 0.0f, duckGain);
        const auto gain = turned.curve;
        const auto duckedBefore = turned.duck;
        keyShare += std::clamp (keyWanted - keyShare, -keyStep, keyStep);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto c = (size_t) channel;
            auto sound = block.channels[channel][i];

            if (rest > 0)
            {
                soundDelays[c].push (sound);
                sound = soundDelays[c].read (rest);
            }

            undriven[c].push (sound * gain);
            sound = undriven[c].read (driveLatency) * duckedBefore;
            keyDelays[c].push (transientHeard[c]);
            block.channels[channel][i] = sound + keyShare * (keyDelays[c].read (latency) - sound);

            // The copy of what came in for the mix, as late as the sound and the same way.
            if (block.dry != nullptr)
            {
                auto& came = block.dry[channel][i];
                auto late = came;

                if (rest > 0)
                {
                    dryRests[c].push (late);
                    late = dryRests[c].read (rest);
                }

                dryDelays[c].push (late);
                came = dryDelays[c].read (driveLatency);
            }
        }

        loudest = std::max (loudest, transientLevel);
        most = std::max (most, -transientDecibels);
        least = std::min (least, -transientDecibels);
        note (i, -transientDecibels, transientHeld);
    }

    levelMeter.raise (loudest);
    reductionMeter.raise (most);
    boostMeter.raise (-least);
    gainReduction.push (most);
}
} // namespace phazite::devices
