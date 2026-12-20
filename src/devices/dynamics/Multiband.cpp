// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Multiband.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-curves.h>
#include <PhaziteText/devices-multiband.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::multiband;

    constexpr std::string_view slopes[] = { words::slopes::db12, words::slopes::db24 };
    constexpr std::string_view slopeIDs[] = { "12 dB", "24 dB" }; // the names saved in projects
    constexpr std::string_view modes[] = { words::modes::on, words::modes::noCompression, words::modes::bypass };
    constexpr std::string_view modeIDs[] = { "On", "Comp Off", "Off" }; // the names saved in projects
    constexpr std::string_view detections[] = { words::detections::peak, words::detections::rms };
    constexpr std::string_view detectionIDs[] = { "Peak", "RMS" }; // the names saved in projects
    constexpr std::string_view curveShapes[] = { "1", "2", "3", "4", "5", "6", "7", "8" };

    constexpr ParameterInfo makeChoice (std::string_view id, std::string_view name, std::span<const std::string_view> choices,
                                        std::span<const std::string_view> choiceIDs, float defaultValue)
    {
        return { .id = id,
                 .name = name,
                 .minimum = 0.0f,
                 .maximum = (float) choices.size() - 1.0f,
                 .defaultValue = defaultValue,
                 .unit = Unit::choice,
                 .choices = choices,
                 .choiceIDs = choiceIDs };
    }

    constexpr ParameterInfo makeTime (std::string_view id, std::string_view name, float maximum, float defaultValue, float midpoint)
    {
        return { .id = id,
                 .name = name,
                 .minimum = 0.0f,
                 .maximum = maximum,
                 .defaultValue = defaultValue,
                 .unit = Unit::milliseconds,
                 .midpoint = midpoint };
    }

    constexpr ParameterInfo makeDecibels (std::string_view id, std::string_view name, float minimum, float maximum)
    {
        return { .id = id, .name = name, .minimum = minimum, .maximum = maximum, .defaultValue = 0.0f, .unit = Unit::decibels };
    }

    constexpr ParameterInfo makeBipolar (std::string_view id, std::string_view name)
    {
        return { .id = id, .name = name, .minimum = -1.0f, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::percent };
    }

    constexpr ParameterInfo makeToggle (std::string_view id, std::string_view name)
    {
        return { .id = id, .name = name, .maximum = 1.0f, .unit = Unit::toggle };
    }

    // A description with what it does, as its control's tooltip says it (ParameterInfo::help).
    constexpr ParameterInfo withHelp (ParameterInfo info, std::string_view help)
    {
        info.help = help;
        return info;
    }

    // Each point's parameters' names ("Point 1 X").
    namespace curveTexts = ::phazite::text::devices::curves;
    constexpr std::string_view pointFieldNames[] = { curveTexts::fields::x, curveTexts::fields::y, curveTexts::fields::tension,
                                                     curveTexts::fields::type };
    constexpr auto pointNames = curves::makePointNames (curveTexts::pointField_text, pointFieldNames);

    constexpr std::string_view getPointName (int point, int field) noexcept
    {
        return pointNames[(std::size_t) (point * (int) curves::pointFields + field)].view();
    }

    // Each band's name, its fields' names in Multiband::BandField's order before its curve's points, and the names of a band's
    // parameters: "Low Mode", and its curve's points' ("Low Point 1 X").
    constexpr std::string_view bandNames[] = { words::bands::low, words::bands::mid, words::bands::high, words::bands::master };
    constexpr std::string_view fieldNames[] = { words::fields::mode,         words::fields::stereo,    words::fields::pre,
                                                words::fields::post,         words::fields::attack,    words::fields::release,
                                                words::fields::release2,     words::fields::sustain,   words::fields::curve,
                                                words::fields::releaseCurve, words::fields::detection, words::fields::saturation,
                                                words::fields::ceiling,      words::fields::key,       words::fields::points };
    static_assert (std::size (bandNames) == Multiband::numBands && std::size (fieldNames) == Multiband::points + 1);

    consteval auto makeBandFieldNames()
    {
        const FixedPattern pattern { words::bandField_text };
        std::array<FixedText, (size_t) Multiband::numBands * Multiband::bandFields> made {};

        for (int band = 0; band < Multiband::numBands; ++band)
        {
            for (int field = 0; field < Multiband::bandFields; ++field)
            {
                const auto point = field - Multiband::points - 1; // past the count, the curve's points' fields in turn
                const auto own = point < 0 ? fieldNames[field] : getPointName (point / curves::pointFields, point % curves::pointFields);
                made[(size_t) (band * Multiband::bandFields + field)] =
                    pattern.fill ({ { .name = "band", .text = bandNames[band] }, { .name = "field", .text = own } });
            }
        }

        return made;
    }

    constexpr auto bandFieldNames = makeBandFieldNames();

    constexpr std::string_view getBandFieldName (int band, int field)
    {
        return bandFieldNames[(size_t) (band * Multiband::bandFields + field)].view();
    }

    // A point of a band's curve, at its place among the band's fields (Multiband::BandField), from its band's prefix and number: at
    // first the curve is a limiter at 0 dB, as Maximus's default is: up the diagonal to 0 dB (curves::axisForDecibels (0.0f)),
    // then level to the end.
    constexpr float zeroDecibels = -curves::bottomDecibels / (curves::topDecibels - curves::bottomDecibels);
#define PHAZITE_MULTIBAND_POINT(band, number, n, x, y)                                                                                     \
    { curves::getPointPlace (Multiband::points, n - 1, curves::pointX),                                                                    \
      { .id = band "Point" #n "X",                                                                                                         \
        .name = getBandFieldName (number, curves::getPointPlace (Multiband::points, n - 1, curves::pointX)),                               \
        .defaultValue = x,                                                                                                                 \
        .unit = Unit::percent } },                                                                                                         \
        { curves::getPointPlace (Multiband::points, n - 1, curves::pointY),                                                                \
          { .id = band "Point" #n "Y",                                                                                                     \
            .name = getBandFieldName (number, curves::getPointPlace (Multiband::points, n - 1, curves::pointY)),                           \
            .defaultValue = y,                                                                                                             \
            .unit = Unit::percent } },                                                                                                     \
        { curves::getPointPlace (Multiband::points, n - 1, curves::pointTension),                                                          \
          makeBipolar (band "Point" #n "Tension",                                                                                          \
                       getBandFieldName (number, curves::getPointPlace (Multiband::points, n - 1, curves::pointTension))) },               \
    {                                                                                                                                      \
        curves::getPointPlace (Multiband::points, n - 1, curves::pointType),                                                               \
            makeChoice (band "Point" #n "Type",                                                                                            \
                        getBandFieldName (number, curves::getPointPlace (Multiband::points, n - 1, curves::pointType)),                    \
                        curves::pointTypeNames, curves::pointTypeIDs, 0.0f)                                                                \
    }

    // A band's parameters, each at its place among the band's fields (Multiband::BandField). The master looks ahead by its
    // attack, so it starts quicker.
#define PHAZITE_MULTIBAND_BAND(band, number, attackDefault)                                                                                \
    { { Multiband::mode, makeChoice (band "Mode", getBandFieldName (number, Multiband::mode), modes, modeIDs, 0.0f) },                     \
      { Multiband::stereo, makeBipolar (band "Stereo", getBandFieldName (number, Multiband::stereo)) },                                    \
      { Multiband::pre, makeDecibels (band "Pre", getBandFieldName (number, Multiband::pre), -24.0f, 24.0f) },                             \
      { Multiband::post, makeDecibels (band "Post", getBandFieldName (number, Multiband::post), -24.0f, 24.0f) },                          \
      { Multiband::attack, makeTime (band "Attack", getBandFieldName (number, Multiband::attack), 500.0f, attackDefault, 20.0f) },         \
      { Multiband::release, makeTime (band "Release", getBandFieldName (number, Multiband::release), 2000.0f, 0.0f, 200.0f) },             \
      { Multiband::release2, makeTime (band "Release2", getBandFieldName (number, Multiband::release2), 2000.0f, 100.0f, 200.0f) },        \
      { Multiband::sustain, makeTime (band "Sustain", getBandFieldName (number, Multiband::sustain), 1000.0f, 20.0f, 100.0f) },            \
      { Multiband::curve,                                                                                                                  \
        withHelp (asScale (makeChoice (band "Curve", getBandFieldName (number, Multiband::curve), curveShapes, curveShapes, 1.0f)),        \
                  words::help::curve) },                                                                                                   \
      { Multiband::releaseCurve, withHelp (asScale (makeChoice (band "ReleaseCurve", getBandFieldName (number, Multiband::releaseCurve),   \
                                                                curveShapes, curveShapes, 2.0f)),                                          \
                                           words::help::releaseCurve) },                                                                   \
      { Multiband::detection,                                                                                                              \
        makeChoice (band "Detection", getBandFieldName (number, Multiband::detection), detections, detectionIDs, 0.0f) },                  \
      { Multiband::saturation, makeBipolar (band "Saturation", getBandFieldName (number, Multiband::saturation)) },                        \
      { Multiband::ceiling, makeDecibels (band "Ceiling", getBandFieldName (number, Multiband::ceiling), -24.0f, 6.0f) },                  \
      { Multiband::key, makeToggle (band "Key", getBandFieldName (number, Multiband::key)) },                                              \
      { Multiband::points,                                                                                                                 \
        { .id = band "Points",                                                                                                             \
          .name = getBandFieldName (number, Multiband::points),                                                                            \
          .minimum = 2.0f,                                                                                                                 \
          .maximum = 8.0f,                                                                                                                 \
          .defaultValue = 3.0f } },                                                                                                        \
      PHAZITE_MULTIBAND_POINT (band, number, 1, 0.0f, 0.0f),                                                                               \
      PHAZITE_MULTIBAND_POINT (band, number, 2, zeroDecibels, zeroDecibels),                                                               \
      PHAZITE_MULTIBAND_POINT (band, number, 3, 1.0f, zeroDecibels),                                                                       \
      PHAZITE_MULTIBAND_POINT (band, number, 4, 1.0f, zeroDecibels),                                                                       \
      PHAZITE_MULTIBAND_POINT (band, number, 5, 1.0f, zeroDecibels),                                                                       \
      PHAZITE_MULTIBAND_POINT (band, number, 6, 1.0f, zeroDecibels),                                                                       \
      PHAZITE_MULTIBAND_POINT (band, number, 7, 1.0f, zeroDecibels),                                                                       \
      PHAZITE_MULTIBAND_POINT (band, number, 8, 1.0f, zeroDecibels) }

    // The global parameters, then each band's from where it starts. The IDs are saved in projects.
    consteval auto makeParameters()
    {
        ParameterTable<Multiband::numParameters> table;
        table.set<Multiband::Global> ({
            { Multiband::lowCut,
              { .id = "lowCut",
                .name = words::parameters::lowCut,
                .minimum = 10.0f,
                .maximum = 500.0f,
                .defaultValue = 20.0f,
                .unit = Unit::hertz,
                .scale = Scale::logarithmic } },
            { Multiband::lowFrequency,
              { .id = "lowFrequency",
                .name = words::parameters::lowFrequency,
                .minimum = 20.0f,
                .maximum = 2000.0f,
                .defaultValue = 120.0f,
                .unit = Unit::hertz,
                .scale = Scale::logarithmic } },
            { Multiband::highFrequency,
              { .id = "highFrequency",
                .name = words::parameters::highFrequency,
                .minimum = 500.0f,
                .maximum = 20000.0f,
                .defaultValue = 5000.0f,
                .unit = Unit::hertz,
                .scale = Scale::logarithmic } },
            { Multiband::lowSlope, asScale (makeChoice ("lowSlope", words::parameters::lowSlope, slopes, slopeIDs, 1.0f)) },
            { Multiband::highSlope, asScale (makeChoice ("highSlope", words::parameters::highSlope, slopes, slopeIDs, 1.0f)) },
            { Multiband::lmhDelay,
              { .id = "lmhDelay",
                .name = words::parameters::lmhDelay,
                .maximum = 5.0f,
                .defaultValue = 2.0f,
                .unit = Unit::milliseconds,
                .help = words::help::lmhDelay } },
            { Multiband::lmhMix, { .id = "lmhMix", .name = words::parameters::lmhMix, .defaultValue = 1.0f, .unit = Unit::percent } },
            { Multiband::midDrivesMaster, makeToggle ("midDrivesMaster", words::parameters::midDrivesMaster) },
            { Multiband::lowMute, makeToggle ("lowMute", words::parameters::lowMute) },
            { Multiband::midMute, makeToggle ("midMute", words::parameters::midMute) },
            { Multiband::highMute, makeToggle ("highMute", words::parameters::highMute) },
            { Multiband::lowSolo, makeToggle ("lowSolo", words::parameters::lowSolo) },
            { Multiband::midSolo, makeToggle ("midSolo", words::parameters::midSolo) },
            { Multiband::highSolo, makeToggle ("highSolo", words::parameters::highSolo) },
            { Multiband::keyLowCut,
              { .id = "keyLowCut",
                .name = words::parameters::keyLowCut,
                .minimum = 20.0f,
                .maximum = 500.0f,
                .defaultValue = 20.0f,
                .unit = Unit::hertz,
                .scale = Scale::logarithmic } },
            { Multiband::keyHighCut,
              { .id = "keyHighCut",
                .name = words::parameters::keyHighCut,
                .minimum = 100.0f,
                .maximum = 20000.0f,
                .defaultValue = 20000.0f,
                .unit = Unit::hertz,
                .scale = Scale::logarithmic } },
        });

        const auto bandStart = [] (Multiband::Band band) { return Multiband::getBandParameter (band, Multiband::mode); };
        table.set<Multiband::BandField> (PHAZITE_MULTIBAND_BAND ("low", Multiband::low, 10.0f), bandStart (Multiband::low));
        table.set<Multiband::BandField> (PHAZITE_MULTIBAND_BAND ("mid", Multiband::mid, 10.0f), bandStart (Multiband::mid));
        table.set<Multiband::BandField> (PHAZITE_MULTIBAND_BAND ("high", Multiband::high, 10.0f), bandStart (Multiband::high));
        table.set<Multiband::BandField> (PHAZITE_MULTIBAND_BAND ("master", Multiband::master, 2.0f), bandStart (Multiband::master));
        return table.make();
    }

#undef PHAZITE_MULTIBAND_BAND
#undef PHAZITE_MULTIBAND_POINT

    constexpr auto parameters = makeParameters();

    static_assert (Multiband::getPointParameter (Multiband::master, curves::maxPoints - 1, curves::pointType) + 1
                   == Multiband::numParameters);
    static_assert (Multiband::getMuteParameter (Multiband::high) == Multiband::highMute);
    static_assert (Multiband::getSoloParameter (Multiband::high) == Multiband::highSolo);

    constexpr double gainSeconds = 0.02;              // how long a change of a band's pre or post gain takes, about
    constexpr float keyHighCutOff = 19999.0f;         // the key's high cut at its top: off
    constexpr double keyFadeSeconds = 0.005;          // between the key and what it puts out, as Listen turns on or off
    constexpr double saturationFadeSeconds = 0.00145; // between a plain delay and the saturations, either way: 64 samples at 44.1 kHz
    constexpr int saturationWarmUp = 256;             // samples the saturations play, from silence, before they are faded in (as the
                                                      // compressor's drive: what their filters start with has rung out by then)

    // A band's stereo separation, from mono (-1) through as it is (0) to twice as wide (1), through its middle and sides.
    void separate (float& left, float& right, float amount) noexcept
    {
        if (juce::exactlyEqual (amount, 0.0f))
            return;

        const auto middle = 0.5f * (left + right), side = 0.5f * (left - right) * (1.0f + amount);
        left = middle + side;
        right = middle - side;
    }

    float getCoefficient (double seconds, double sampleRate) noexcept
    {
        return seconds <= 0.0 ? 1.0f : (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate)));
    }
} // namespace

const DeviceInfo Multiband::info { .typeID = typeID,
                                   .presetFolder = "Multiband",
                                   .name = words::name,
                                   .kind = DeviceKind::effect,
                                   .family = DeviceFamily::dynamics,
                                   .parameters = parameters,
                                   .hasSidechain = true };

// The saturation: up to its threshold the sound passes as it is, then it rounds off into the ceiling (type A, softly, as
// tanh does) or bends more firmly (type B, a cubic that reaches the ceiling flat). The further the knob turns either way,
// the lower the threshold, down to 24 dB under the ceiling (process() sets it).
float Multiband::SaturationCurve::value (float x) const noexcept
{
    const auto size = std::abs (x);

    if (size <= threshold || room <= 0.0f)
        return x;

    const auto over = (size - threshold) / room;
    const auto shaped = soft ? std::tanh (over) : (over < 1.5f ? over - (4.0f / 27.0f) * over * over * over : 1.0f);
    return std::copysign (threshold + room * shaped, x);
}

// Its integral from 0: x^2 / 2 up to the threshold; past it, the threshold's level for the rest of the way and the room
// squared times the bend's integral, ln cosh for tanh, o^2 / 2 - o^4 / 27 for the cubic (then straight, from 15/16 on).
double Multiband::SaturationCurve::integral (double x) const noexcept
{
    const auto size = std::abs (x), below = (double) threshold, r = (double) room;

    if (size <= below || r <= 0.0)
        return 0.5 * x * x;

    const auto over = (size - below) / r;
    const auto bent = soft ? over + std::log1p (std::exp (-2.0 * over)) - 0.69314718055994531
                           : (over < 1.5 ? 0.5 * over * over - over * over * over * over / 27.0 : 0.9375 + (over - 1.5));
    return 0.5 * below * below + below * (size - below) + r * r * bent;
}

bool Multiband::SaturationCurve::isSame (const SaturationCurve& other) const noexcept
{
    return juce::exactlyEqual (threshold, other.threshold) && juce::exactlyEqual (room, other.room) && soft == other.soft;
}

void Multiband::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    lookahead = std::max (1, (int) std::lround (mostLookaheadSeconds * sampleRate));
    saturationLatency = dsp::AlignedShaper::getLatencySamples();
    preSmoothing = getCoefficient (gainSeconds, sampleRate);

    for (auto* lines : { &bandsInStep, &masterInStep })
        for (auto& line : *lines)
            line.prepare (std::max (1, saturationLatency));

    for (auto* delays : { &dryDelays, &masterDelays })
        for (auto& delay : *delays)
            delay.prepare (lookahead);

    for (auto& band : bandDelays)
        for (auto& delay : band)
            delay.prepare (lookahead);

    for (auto& compressor : compressors)
    {
        compressor.heard.prepare (lookahead);
        compressor.gains.reset(); // made again from the parameters at the first block
    }

    keyStep = (float) std::min (1.0, 1.0 / (keyFadeSeconds * sampleRate));
    blendStep = (float) std::min (1.0, 1.0 / (saturationFadeSeconds * sampleRate));

    for (auto& line : keyDelays)
        line.prepare (getLatencySamples());

    reset();
}

void Multiband::reset()
{
    for (auto& filter : lowCuts)
        filter.reset();

    for (auto* crossovers : { &lows, &highs })
        for (auto& crossover : *crossovers)
            for (auto& channel : crossover)
                for (auto& filter : channel)
                    filter.reset();

    for (auto& phase : lowPhases)
        phase.reset();

    for (auto& crossover : dryPhases)
        for (auto& phase : crossover)
            phase.reset();

    for (auto* delays : { &dryDelays, &masterDelays })
        for (auto& delay : *delays)
            delay.reset();

    for (auto& band : bandDelays)
        for (auto& delay : band)
            delay.reset();

    for (auto& band : saturators)
        for (auto& saturator : band)
            saturator.reset();

    for (auto& inStep : dryInStep)
        inStep.reset();

    for (auto* lines : { &bandsInStep, &masterInStep })
        for (auto& line : *lines)
            line.reset();

    lastCurves = {};
    bandsSaturated = masterSaturated = false;
    bandsBlend = masterBlend = 0.0f;
    bandsWarm = masterWarm = 0;

    for (auto& compressor : compressors)
    {
        compressor.heard.reset();
        compressor.meanSquare = compressor.held = 0.0f;
        compressor.heldFor = 0;
        compressor.attackStages = {};
        compressor.releaseStages = {};
        compressor.ramp = compressor.releaseFrom = compressor.gain = 0.0f;
        compressor.releasedFor = -1;
        compressor.linearGain = 1.0f;
        compressor.shownGain = 0.0f;
    }

    resetKey();
    keyShare = 0.0f;
    keyRunning = false;

    for (auto* glides : { &preGains, &postGains })
        for (auto& glide : *glides)
            glide.reset();
}

void Multiband::resetKey() noexcept
{
    for (auto& filter : keyLowCuts)
        filter.reset();

    for (auto& channel : keyHighCuts)
        for (auto& filter : channel)
            filter.reset();

    for (auto& line : keyDelays)
        line.reset();
}

// A band's compressor's timing in a block, from its values (readBands()): how many smoothing stages its curve box gives,
// how far each stage moves a sample during the attack and during the second release, how long the first release is in
// samples, and how far its curve box speeds it up.
struct Multiband::Timing
{
    int stages = 1;
    float attackShare = 1.0f, releaseSamples = 0.0f, releasePower = 1.0f, secondReleaseShare = 1.0f;
};

float Multiband::compress (Compressor& c, const Timing& timing, float level, bool compresses) noexcept
{
    // The gain the curve wants for what is heard now, in decibels; past the axis's end, as loud as the curve's end.
    auto wanted = 0.0f;

    if (compresses)
        wanted = c.gains.getDecibels (level);

    // The attack: through as many smoothing stages as the curve box says, the attack's time shared among them, so that a
    // higher number starts more roundly. The first release: speeding up from where it began, reaching the gain wanted as its
    // time is up, its curve box how much it speeds up. The second release: on the way up, through the same stages, slowing.
    const auto stages = timing.stages;
    const auto attackShare = timing.attackShare;

    if (wanted < c.ramp)
    {
        c.releasedFor = -1;
        auto input = wanted;

        for (int k = 0; k < stages; ++k)
        {
            c.attackStages[(size_t) k] += (input - c.attackStages[(size_t) k]) * attackShare;
            input = c.attackStages[(size_t) k];
        }

        c.ramp = std::max (input, wanted);
    }
    else
    {
        if (c.releasedFor < 0)
        {
            c.releasedFor = 0;
            c.releaseFrom = c.ramp;
        }

        const auto releaseSamples = timing.releaseSamples;
        const auto power = timing.releasePower;

        if (releaseSamples < 1.0f || c.releasedFor >= (int) releaseSamples)
            c.ramp = wanted;
        else
            c.ramp = c.releaseFrom + (wanted - c.releaseFrom) * std::pow ((float) c.releasedFor / releaseSamples, power);

        ++c.releasedFor;

        for (int k = 0; k < stages; ++k)
            c.attackStages[(size_t) k] = c.ramp;
    }

    if (c.ramp <= c.gain)
    {
        c.gain = c.ramp;

        for (int k = 0; k < stages; ++k)
            c.releaseStages[(size_t) k] = c.ramp;
    }
    else
    {
        const auto releaseShare = timing.secondReleaseShare;
        auto input = c.ramp;

        for (int k = 0; k < stages; ++k)
        {
            c.releaseStages[(size_t) k] += (input - c.releaseStages[(size_t) k]) * releaseShare;
            input = c.releaseStages[(size_t) k];
        }

        c.gain = input;
    }

    if (! juce::exactlyEqual (c.gain, c.shownGain))
    {
        c.shownGain = c.gain;
        c.linearGain = dsp::decibelsToGain (c.gain);
    }

    return c.linearGain;
}

// Every step of process() below is forced inline. As plain calls they cost about 10 % (measured 2026-12-03): those of a
// sample (and of a band, a crossover or a detector in a sample) a call each, and those of a block, which take its working
// state by reference, let that state leave process(), so that the compiler reads it again after each store in the loop.

// What process() works out once for a block, which its steps read for each sample.
struct Multiband::BlockState
{
    std::span<const float> values;
    float* left = nullptr;
    float* right = nullptr; // none in mono

    // The filters: the low cut, and each crossover's sections, steep or not, with the all-pass its bands add up to.
    dsp::FilterCoefficients cut {};
    std::array<bool, 2> steep {};
    std::array<std::array<dsp::FilterCoefficients, 2>, 2> lowPass {}, highPass {};
    std::array<dsp::FilterCoefficients, 2> allPass {};
    std::array<float, 2> firstOrder {};

    // How far the bands and the master look ahead, whether the mid band drives the master, and Band Mix.
    int bandAhead = 0, masterAhead = 0;
    bool midDrives = false;
    float lmh = 1.0f;

    // Each band's settings, and whether one is soloed.
    std::array<Mode, numBands> bandModes {};
    std::array<float, numBands> targetPre {}, targetPost {}, saturations {}, ceilings {}, widths {};
    std::array<int, numBands> holdSamples {};
    std::array<float, numBands> rmsShare {};
    std::array<bool, numBands> averages {}, compresses {}, hearsKey {}, mutes {}, solos {};
    std::array<Timing, numBands> timings {};
    bool soloed = false, anyHearsKey = false;

    // The key (startKey()).
    const float* const* keyIn = nullptr; // the sidechain's channels; none for what comes in
    int numKeyChannels = 0;
    float keyWanted = 0.0f;
    bool keyNeeded = false, keyCutsHigh = false;
    dsp::FilterCoefficients keyLow {};
    std::array<dsp::FilterCoefficients, 2> keyHigh {};
    int latency = 0;

    // Each band's saturation as a curve, and whether the bands and the master go through theirs (startSaturations()).
    std::array<SaturationCurve, numBands> saturationCurves {};
    SaturationCurve straight {};
    bool bandsRun = false, masterRuns = false;
    float bandsTarget = 0.0f, masterTarget = 0.0f;
};

// A sample split into the three bands, each channel's; and the dry sound, in their phase and as late, and through a
// straight line as late as the saturations while the bands go through theirs.
struct Multiband::Split
{
    std::array<std::array<float, 2>, 3> bands {};
    std::array<float, 2> dry {}, drySaturated {};
};

// The low, mid and high bands of a sample added up, plain and saturated; and the mid band's sound, as its compressor gets
// it, for a master the mid band drives.
struct Multiband::BandSums
{
    std::array<float, 2> sum {}, sumSaturated {}, midHeard {};
};

// The most each band's meters reached in a block, and what came into the device.
struct Multiband::Reached
{
    std::array<float, numBands> loudestIn {}, loudestOut {}, loudestHeard {}, most {};
    float loudestMain = 0.0f;
};

// Its curves, the filters, and how far the bands and the master look ahead.
forcedinline Multiband::BlockState Multiband::startBlock (const ProcessContext& block)
{
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);
    const auto global = [&values] (Global g) { return values[(size_t) g]; };
    const auto bandValue = [&values] (int band, BandField field) { return values[(size_t) getBandParameter (band, field)]; };

    for (int band = 0; band < numBands; ++band)
        compressors[(size_t) band].gains.update (getCurve (values, band));

    // The filters: the low cut, and each crossover at 12 dB per octave (one section each way, the high one upside down, so
    // that they add up to a first-order all-pass) or 24 (two Butterworth sections each way, adding up to a second-order one).
    const auto cut = dsp::makeFilter (dsp::FilterShape::highPass, global (Global::lowCut), sampleRate, 0.70710678);
    const auto lowSplit = std::min ((double) global (Global::lowFrequency), 0.45 * sampleRate);
    const auto highSplit = juce::jlimit (lowSplit, 0.45 * sampleRate, (double) global (Global::highFrequency));
    const std::array frequencies { lowSplit, highSplit };
    const std::array steep { choice<int> (values, lowSlope, 2) == 1, choice<int> (values, highSlope, 2) == 1 };
    std::array<std::array<dsp::FilterCoefficients, 2>, 2> lowPass {}, highPass {};
    std::array<dsp::FilterCoefficients, 2> allPass {};
    std::array<float, 2> firstOrder {};

    for (size_t i = 0; i < 2; ++i)
    {
        const auto q = steep[i] ? 0.70710678 : 0.5;
        lowPass[i][0] = lowPass[i][1] = dsp::makeFilter (dsp::FilterShape::lowPass, frequencies[i], sampleRate, q);
        highPass[i][0] = highPass[i][1] = dsp::makeFilter (dsp::FilterShape::highPass, frequencies[i], sampleRate, q);
        allPass[i] = dsp::makeFilter (dsp::FilterShape::allPass, frequencies[i], sampleRate, 0.70710678);
        const auto tangent = std::tan (juce::MathConstants<double>::pi * frequencies[i] / sampleRate);
        firstOrder[i] = (float) ((tangent - 1.0) / (tangent + 1.0));
    }

    // What the bands and the master look ahead by: the bands by Look-Ahead, the master by its attack, each up to the latency's
    // half, by delaying what their compressors hear less than the sound.
    const auto bandAhead = juce::jlimit (0, lookahead, (int) std::lround (global (lmhDelay) * 0.001 * sampleRate));
    const auto masterAhead = juce::jlimit (0, lookahead, (int) std::lround (bandValue (master, attack) * 0.001 * sampleRate));

    return { .values = values,
             .left = block.channels[0],
             .right = numChannels > 1 ? block.channels[1] : nullptr,
             .cut = cut,
             .steep = steep,
             .lowPass = lowPass,
             .highPass = highPass,
             .allPass = allPass,
             .firstOrder = firstOrder,
             .bandAhead = bandAhead,
             .masterAhead = masterAhead,
             .midDrives = isOn (values, midDrivesMaster),
             .lmh = global (lmhMix) };
}

// Each band's settings: its mode, gains, saturation and width, its detector's, whether it compresses, hears the key and is
// soloed.
forcedinline void Multiband::readBands (BlockState& now)
{
    const auto& values = now.values;
    const auto bandValue = [&values] (int band, BandField field) { return values[(size_t) getBandParameter (band, field)]; };
    const auto bandMode = [&values] (int band) { return choice<Mode> (values, getBandParameter (band, mode), (int) std::size (modes)); };
    auto& bandModes = now.bandModes;
    auto soloed = false, anyHearsKey = false;

    for (int band = 0; band < numBands; ++band)
    {
        const auto b = (size_t) band;
        bandModes[b] = bandMode (band);
        now.targetPre[b] = dsp::decibelsToGain (bandValue (band, pre));
        now.targetPost[b] = dsp::decibelsToGain (bandValue (band, post));
        now.saturations[b] = bandValue (band, saturation);
        now.ceilings[b] = dsp::decibelsToGain (bandValue (band, ceiling));
        now.widths[b] = bandValue (band, stereo);
        now.holdSamples[b] = (int) std::lround (bandValue (band, sustain) * 0.001 * sampleRate);
        now.rmsShare[b] = getCoefficient (std::max (0.001, bandValue (band, sustain) * 0.001), sampleRate);
        now.averages[b] = choice<int> (values, getBandParameter (band, detection), 2) == 1;
        now.compresses[b] = bandModes[b] == Mode::on;

        // Its compressor's timing (Timing), the attack's and the second release's times shared among its stages.
        const auto stages = choice<int> (values, getBandParameter (band, curve), 8) + 1;
        now.timings[b] = { .stages = stages,
                           .attackShare = getCoefficient (bandValue (band, attack) * 0.001 / stages, sampleRate),
                           .releaseSamples = bandValue (band, release) * 0.001f * (float) sampleRate,
                           .releasePower = 1.0f + 0.5f * (float) choice<int> (values, getBandParameter (band, releaseCurve), 8),
                           .secondReleaseShare = getCoefficient (bandValue (band, release2) * 0.001 / stages, sampleRate) };

        now.hearsKey[b] = isOn (values, getBandParameter (band, key));
        anyHearsKey = anyHearsKey || now.hearsKey[b];

        if (band != master)
        {
            now.mutes[b] = isOn (values, getMuteParameter (band));
            now.solos[b] = isOn (values, getSoloParameter (band));
            // A low or high band on Bypass has no room of its own (the mid band plays it), so its solo silences none.
            soloed = soloed || (now.solos[b] && (band == mid || bandModes[b] != Mode::off));
        }
    }

    // While the master's compressor hears the mid band (Hears Mid, with the master on and not hearing the key), the low and
    // high bands' compressors are off.
    if (now.midDrives && now.compresses[master] && ! now.hearsKey[master])
        now.compresses[low] = now.compresses[high] = false;

    now.soloed = soloed;
    now.anyHearsKey = anyHearsKey;
}

// The key: what the sidechain feeds, or with none what comes in, through its low cut and (unless it is at its top) its
// high cut, as the compressor's key; worked out while a band hears it or Listen plays it.
forcedinline void Multiband::startKey (BlockState& now, const ProcessContext& block)
{
    const auto& values = now.values;
    const auto global = [&values] (Global g) { return values[(size_t) g]; };

    if (block.sidechain != nullptr && block.numSidechainChannels > 0)
    {
        now.keyIn = block.sidechain;
        now.numKeyChannels = std::min (block.numSidechainChannels, 2);
    }

    const auto keyWanted = isPlayingKey() ? 1.0f : 0.0f;
    const auto keyNeeded = now.anyHearsKey || keyWanted > 0.0f || keyShare > 0.0f;

    // Worked out again, it starts from silence, so that neither a band nor Listen hears it from where it stopped.
    if (keyNeeded && ! keyRunning)
        resetKey();

    keyRunning = keyNeeded;
    now.keyWanted = keyWanted;
    now.keyNeeded = keyNeeded;
    now.keyLow = dsp::makeFilter (dsp::FilterShape::highPass, global (Global::keyLowCut), sampleRate, 0.70710678);
    now.keyCutsHigh = global (Global::keyHighCut) < keyHighCutOff;
    const auto keyHighFrequency = std::min ((double) global (Global::keyHighCut), 0.45 * sampleRate);
    now.keyHigh = { dsp::makeFilter (dsp::FilterShape::lowPass, keyHighFrequency, sampleRate, dsp::getButterworthQ (4, 0)),
                    dsp::makeFilter (dsp::FilterShape::lowPass, keyHighFrequency, sampleRate, dsp::getButterworthQ (4, 1)) };
    now.latency = getLatencySamples();
}

// The gains aimed where the block's values are; whether they were aimed before, since a reset.
forcedinline bool Multiband::aimGains (const BlockState& now) noexcept
{
    const auto aimedBefore = preGains[0].isAimed();

    for (size_t b = 0; b < (size_t) numBands; ++b)
    {
        preGains[b].aim (now.targetPre[b]);
        postGains[b].aim (now.targetPost[b]);
    }

    return aimedBefore;
}

// Each band's saturation as a curve (a band that is off, a straight line), its averaging started again when it changes; and
// whether the bands and the master go through them.
forcedinline void Multiband::startSaturations (BlockState& now, bool startsAfresh) noexcept
{
    const auto& bandModes = now.bandModes;
    auto& saturationCurves = now.saturationCurves;

    for (int band = 0; band < numBands; ++band)
    {
        const auto b = (size_t) band;
        auto& bandCurve = saturationCurves[b];

        if (bandModes[b] != Mode::off)
        {
            const auto threshold = now.ceilings[b] * dsp::decibelsToGain (-24.0f * std::abs (now.saturations[b]));
            bandCurve.threshold = threshold;
            bandCurve.room = std::max (0.0f, now.ceilings[b] - threshold);
            bandCurve.soft = now.saturations[b] < 0.0f;
        }

        if (! bandCurve.isSame (lastCurves[b]))
        {
            for (auto& saturator : saturators[b])
                saturator.restartAveraging();

            lastCurves[b] = bandCurve;
        }
    }

    // Whether the bands go through their saturations (while any of them saturates), and the master through its own: faded in
    // from the plain delay over 64 samples, each starting from silence as it begins to, and faded out again before they rest.
    auto bandsSaturate = false;

    for (int band = low; band <= high; ++band)
        bandsSaturate = bandsSaturate || saturationCurves[(size_t) band].room > 0.0f;

    const auto masterSaturates = saturationCurves[(size_t) master].room > 0.0f;
    const auto bandsRun = bandsSaturate || bandsBlend > 0.0f, masterRuns = masterSaturates || masterBlend > 0.0f;
    const auto bandsTarget = bandsSaturate ? 1.0f : 0.0f, masterTarget = masterSaturates ? 1.0f : 0.0f;

    if (bandsRun && ! bandsSaturated)
    {
        for (int band = low; band <= high; ++band)
            for (auto& saturator : saturators[(size_t) band])
                saturator.reset();

        for (auto& inStep : dryInStep)
            inStep.reset();

        bandsWarm = 0;
    }

    if (masterRuns && ! masterSaturated)
    {
        for (auto& saturator : saturators[(size_t) master])
            saturator.reset();

        masterWarm = 0;
    }

    // From a reset, with silence in all of it, each way takes its saturations as they are set at once.
    if (startsAfresh)
    {
        bandsBlend = bandsTarget;
        masterBlend = masterTarget;
        bandsWarm = masterWarm = saturationWarmUp;
    }

    bandsSaturated = bandsRun;
    masterSaturated = masterRuns;
    now.bandsRun = bandsRun;
    now.masterRuns = masterRuns;
    now.bandsTarget = bandsTarget;
    now.masterTarget = masterTarget;
}

// The steps of a sample below run for every sample (and the band's and the detector's, for every band), each reading what it
// needs of the block's working state into locals before it stores anything, so that the loop does no more a sample than one
// function would.

// What a band's detector hears from a pair of samples: its peak, held for its hold, or its average over it.
forcedinline float Multiband::hear (const BlockState& now, int band, float left, float right) noexcept
{
    const auto b = (size_t) band;
    const auto averages = now.averages[b];
    const auto rmsShare = now.rmsShare[b];
    const auto holdSamples = now.holdSamples[b];
    auto& c = compressors[b];

    if (averages)
    {
        c.meanSquare += (std::max (left * left, right * right) - c.meanSquare) * rmsShare;
        return std::sqrt (2.0f * c.meanSquare);
    }

    const auto peak = std::max (std::abs (left), std::abs (right));

    if (peak >= c.held || c.heldFor <= 0)
    {
        c.held = peak;
        c.heldFor = holdSamples;
    }
    else
    {
        --c.heldFor;
    }

    return c.held;
}

// The key, through its cuts.
forcedinline void Multiband::hearKey (const BlockState& now, int i, const std::array<float, 2>& input, std::array<float, 2>& keyed) noexcept
{
    const auto* const* keyIn = now.keyIn;
    const auto numKeyChannels = now.numKeyChannels;
    const auto keyCutsHigh = now.keyCutsHigh;
    const auto& keyLow = now.keyLow;
    const auto& keyHigh = now.keyHigh;

    if (now.keyNeeded)
    {
        for (size_t channel = 0; channel < 2; ++channel)
        {
            auto x = keyIn != nullptr ? soundOf (keyIn[std::min ((int) channel, numKeyChannels - 1)][i]) : input[channel];
            x = keyLowCuts[channel].process (x, keyLow);

            if (keyCutsHigh)
                x = keyHighCuts[channel][1].process (keyHighCuts[channel][0].process (x, keyHigh[0]), keyHigh[1]);

            keyed[channel] = x;
            keyDelays[channel].push (x);
        }
    }
}

// A channel's sound split at a crossover, below it and above it: at 24 dB per octave through both sections each way, at 12
// through one, the high one upside down.
forcedinline void Multiband::splitAt (const BlockState& now, size_t crossover, size_t channel, float sound, float& below,
                                      float& above) noexcept
{
    const auto& lowPass = now.lowPass[crossover];
    const auto& highPass = now.highPass[crossover];
    auto& lowSections = lows[crossover][channel];
    auto& highSections = highs[crossover][channel];
    below = lowSections[0].process (sound, lowPass[0]);
    above = highSections[0].process (sound, highPass[0]);

    if (now.steep[crossover])
    {
        below = lowSections[1].process (below, lowPass[1]);
        above = highSections[1].process (above, highPass[1]);
    }
    else
    {
        above = -above;
    }
}

// The low cut, then the split into three bands; and the dry sound, in the phase the bands add up to and delayed as they
// are. A low or high band that is off goes into the mid band, which then covers its room.
forcedinline void Multiband::splitBands (const BlockState& now, const std::array<float, 2>& input, Split& parts) noexcept
{
    const auto& cut = now.cut;
    const auto& steep = now.steep;
    const auto& allPass = now.allPass;
    const auto& firstOrder = now.firstOrder;
    const auto& bandModes = now.bandModes;
    const auto& straight = now.straight;
    const auto bandsRun = now.bandsRun;
    auto& bands = parts.bands;
    auto& dry = parts.dry;
    auto& drySaturated = parts.drySaturated;

    for (size_t channel = 0; channel < 2; ++channel)
    {
        const auto x = lowCuts[channel].process (input[channel], cut);
        auto phased = x;

        for (size_t crossover = 0; crossover < 2; ++crossover)
            phased = dryPhases[crossover][channel].process (phased, steep[crossover], allPass[crossover], firstOrder[crossover]);

        dryDelays[channel].push (phased);
        dry[channel] = dryDelays[channel].read (lookahead);

        if (bandsRun)
            drySaturated[channel] = dryInStep[channel].process (dry[channel], straight);

        float lowBand = 0.0f, upper = 0.0f, midBand = 0.0f, highBand = 0.0f;
        splitAt (now, 0, channel, x, lowBand, upper);
        splitAt (now, 1, channel, upper, midBand, highBand);
        lowBand = lowPhases[channel].process (lowBand, steep[1], allPass[1], firstOrder[1]);
        bands[0][channel] = lowBand;
        bands[1][channel] = midBand;
        bands[2][channel] = highBand;
    }

    for (const auto band : { low, high })
    {
        if (bandModes[(size_t) band] == Mode::off)
        {
            for (size_t channel = 0; channel < 2; ++channel)
            {
                bands[1][channel] += bands[(size_t) band][channel];
                bands[(size_t) band][channel] = 0.0f;
            }
        }
    }
}

// The ways through the saturations a sample on: warming up as they start, then faded in, and faded out.
forcedinline void Multiband::moveBlends (const BlockState& now) noexcept
{
    const auto bandsRun = now.bandsRun, masterRuns = now.masterRuns;
    const auto bandsTarget = now.bandsTarget, masterTarget = now.masterTarget;
    bandsWarm = std::min (bandsWarm + (bandsRun ? 1 : 0), saturationWarmUp);
    masterWarm = std::min (masterWarm + (masterRuns ? 1 : 0), saturationWarmUp);
    const auto bandsTo = bandsWarm < saturationWarmUp ? 0.0f : bandsTarget, masterTo = masterWarm < saturationWarmUp ? 0.0f : masterTarget;
    bandsBlend += std::clamp (bandsTo - bandsBlend, -blendStep, blendStep);
    masterBlend += std::clamp (masterTo - masterBlend, -blendStep, blendStep);
}

// A low, mid or high band: its stereo separation, its pre gain, what its compressor hears (its band, or the key while its
// Key is on, ahead of the sound), the gain, its post gain and its saturation, added to the others; the mid band's sound, as
// its compressor gets it, for a master the mid band drives.
forcedinline void Multiband::playBand (const BlockState& now, int band, const Split& parts, const std::array<float, 2>& keyed,
                                       BandSums& sums, Reached& reached) noexcept
{
    const auto b = (size_t) band;
    const auto timing = now.timings[b];
    const auto bandMode = now.bandModes[b];
    const auto targetPre = now.targetPre[b], targetPost = now.targetPost[b], width = now.widths[b];
    const auto hearsKey = now.hearsKey[b], compresses = now.compresses[b];
    const auto bandAhead = now.bandAhead;
    const auto bandsRun = now.bandsRun;
    const auto& saturationCurve = now.saturationCurves[b];
    const auto silenced = now.mutes[b] || (now.soloed && ! now.solos[b]);
    auto& sum = sums.sum;
    auto& sumSaturated = sums.sumSaturated;
    auto& loudestIn = reached.loudestIn;
    auto& loudestOut = reached.loudestOut;
    auto& loudestHeard = reached.loudestHeard;
    auto& most = reached.most;

    auto [l, r] = parts.bands[b];
    preGains[b].step (targetPre, preSmoothing);
    postGains[b].step (targetPost, preSmoothing);

    if (bandMode != Mode::off)
    {
        separate (l, r, width);
        l *= preGains[b].value;
        r *= preGains[b].value;
    }

    auto& c = compressors[b];
    const auto heard = hear (now, band, hearsKey ? keyed[0] : l, hearsKey ? keyed[1] : r);
    c.heard.push (heard);
    const auto ahead = c.heard.read (lookahead - bandAhead);

    bandDelays[b][0].push (l);
    bandDelays[b][1].push (r);
    l = bandDelays[b][0].read (lookahead);
    r = bandDelays[b][1].read (lookahead);

    if (band == mid)
        sums.midHeard = { l, r };

    // Its gain, then its saturation while the bands saturate (a band that is off, or doesn't saturate, through a straight
    // line at twice the rate, in step with them); a band that is off as it came in (already delayed as the others are).
    if (bandMode != Mode::off)
    {
        const auto gain = compress (c, timing, ahead, compresses);
        l *= gain * postGains[b].value;
        r *= gain * postGains[b].value;
        most[b] = std::max (most[b], -c.gain);
    }

    auto saturatedLeft = l, saturatedRight = r;

    if (bandsRun)
    {
        saturatedLeft = saturators[b][0].process (l, saturationCurve);
        saturatedRight = saturators[b][1].process (r, saturationCurve);
    }

    loudestIn[b] = std::max (loudestIn[b], std::max (std::abs (bandDelays[b][0].read (0)), std::abs (bandDelays[b][1].read (0))));
    loudestHeard[b] = std::max (loudestHeard[b], heard);

    if (silenced)
        l = r = saturatedLeft = saturatedRight = 0.0f;

    loudestOut[b] = std::max ({ loudestOut[b], std::abs (saturatedLeft), std::abs (saturatedRight) });
    sum[0] += l;
    sum[1] += r;
    sumSaturated[0] += saturatedLeft;
    sumSaturated[1] += saturatedRight;
}

// The bands mixed with the dry sound (Band Mix), for the master band: as late as the saturations, through a plain delay or
// through them, or while they fade in or out, the two faded between.
forcedinline std::array<float, 2> Multiband::mixBands (const BlockState& now, const Split& parts, const BandSums& sums) noexcept
{
    const auto lmh = now.lmh;
    const auto bandsRun = now.bandsRun;
    const auto& dry = parts.dry;
    const auto& drySaturated = parts.drySaturated;
    const auto& sum = sums.sum;
    const auto& sumSaturated = sums.sumSaturated;

    auto l = dry[0] + lmh * (sum[0] - dry[0]);
    auto r = dry[1] + lmh * (sum[1] - dry[1]);
    bandsInStep[0].push (l);
    bandsInStep[1].push (r);
    l = bandsInStep[0].read (saturationLatency);
    r = bandsInStep[1].read (saturationLatency);

    if (bandsRun)
    {
        const auto saturatedLeft = drySaturated[0] + lmh * (sumSaturated[0] - drySaturated[0]);
        const auto saturatedRight = drySaturated[1] + lmh * (sumSaturated[1] - drySaturated[1]);
        l += bandsBlend * (saturatedLeft - l);
        r += bandsBlend * (saturatedRight - r);
    }

    return { l, r };
}

// The master band, on the bands mixed: its stereo separation, its pre gain, what its compressor hears, the gain, its post
// gain, and its saturation.
forcedinline void Multiband::playMaster (const BlockState& now, const std::array<float, 2>& midHeard, float& l, float& r,
                                         Reached& reached) noexcept
{
    const auto m = (size_t) master;
    const auto timing = now.timings[m];
    const auto bandMode = now.bandModes[m];
    const auto targetPre = now.targetPre[m], targetPost = now.targetPost[m], width = now.widths[m];
    const auto hearsKey = now.hearsKey[m], compresses = now.compresses[m], midDrives = now.midDrives;
    const auto masterAhead = now.masterAhead;
    const auto masterRuns = now.masterRuns;
    const auto& saturationCurve = now.saturationCurves[m];
    auto& loudestIn = reached.loudestIn;
    auto& loudestOut = reached.loudestOut;
    auto& loudestHeard = reached.loudestHeard;
    auto& most = reached.most;

    preGains[m].step (targetPre, preSmoothing);
    postGains[m].step (targetPost, preSmoothing);

    if (bandMode != Mode::off)
    {
        separate (l, r, width);
        l *= preGains[m].value;
        r *= preGains[m].value;
    }

    // What the master's compressor hears: the key while its Key is on (as late as the bands, which its sound comes through),
    // else the mid band while it drives the master, else what it plays.
    auto& c = compressors[m];
    const auto heardLeft = hearsKey ? keyDelays[0].read (lookahead + saturationLatency) : midDrives ? midHeard[0] * preGains[m].value : l;
    const auto heardRight = hearsKey ? keyDelays[1].read (lookahead + saturationLatency) : midDrives ? midHeard[1] * preGains[m].value : r;
    const auto heard = hear (now, master, heardLeft, heardRight);
    c.heard.push (heard);
    const auto ahead = c.heard.read (lookahead - masterAhead);
    loudestIn[m] = std::max ({ loudestIn[m], std::abs (l), std::abs (r) });
    loudestHeard[m] = std::max (loudestHeard[m], heard);
    masterDelays[0].push (l);
    masterDelays[1].push (r);
    l = masterDelays[0].read (lookahead);
    r = masterDelays[1].read (lookahead);

    if (bandMode != Mode::off)
    {
        const auto gain = compress (c, timing, ahead, compresses);
        l *= gain * postGains[m].value;
        r *= gain * postGains[m].value;
        most[m] = std::max (most[m], -c.gain);
    }

    // Its saturation, or while it doesn't saturate, a delay as long; while it fades in or out, the two faded between.
    masterInStep[0].push (l);
    masterInStep[1].push (r);
    const auto plainLeft = masterInStep[0].read (saturationLatency), plainRight = masterInStep[1].read (saturationLatency);

    if (masterRuns)
    {
        l = plainLeft + masterBlend * (saturators[m][0].process (l, saturationCurve) - plainLeft);
        r = plainRight + masterBlend * (saturators[m][1].process (r, saturationCurve) - plainRight);
    }
    else
    {
        l = plainLeft;
        r = plainRight;
    }

    loudestOut[m] = std::max ({ loudestOut[m], std::abs (l), std::abs (r) });
}

// Listen: the key, as late as what it puts out, faded in and out.
forcedinline void Multiband::playKeyToListen (const BlockState& now, float& l, float& r) noexcept
{
    const auto keyWanted = now.keyWanted;
    const auto latency = now.latency;
    keyShare += std::clamp (keyWanted - keyShare, -keyStep, keyStep);

    if (keyShare > 0.0f)
    {
        l += keyShare * (keyDelays[0].read (latency) - l);
        r += keyShare * (keyDelays[1].read (latency) - r);
    }
}

// The meters, with the most each reached in the block.
forcedinline void Multiband::raiseMeters (const Reached& reached) noexcept
{
    for (size_t band = 0; band < (size_t) numBands; ++band)
    {
        inputMeters[band].raise (dsp::gainToDecibels (reached.loudestIn[band]));
        outputMeters[band].raise (dsp::gainToDecibels (reached.loudestOut[band]));
        heardMeters[band].raise (dsp::gainToDecibels (reached.loudestHeard[band]));

        if (reached.most[band] > -1000.0f)
            reductionMeters[band].raise (reached.most[band]);
    }

    mainInputMeter.raise (dsp::gainToDecibels (reached.loudestMain));
    gainReduction.push (std::max (0.0f, reached.most[(size_t) master]));
}

Played Multiband::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);

    if (std::min (block.numChannels, 2) <= 0 || block.numSamples <= 0)
        return restsOnceQuiet;

    // What the block's values make of the filters, the bands, the key and the saturations. The first block since a reset
    // (its gains not yet aimed): the gains start where they are set, and so do the ways through the saturations.
    auto now = startBlock (block);
    readBands (now);
    startKey (now, block);
    const auto startsAfresh = ! aimGains (now);
    startSaturations (now, startsAfresh);

    Reached reached;
    std::fill (reached.most.begin(), reached.most.end(), -1000.0f);
    auto* left = now.left;
    auto* right = now.right;

    // Each sample: the key; the bands split, each played and added up; the master band on them mixed with the dry sound;
    // and Listen.
    for (int i = 0; i < block.numSamples; ++i)
    {
        std::array<float, 2> input { left[i], right != nullptr ? right[i] : left[i] };
        reached.loudestMain = std::max ({ reached.loudestMain, std::abs (input[0]), std::abs (input[1]) });
        std::array<float, 2> keyed {};
        hearKey (now, i, input, keyed);
        Split parts;
        splitBands (now, input, parts);
        moveBlends (now);
        BandSums sums;

        // Each band by name rather than in a loop, so that each is played knowing which it is.
        playBand (now, low, parts, keyed, sums, reached);
        playBand (now, mid, parts, keyed, sums, reached);
        playBand (now, high, parts, keyed, sums, reached);
        auto [l, r] = mixBands (now, parts, sums);
        playMaster (now, sums.midHeard, l, r, reached);
        playKeyToListen (now, l, r);
        left[i] = l;

        if (right != nullptr)
            right[i] = r;
    }

    raiseMeters (reached);
    return restsOnceQuiet;
}
} // namespace phazite::devices
