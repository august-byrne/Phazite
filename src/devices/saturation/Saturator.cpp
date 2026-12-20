// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Saturator.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-saturator.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <type_traits>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::saturator;

    constexpr std::string_view shapes[] = { words::shapes::soft, words::shapes::tape, words::shapes::tube,
                                            words::shapes::hard, words::shapes::fold, words::shapes::crush };
    constexpr std::string_view shapeIDs[] = { "Soft", "Tape", "Tube", "Hard", "Fold", "Crush" }; // the names saved in projects
    constexpr std::string_view qualities[] = { "2x", "4x", "8x" };

    constexpr float lowestFrom = 20.0f, highestTo = 20000.0f; // Low Cut's lowest and High Cut's highest: no edge there

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Saturator::numParameters> ({
        { Saturator::drive,
          { .id = "drive",
            .name = words::parameters::drive,
            .minimum = -24.0f,
            .maximum = 36.0f,
            .defaultValue = 6.0f,
            .unit = Unit::decibels } },
        { Saturator::shape,
          { .id = "shape",
            .name = words::parameters::shape,
            .maximum = (float) std::size (shapes) - 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = shapes,
            .choiceIDs = shapeIDs } },
        { Saturator::colour, { .id = "colour", .name = words::parameters::colour, .defaultValue = 0.0f, .unit = Unit::percent } },
        { Saturator::tone,
          { .id = "tone",
            .name = words::parameters::tone,
            .minimum = -1.0f,
            .maximum = 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::percent } },
        { Saturator::output,
          { .id = "output",
            .name = words::parameters::output,
            .minimum = -24.0f,
            .maximum = 12.0f,
            .defaultValue = 0.0f,
            .unit = Unit::decibels } },
        { Saturator::autoGain,
          { .id = "autoGain", .name = words::parameters::autoGain, .maximum = 1.0f, .defaultValue = 1.0f, .unit = Unit::toggle } },
        { Saturator::band, { .id = "band", .name = words::parameters::band, .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::toggle } },
        { Saturator::bandLow,
          { .id = "bandLow",
            .name = words::parameters::bandLow,
            .minimum = lowestFrom,
            .maximum = 10000.0f,
            .defaultValue = 3000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Saturator::bandHigh,
          { .id = "bandHigh",
            .name = words::parameters::bandHigh,
            .minimum = 200.0f,
            .maximum = highestTo,
            .defaultValue = highestTo,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic,
            .help = words::help::bandHigh } },
        { Saturator::quality,
          { .id = "quality",
            .name = words::parameters::quality,
            .maximum = (float) std::size (qualities) - 1.0f,
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = qualities,
            .choiceIDs = qualities,
            .choicesAreAScale = true } },
        { Saturator::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

    constexpr double glideSeconds = 0.01;       // each of a glide's two steps (the drive, Auto Gain, the colour, the output, the
                                                // tone): about 20 ms in all
    constexpr double tiltFrequency = 1000.0;    // where the tone tilts around
    constexpr float tiltDecibels = 6.0f;        // how far the tone tilts each end, at its ends
    constexpr double dcBlockerFrequency = 10.0; // under what a lopsided curve leaves
    constexpr double fadeSeconds = 0.01;        // a change of Quality or of the Band switch, and an edge's fade
    constexpr double shapeFadeSeconds = 0.03;   // a change of shape: slow enough that two shapes that play a low tone
                                                // differently fade without a thump under it (10 ms made one, a 100 Hz
                                                // tone's difference spread down under 30 Hz), and heard whole in 35 ms
    constexpr double dcFadeSeconds = 0.005;     // the DC blocker coming in or going
    constexpr double listenFadeSeconds = 0.005; // between the sound and the band alone, as Listen turns on or off

    // How long a shape or a Quality plays unheard, from silence, before it is faded to: long enough for the curve's averaging
    // and the filters to the curve's rate to settle. Neither starts a DC blocker from rest under the sound: a shape takes
    // the one playing's (Path::startJoining()), and a Quality the one playing's when it has warmed up. The band's
    // crossovers, started from rest on a new Quality, take as long as their lowest takes (bandSettlingCycles of it).
    constexpr double warmSeconds = 0.005;
    // A joining DC blocker's glide, from 200 Hz to the DC blocker's 10 Hz in 100 ms, slower as it goes lower (one over its
    // corner rising in a straight line), so that each octave takes as many of its own cycles: slowly enough that what it
    // holds of a low tone follows it (gliding in 30 ms, it left -42 dBFS under 30 Hz, against -48 in steady playing, as a 100 Hz
    // tone went from Tube to Tape at a Colour of 50 %: SaturatorTests.cpp).
    constexpr double joinStartFrequency = 200.0, joinGlideSeconds = 0.1;
    constexpr double bandSettlingCycles = 1.6; // seven of a Butterworth pair's time constants: 61 dB down
    // An edge's glide: two octaves in about 13 ms, half as fast as Safe Bass's, so that a sound the band takes into the
    // curve or out of it as it moves goes from one way to the other no faster than a fade.
    constexpr double octavesPerSecond = 150.0;
    constexpr double butterworthQ = 0.70710678;
    constexpr float mostBias = 0.7f;      // how far Colour moves the curve's working point at 100 %
    constexpr float crushLevels = 128.0f; // Crush's steps a unit of sound at a drive of 0 dB: 256 across -1 to 1

    // The highest an edge fades in and out at, as a part of the sound's rate: above hearing, at twice the rate.
    constexpr double highOffRatio = 0.9;

    float getShapeValue (Saturator::Shape shape, float x) noexcept
    {
        switch (shape)
        {
            case Saturator::Shape::tape:
                return dsp::TapeCurve::value (x);
            case Saturator::Shape::tube:
                return dsp::TubeCurve::value (x);
            case Saturator::Shape::hard:
                return dsp::HardCurve::value (x);
            case Saturator::Shape::fold:
                return dsp::FoldCurve::value (x);
            case Saturator::Shape::crush:
                return dsp::CrushCurve::value (x);
            case Saturator::Shape::soft:
                break;
        }

        return dsp::SoftCurve::value (x);
    }

    // A curve's slope at a point, by a central difference.
    float getSlope (Saturator::Shape shape, float x) noexcept
    {
        constexpr float h = 1.0e-3f;
        return (getShapeValue (shape, x + h) - getShapeValue (shape, x - h)) / (2.0f * h);
    }

    // How much steeper than at its middle the curve is played at its working point: so that a quiet sound keeps its level at
    // any colour.
    float getSteepness (Saturator::Shape shape, float bias) noexcept
    {
        if (shape == Saturator::Shape::crush)
            return 1.0f;

        return getSlope (shape, 0.0f) / std::max (1.0e-3f, getSlope (shape, bias));
    }

    // A slot's curve through its antiderivative, for the shape it holds.
    float playShape (Saturator::Shape shape, dsp::AntialiasedCurve& curve, float x) noexcept
    {
        switch (shape)
        {
            case Saturator::Shape::tape:
                return curve.process (x, dsp::TapeCurve {});
            case Saturator::Shape::tube:
                return curve.process (x, dsp::TubeCurve {});
            case Saturator::Shape::hard:
                return curve.process (x, dsp::HardCurve {});
            case Saturator::Shape::fold:
                return curve.process (x, dsp::FoldCurve {});
            case Saturator::Shape::crush:
                return curve.process (x, dsp::CrushCurve {});
            case Saturator::Shape::soft:
                break;
        }

        return curve.process (x, dsp::SoftCurve {});
    }

    Saturator::Shape getShape (std::span<const float> values) noexcept
    {
        return choice<Saturator::Shape> (values, Saturator::shape, (int) std::size (shapes));
    }

    int getQualityIndex (std::span<const float> values) noexcept
    {
        return choice<int> (values, Saturator::quality, (int) std::size (qualities));
    }
} // namespace

const DeviceInfo Saturator::info { .typeID = typeID,
                                   .presetFolder = "Saturator",
                                   .name = words::name,
                                   .kind = DeviceKind::effect,
                                   .family = DeviceFamily::drive,
                                   .parameters = parameters,
                                   .traits = { .delaysDry = true } }; // its copy for the mix through its half-band filters

float Saturator::playCurve (Shape curveShape, float input, float driveDecibels, float colourValue) noexcept
{
    const auto gain = dsp::decibelsToGain (driveDecibels);

    if (curveShape == Shape::crush)
    {
        const auto step = gain / crushLevels;
        return step * std::round (input / step);
    }

    const auto point = mostBias * std::clamp (colourValue, 0.0f, 1.0f);
    return (getShapeValue (curveShape, input * gain + point) - getShapeValue (curveShape, point)) * getSteepness (curveShape, point);
}

Saturator::Band Saturator::getBand (std::span<const float> values) noexcept
{
    Band shown;
    shown.from = std::clamp (values[bandLow], lowestFrom, parameters[bandLow].maximum);
    shown.to = std::clamp (std::max (values[bandHigh], 2.0f * shown.from), parameters[bandHigh].minimum, highestTo);
    shown.hasLow = shown.from > lowestFrom + 0.5f;
    shown.hasHigh = shown.to < highestTo - 0.5f;
    return shown;
}

namespace
{
    // How late a Quality's way comes, in the sound's samples, at any rate: the filters to the curve's rate and back, whole
    // samples late, and the curve's averaging and levelling filter, 4 samples at its rate, made a whole number of the
    // sound's samples (at 8 times the rate, half of one: 4 more make it whole).
    int getOwnLatency (int q)
    {
        static const std::array<int, 3> latencies = []
        {
            std::array<int, 3> found {};

            for (int each = 0; each < (int) found.size(); ++each)
            {
                juce::dsp::Oversampling<float> filters (2, (size_t) each + 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR,
                                                        true, true);
                filters.initProcessing (1);
                const auto factor = 2 << each;
                const auto padding = (factor - dsp::AntialiasedCurve::delay % factor) % factor;
                found[(size_t) each] =
                    (int) std::lround (filters.getLatencyInSamples()) + (dsp::AntialiasedCurve::delay + padding) / factor;
            }

            return found;
        }();

        return latencies[(size_t) q];
    }
} // namespace

int Saturator::getLatency()
{
    auto latest = 0;

    for (int q = 0; q < numQualities; ++q)
        latest = std::max (latest, getOwnLatency (q));

    return latest;
}

float Saturator::getEased (float along) noexcept
{
    // At either end, as it is: most of the time nothing fades.
    if (along <= 0.0f)
        return 0.0f;

    if (along >= 1.0f)
        return 1.0f;

    return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * along);
}

void Saturator::Controls::allocate (int length)
{
    for (auto* each : { &drive, &output, &bias, &slotFade, &bandShare, &lowShare, &highShare, &listen, &qualityFade, &tilt })
        each->assign ((size_t) length, 0.0f);

    for (auto* each : { &steepness, &back, &straightGain, &dcShare })
        for (auto& slotValues : *each)
            slotValues.assign ((size_t) length, 1.0f);
}

void Saturator::Controls::copyFirst (int length) noexcept
{
    const auto copy = [length] (std::vector<float>& each) { std::fill (each.begin() + 1, each.begin() + length, each.front()); };

    for (auto* each : { &drive, &output, &bias, &slotFade, &bandShare, &lowShare, &highShare, &listen, &qualityFade, &tilt })
        copy (*each);

    for (auto* each : { &steepness, &back, &straightGain, &dcShare })
        for (auto& slotValues : *each)
            copy (slotValues);
}

void Saturator::Edge::snap() noexcept
{
    amount = on ? 1.0f : 0.0f;
    frequency = target;
    starts = false;
}

void Saturator::Edge::move (float fade, float octaves) noexcept
{
    starts = false;

    if (on && amount < 1.0f)
    {
        // Fading in where it fades, from silence if it was out.
        if (amount <= 0.0f)
        {
            frequency = off;
            starts = true;
        }

        amount = std::min (1.0f, amount + fade);
    }
    else if (! juce::exactlyEqual (frequency, target))
    {
        // In octaves, toward its place, or to where it fades out.
        const auto away = std::log2 (target / frequency);
        frequency = std::abs (away) <= octaves ? target : frequency * std::exp2 (away > 0.0f ? octaves : -octaves);
    }
    else if (! on && amount > 0.0f)
    {
        amount = std::max (0.0f, amount - fade);
    }
}

void Saturator::Path::reset() noexcept
{
    for (auto* each : { &filters, &dryFilters })
        if (*each != nullptr)
            (*each)->reset();

    for (auto& channel : channels)
    {
        for (auto& curve : channel.curves)
            curve.reset();

        for (auto* curve : { &channel.straight, &channel.outside, &channel.dryStraight })
            curve->reset();

        for (auto* crossover : { &channel.low, &channel.high, &channel.dryLow, &channel.dryHigh })
            crossover->reset();

        for (auto* filter : { &channel.bentHighPass, &channel.lowTilt, &channel.highTilt })
            filter->reset();

        for (auto* filter : { &channel.offsets[0], &channel.offsets[1], &channel.joining })
            filter->reset();

        channel.padded.fill (0.0f);
        channel.dryPadded.fill (0.0f);
        channel.late.reset();
        channel.dryLate.reset();
    }

    for (auto& point : points)
        point.reset();

    pointLevels.fill (0.0f);
    restedFor.fill (2 * dsp::AntialiasedCurve::delay);
    paddedAt = 0;
    lastLow = lastHigh = -1.0f;
    lastTilt = -2.0f;
    lastBias = 0.0f;
    dryInStep = false;
    joins = false;
}

void Saturator::Path::setJoinCorner (float hertz) noexcept
{
    joinCorner = hertz;
    joinFilter = dsp::makeFilter (dsp::FilterShape::highPass, hertz, rate, butterworthQ);
}

void Saturator::Path::startJoining() noexcept
{
    joins = true;
    setJoinCorner ((float) joinStartFrequency);

    for (auto& channel : channels)
        channel.joining.reset();
}

void Saturator::Path::dropJoining (int from, int to) noexcept
{
    for (auto& channel : channels)
        channel.offsets[(size_t) to] = channel.offsets[(size_t) from];

    joins = false;
}

void Saturator::Path::save (OffsetStates& states) const noexcept
{
    for (size_t c = 0; c < channels.size(); ++c)
    {
        states.offsets[c] = channels[c].offsets;
        states.joining[c] = channels[c].joining;
    }

    states.joinCorner = joinCorner;
    states.joins = joins;
}

void Saturator::Path::load (const OffsetStates& states) noexcept
{
    for (size_t c = 0; c < channels.size(); ++c)
    {
        channels[c].offsets = states.offsets[c];
        channels[c].joining = states.joining[c];
    }

    joins = states.joins;

    if (joins)
        setJoinCorner (states.joinCorner);
}

void Saturator::Path::startSlot (int index, Shape slotShape, float pointValue) noexcept
{
    const auto s = (size_t) index;
    points[s].reset();
    pointLevels[s] = 0.0f;
    restedFor[s] = 2 * dsp::AntialiasedCurve::delay;
    lastBias = pointValue;

    for (auto& channel : channels)
    {
        channel.curves[s].reset();
        channel.offsets[s].reset();
    }

    // Off its middle, the curve and the one beside it that plays its working point alone start as if they had rested there,
    // so that the first samples aren't the way up to it.
    if (slotShape == Shape::crush || juce::exactlyEqual (pointValue, 0.0f))
        return;

    for (int i = 0; i < 2 * dsp::AntialiasedCurve::delay; ++i)
    {
        pointLevels[s] = playShape (slotShape, points[s], pointValue);

        for (auto& channel : channels)
            playShape (slotShape, channel.curves[s], pointValue);
    }
}

void Saturator::Path::startSplit (const Step& now) noexcept
{
    for (auto& channel : channels)
    {
        for (auto* curve : { &channel.straight, &channel.outside })
            curve->reset();

        for (auto* crossover : { &channel.low, &channel.high, &channel.dryLow, &channel.dryHigh })
            crossover->reset();

        channel.bentHighPass.reset();
    }

    setStep (now);
}

void Saturator::Path::setStep (const Step& now) noexcept
{
    if (! juce::exactlyEqual (now.low, lastLow))
    {
        lastLow = now.low;
        channels[0].low.setFrequency (now.low, rate);
        highPass = dsp::makeFilter (dsp::FilterShape::highPass, now.low, rate, butterworthQ);

        for (auto& channel : channels)
        {
            channel.low.setFrequencyAs (channels[0].low);
            channel.dryLow.setFrequencyAs (channels[0].low);
        }
    }

    if (! juce::exactlyEqual (now.high, lastHigh))
    {
        lastHigh = now.high;
        channels[0].high.setFrequency (now.high, rate);

        for (auto& channel : channels)
        {
            channel.high.setFrequencyAs (channels[0].high);
            channel.dryHigh.setFrequencyAs (channels[0].high);
        }
    }

    // An edge coming in from nothing: its filters start from silence.
    for (auto& channel : channels)
    {
        if (now.lowStarts)
        {
            channel.low.reset();
            channel.dryLow.reset();
            channel.bentHighPass.reset();
        }

        if (now.highStarts)
        {
            channel.high.reset();
            channel.dryHigh.reset();
        }
    }
}

void Saturator::Path::setTilt (float now) noexcept
{
    if (juce::exactlyEqual (now, lastTilt))
        return;

    lastTilt = now;
    lowTilt = dsp::makeFilter (dsp::FilterShape::lowShelf, tiltFrequency, rate, 0.5, -tiltDecibels * now);
    highTilt = dsp::makeFilter (dsp::FilterShape::highShelf, tiltFrequency, rate, 0.5, tiltDecibels * now);
}

void Saturator::prepare (double newSampleRate, int maximumBlockSize)
{
    sampleRate = newSampleRate;
    capacity = std::max (1, maximumBlockSize);
    dsp::TubeCurve::prepare();

    // Every Quality made ready at once, so that a change of it while the song plays allocates nothing: filters to 2, 4 or 8
    // times the rate and back, polyphase half-band ones that keep the latency short and whole.
    for (int q = 0; q < numQualities; ++q)
    {
        auto& path = paths[(size_t) q];
        path.factor = 2 << q;
        path.rate = sampleRate * path.factor;
        path.padding = (path.factor - dsp::AntialiasedCurve::delay % path.factor) % path.factor;
        path.ownLatency = getOwnLatency (q);

        path.offsetFilter = dsp::makeFilter (dsp::FilterShape::highPass, dcBlockerFrequency, path.rate, butterworthQ);
        path.setJoinCorner ((float) dcBlockerFrequency);

        for (auto* filters : { &path.filters, &path.dryFilters })
        {
            *filters = std::make_unique<juce::dsp::Oversampling<float>> (
                2, (size_t) q + 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
            (*filters)->initProcessing ((size_t) capacity);
        }
    }

    // Every Quality as late as the latest, which the others wait for (DelayLine late, sized for it).
    latency = getLatency();

    for (auto& path : paths)
    {
        path.delay = std::max (0, latency - path.ownLatency);

        for (auto& channel : path.channels)
        {
            channel.late.prepare (path.delay + 1);
            channel.dryLate.prepare (path.delay + 1);
        }
    }

    smoothing = (float) (1.0 - std::exp (-1.0 / (glideSeconds * sampleRate)));
    fadePerSample = (float) (1.0 / (fadeSeconds * sampleRate));
    edgeFadePerSample = fadePerSample;
    shapeFadePerSample = (float) (1.0 / (shapeFadeSeconds * sampleRate));
    octavesPerSample = (float) (octavesPerSecond / sampleRate);
    listenStep = (float) (1.0 / (listenFadeSeconds * sampleRate));
    dcStep = (float) (1.0 / (dcFadeSeconds * sampleRate));
    joinGlide = (float) ((1.0 / dcBlockerFrequency - 1.0 / joinStartFrequency) / (joinGlideSeconds * sampleRate));
    warmUp = std::max (256, (int) std::lround (warmSeconds * sampleRate));
    low.off = 5.0f;
    high.off = (float) (highOffRatio * sampleRate);

    controls.allocate (capacity);
    steps.assign ((size_t) capacity + 1, Step {});
    spare.setSize (2, capacity);
    spareDry.setSize (2, capacity);
    reset();
}

void Saturator::reset()
{
    for (auto& path : paths)
        path.reset();

    active = 0;
    next = -1;
    warmed = 0;
    qualityFade = 0.0f;
    slotFading = false;
    slotFade = 0.0f;
    slotWarmed = 0;
    dcShares.fill (0.0f);
    joining = false;
    joinCorner = (float) dcBlockerFrequency;
    bandShare = 0.0f;
    splitting = false;
    listenShare = 0.0f;
    lastMix = 1.0f;

    for (auto* glide : { &driveDecibels, &autoShare, &outputGain, &bias, &tilt })
        glide->reset();
}

bool Saturator::isLopsided (int index, float targetBias) const noexcept
{
    const auto slotShape = slotShapes[(size_t) index];
    return slotShape == Shape::tube || (slotShape != Shape::crush && (bias.value > 0.0f || targetBias > 0.0f));
}

void Saturator::updateSlopes (int index, float atBias) noexcept
{
    const auto s = (size_t) index;
    const auto slotShape = slotShapes[s];

    if (slotShape == slopedShapes[s] && juce::exactlyEqual (atBias, slopedAt[s]))
        return;

    if (slotShape != slopedShapes[s])
        middleSlopes[s] = slotShape == Shape::crush ? 1.0f : getSlope (slotShape, 0.0f);

    slopedShapes[s] = slotShape;
    slopedAt[s] = atBias;
    steepnesses[s] = getSteepness (slotShape, atBias);
}

int Saturator::getBandSettling() const noexcept
{
    if (! splitting)
        return 0;

    auto lowest = std::numeric_limits<float>::max();

    for (const auto* edge : { &low, &high })
        if (edge->on || edge->amount > 0.0f)
            lowest = std::min (lowest, std::max (edge->frequency, lowestFrom)); // one fading out of hearing as Low Cut's lowest

    return lowest < std::numeric_limits<float>::max() ? (int) std::lround (bandSettlingCycles / lowest * sampleRate) : 0;
}

Played Saturator::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;
    const auto numChannels = std::min (block.numChannels, 2);

    if (paths[0].filters == nullptr || numChannels <= 0 || block.numSamples <= 0)
        return restsOnceQuiet;

    // What came in, for the mix: only while the mix uses it (it starts from silence then, as the mix leaves 100 %); with the
    // mix all the saturator's own sound, nothing reads it.
    const auto usesDry = block.dry != nullptr && (values[mix] < 1.0f || lastMix < 1.0f);
    lastMix = values[mix];

    // In stretches as long as the block it was prepared for, at most, each ending where a fade to a shape or a Quality has
    // finished (play()), so that a change waiting for it starts on the same sample whatever the blocks.
    for (int done = 0; done < block.numSamples;)
    {
        const auto length = std::min (capacity, block.numSamples - done);
        float* channels[2] = { block.channels[0] + done, numChannels > 1 ? block.channels[1] + done : nullptr };
        float* dry[2] = { nullptr, nullptr };

        if (usesDry)
        {
            dry[0] = block.dry[0] + done;
            dry[1] = numChannels > 1 ? block.dry[1] + done : nullptr;
        }

        done += play (channels, dry, numChannels, length, values, usesDry);
    }

    return restsOnceQuiet;
}

Saturator::Step Saturator::getEdgesNow() const noexcept
{
    Step now;
    now.low = low.frequency;
    now.high = high.frequency;
    return now;
}

// A path that plays, and one warming up beside it.
template <typename Action>
void Saturator::forEachPlaying (Action&& action)
{
    action (paths[(size_t) active]);

    if (next >= 0)
        action (paths[(size_t) next]);
}

// The first stretch since a reset (its glides not yet aimed): the glides start where they are set, and the rest with them.
void Saturator::startWhereSet (Shape wantedShape, float targetBias, bool wantsBand, std::span<const float> values) noexcept
{
    driveGain = dsp::decibelsToGain (driveDecibels.value);
    slotShapes[(size_t) slot] = wantedShape;
    dcShares[(size_t) slot] = isLopsided (slot, targetBias) ? 1.0f : 0.0f;
    bandShare = wantsBand ? 1.0f : 0.0f;
    splitting = wantsBand;
    listenShare = 0.0f;
    low.snap();
    high.snap();
    active = getQualityIndex (values);
    auto& path = paths[(size_t) active];
    path.reset();
    path.startSlot (slot, wantedShape, bias.value);
    path.setStep (getEdgesNow());
    path.setTilt (tilt.value);

    if (splitting)
        path.startSplit (getEdgesNow());
}

// Another shape: it starts in the other slot, its DC blocker joining the one playing's (Path::startJoining()), plays unheard
// while its curve settles, and the sound fades to it.
void Saturator::startShape (Shape wantedShape, float targetBias) noexcept
{
    const auto other = 1 - slot;
    slotShapes[(size_t) other] = wantedShape;
    slotFading = true;
    slotFade = 0.0f;
    slotWarmed = 0;
    dcShares[(size_t) other] = isLopsided (other, targetBias) ? 1.0f : 0.0f;
    forEachPlaying (
        [&] (Path& path)
        {
            path.startSlot (other, wantedShape, bias.value);
            path.startJoining();
        });
    joining = true;
    joinCorner = (float) joinStartFrequency;
}

// The band switched on: its filters start, and the sound fades to it.
void Saturator::startBand() noexcept
{
    splitting = true;
    forEachPlaying ([&] (Path& path) { path.startSplit (getEdgesNow()); });
}

// Another Quality: it starts beside the one playing, plays unheard while its filters settle (the band's, from rest, as long
// as the lowest takes), takes the DC blockers of the one playing as they are then, and the sound fades to it.
void Saturator::startQuality (int wanted) noexcept
{
    next = wanted;
    warmed = 0;
    qualityFade = 0.0f;
    qualityWarmUp = std::max (warmUp, getBandSettling());
    auto& path = paths[(size_t) next];
    path.reset();
    path.startSlot (slot, slotShapes[(size_t) slot], bias.value);

    if (slotFading)
        path.startSlot (1 - slot, slotShapes[(size_t) (1 - slot)], bias.value);

    path.setStep (getEdgesNow());
    path.setTilt (tilt.value);

    if (splitting)
        path.startSplit (getEdgesNow());
}

// The stretch through the Quality that plays, and through one warming up beside it, which the sound fades to.
void Saturator::playPaths (float* const* channels, float* const* dry, int numChannels, int length, bool usesDry)
{
    // What came in, for the one warming up.
    if (next >= 0)
    {
        for (int channel = 0; channel < numChannels; ++channel)
        {
            spare.copyFrom (channel, 0, channels[channel], length);

            if (usesDry)
                spareDry.copyFrom (channel, 0, dry[channel], length);
        }
    }

    playPath (paths[(size_t) active], channels, dry, numChannels, length, usesDry);

    if (next >= 0)
    {
        auto* const* nextChannels = spare.getArrayOfWritePointers();
        auto* const* nextDry = spareDry.getArrayOfWritePointers();
        playPath (paths[(size_t) next], nextChannels, nextDry, numChannels, length, usesDry);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            for (int i = 0; i < length; ++i)
            {
                const auto q = controls.qualityFade[(size_t) i];
                channels[channel][i] += q * (nextChannels[channel][i] - channels[channel][i]);

                if (usesDry)
                    dry[channel][i] += q * (nextDry[channel][i] - dry[channel][i]);
            }
        }
    }
}

// What has finished fading. A new shape's DC blocker joining the one playing's needs the old shape played until it has
// (Path::startJoining()), while either is heard; while neither is (two even shapes), the new shape takes the old one's as it
// is, settled on the sound, and the slots swap as the fade ends.
void Saturator::endFades (float targetBias, bool wantsBand) noexcept
{
    if (canSwapSlots (targetBias))
    {
        if (joining)
        {
            forEachPlaying ([this] (Path& path) { path.dropJoining (slot, 1 - slot); });
            joining = false;
        }

        dcShares[(size_t) slot] = 0.0f;
        slot = 1 - slot;
        slotFading = false;
        slotFade = 0.0f;
    }

    if (next >= 0 && qualityFade >= 1.0f)
    {
        active = next;
        next = -1;
        qualityFade = 0.0f;
    }

    if (splitting && ! wantsBand && bandShare <= 0.0f)
        splitting = false;
}

int Saturator::play (float* const* channels, float* const* dry, int numChannels, int most, std::span<const float> values, bool usesDry)
{
    const auto wantedShape = getShape (values);
    const auto targetBias = wantedShape == Shape::crush ? 0.0f : mostBias * std::clamp (values[colour], 0.0f, 1.0f);
    const auto wantsBand = isOn (values, band);
    const auto edges = getBand (values);
    low.on = edges.hasLow;
    low.target = edges.hasLow ? edges.from : low.off;
    high.on = edges.hasHigh;
    high.target = edges.hasHigh ? edges.to : high.off;

    const Targets targets { .decibels = values[drive],
                            .autoShare = isOn (values, autoGain) ? 1.0f : 0.0f,
                            .output = dsp::decibelsToGain (values[output]),
                            .bias = targetBias,
                            .tilt = std::clamp (values[tone], -1.0f, 1.0f) };

    // Its glides aimed where its values set them; not aimed before, this is the first stretch since a reset.
    const auto starts = ! driveDecibels.isAimed();
    driveDecibels.aim (targets.decibels);
    autoShare.aim (targets.autoShare);
    outputGain.aim (targets.output);
    bias.aim (targets.bias);
    tilt.aim (targets.tilt);

    if (starts)
        startWhereSet (wantedShape, targetBias, wantsBand, values);

    // While the band's filters are out, its edges are where they are set, ready for it.
    if (! splitting)
    {
        low.snap();
        high.snap();
    }

    // What its values ask for that it fades to: another shape, the band, another Quality.
    if (! slotFading && wantedShape != slotShapes[(size_t) slot])
        startShape (wantedShape, targetBias);

    if (wantsBand && ! splitting)
        startBand();

    if (const auto wanted = getQualityIndex (values); next < 0 && wanted != active)
        startQuality (wanted);

    const auto length = workOutControls (most, values, targets);
    playPaths (channels, dry, numChannels, length, usesDry);
    endFades (targetBias, wantsBand);
    return length;
}

float Saturator::getJoinCornerAfter (float corner) const noexcept
{
    const auto lower = 1.0f / (1.0f / corner + joinGlide);
    return lower < (float) dcBlockerFrequency + 0.01f ? (float) dcBlockerFrequency : lower;
}

bool Saturator::canSwapSlots (float targetBias) const noexcept
{
    if (! slotFading || slotFade < 1.0f)
        return false;

    const auto heard = isLopsided (0, targetBias) || isLopsided (1, targetBias) || dcShares[0] > 0.0f || dcShares[1] > 0.0f;
    return ! joining || ! heard;
}

// What each sample of the stretch plays by (Controls), until a fade or a slot needs a stretch of its own. Where nothing moves
// after the stretch's first sample (isStill()), the rest copy it: anything new that moves from sample to sample is one more
// thing isStill() must find at rest, or the copies would hold it still.
int Saturator::workOutControls (int length, std::span<const float> values, const Targets& targets)
{
    const auto targetBias = targets.bias;
    const auto wantedBand = isOn (values, band) ? 1.0f : 0.0f;
    const auto wantedListen = isPlayingBand() ? 1.0f : 0.0f;
    const std::array<bool, 2> lopsided { isLopsided (0, targetBias), isLopsided (1, targetBias) };
    numSteps = 0;
    handOverAt = -1;

    for (int i = 0; i < length; ++i)
    {
        // The band's edges move on a sample: where they moved, the filters at them are worked out again.
        if (splitting)
        {
            low.move (edgeFadePerSample, octavesPerSample);
            high.move (edgeFadePerSample, octavesPerSample);
        }

        if (numSteps == 0 || low.starts || high.starts || ! juce::exactlyEqual (low.frequency, steps[(size_t) numSteps - 1].low)
            || ! juce::exactlyEqual (high.frequency, steps[(size_t) numSteps - 1].high))
        {
            auto& now = steps[(size_t) numSteps++];
            now.at = i;
            now.low = low.frequency;
            now.high = high.frequency;
            now.lowStarts = splitting && low.starts;
            now.highStarts = splitting && high.starts;
        }

        {
            const auto at = (size_t) i;

            if (! driveDecibels.isAt (targets.decibels))
            {
                driveDecibels.step (targets.decibels, smoothing, 1.0e-4f);
                driveGain = dsp::decibelsToGain (driveDecibels.value);
            }

            if (! autoShare.isAt (targets.autoShare))
                autoShare.step (targets.autoShare, smoothing, 1.0e-6f);

            if (! outputGain.isAt (targets.output))
                outputGain.step (targets.output, smoothing, 1.0e-7f);

            if (! bias.isAt (targetBias))
                bias.step (targetBias, smoothing, 1.0e-6f);

            if (! tilt.isAt (targets.tilt))
                tilt.step (targets.tilt, smoothing, 1.0e-5f);

            if (slotFading)
            {
                if (slotWarmed < warmUp)
                    ++slotWarmed;
                else
                    slotFade = std::min (1.0f, slotFade + shapeFadePerSample);
            }

            // The joining DC blocker's glide, as each path plays it (playPath()): it has joined where it reached its corner.
            if (joining)
            {
                if (joinCorner <= (float) dcBlockerFrequency)
                    joining = false;
                else
                    joinCorner = getJoinCornerAfter (joinCorner);
            }

            bandShare += std::clamp (wantedBand - bandShare, -fadePerSample, fadePerSample);
            listenShare += std::clamp (wantedListen - listenShare, -listenStep, listenStep);

            if (next >= 0)
            {
                if (warmed < qualityWarmUp)
                {
                    if (++warmed == qualityWarmUp)
                        handOverAt = i;
                }
                else
                    qualityFade = std::min (1.0f, qualityFade + fadePerSample);
            }

            controls.drive[at] = driveGain;
            controls.output[at] = outputGain.value;
            controls.bias[at] = bias.value;
            controls.tilt[at] = tilt.value;
            controls.slotFade[at] = slotFading ? getEased (slotFade) : 0.0f;
            controls.bandShare[at] = getEased (bandShare);
            controls.lowShare[at] = getEased (low.amount);
            controls.highShare[at] = getEased (high.amount);
            controls.listen[at] = getEased (listenShare);
            controls.qualityFade[at] = next >= 0 ? getEased (qualityFade) : 0.0f;

            // Auto Gain takes the drive back off: quiet parts, which the curve leaves straight, keep their level.
            const auto back = 1.0f - autoShare.value + autoShare.value / driveGain;

            for (int s = 0; s < 2; ++s)
            {
                const auto index = (size_t) s;
                auto& dcShare = dcShares[index];
                dcShare += std::clamp ((lopsided[index] ? 1.0f : 0.0f) - dcShare, -dcStep, dcStep);
                controls.dcShare[index][at] = getEased (dcShare);

                if (slotShapes[index] == Shape::crush)
                {
                    controls.steepness[index][at] = 1.0f;
                    controls.back[index][at] = 1.0f;
                    controls.straightGain[index][at] = 1.0f;
                    continue;
                }

                // Worked out again only as the working point or the shape moves.
                updateSlopes (s, bias.value);
                controls.steepness[index][at] = steepnesses[index];
                controls.back[index][at] = back;
                controls.straightGain[index][at] = driveGain * middleSlopes[index] * back;
            }

            // A fade that ends here ends the stretch, so that the slots (or the Qualities) swap on this sample, and a change
            // waiting for them starts on the next, whatever the blocks.
            if (canSwapSlots (targetBias) || (next >= 0 && qualityFade >= 1.0f))
                return i + 1;

            // Where nothing moves from here on, every later sample of the stretch works out what this one did: it is copied.
            if (i == 0 && isStill (targets, wantedBand, wantedListen, lopsided))
            {
                controls.copyFirst (length);
                return length;
            }
        }
    }

    return length;
}

bool Saturator::isStill (const Targets& targets, float wantedBand, float wantedListen, const std::array<bool, 2>& lopsided) const noexcept
{
    // An edge that stays: at its place, and faded all the way in or out.
    const auto stays = [] (const Edge& edge)
    { return ! edge.starts && juce::exactlyEqual (edge.frequency, edge.target) && (edge.on ? edge.amount >= 1.0f : edge.amount <= 0.0f); };

    return driveDecibels.isAt (targets.decibels) && autoShare.isAt (targets.autoShare) && outputGain.isAt (targets.output)
           && bias.isAt (targets.bias) && tilt.isAt (targets.tilt) && ! slotFading && ! joining && next < 0
           && juce::exactlyEqual (bandShare, wantedBand) && juce::exactlyEqual (listenShare, wantedListen)
           && juce::exactlyEqual (dcShares[0], lopsided[0] ? 1.0f : 0.0f) && juce::exactlyEqual (dcShares[1], lopsided[1] ? 1.0f : 0.0f)
           && (! splitting || (stays (low) && stays (high)));
}

// What a path plays a sample of the sound's rate by, at the curve's rate: the stretch's slots and band, its samples at the
// curve's rate, and the sample's controls (Controls).
struct Saturator::PathSample
{
    int numChannels = 0;
    bool usesDry = false;
    int playing = 0, other = 1; // the slot that plays, and the other
    Shape playingShape = Shape::soft, otherShape = Shape::soft;
    bool both = false;                     // the other fades in
    bool split = false;                    // the band's filters play
    int factor = 2;                        // the path's, samples at the curve's rate to one of the sound's
    std::array<float*, 2> fast {}, dry {}; // each channel's samples at the curve's rate, and the copy's

    size_t at = 0; // the sample, in the stretch
    float gain = 1.0f, out = 1.0f, point = 0.0f, fade = 0.0f, share = 0.0f, lowShare = 0.0f, highShare = 0.0f, heard = 1.0f;
    float straightGain = 1.0f, highPassShare = 0.0f;
};

// The copy of what came in, for the mix, going through a path's filters again: from rest, as the sound did.
void Saturator::startDryWay (Path& path) noexcept
{
    path.dryFilters->reset();

    for (auto& channel : path.channels)
    {
        channel.dryStraight.reset();
        channel.dryLow.reset();
        channel.dryHigh.reset();
        channel.dryPadded.fill (0.0f);
        channel.dryLate.reset();
    }
}

// The two per-sample steps of playPath() below are forced inline, each reading what it needs of PathSample into locals
// before it stores anything, so that the loop does no more a sample than one function would.

// What moves on a path at a sample of the sound's rate besides the sound: the working point, a Quality's hand-over and a
// shape's joining DC blocker.
forcedinline void Saturator::followFades (Path& path, int i, const PathSample& now) noexcept
{
    const auto point = now.point;
    const auto playing = now.playing, other = now.other;
    const auto both = now.both;

    // The working point glides where Colour puts it: what the curve makes of it alone is taken off what it makes of the
    // sound there, played the same way beside it while the point moves, so that it is as late and as smooth.
    if (! juce::exactlyEqual (point, path.lastBias))
    {
        path.lastBias = point;
        path.restedFor.fill (0);
    }

    // A Quality warmed up beside the one playing takes its DC blockers as they are here, settled on the sound.
    if (i == handOverAt)
    {
        if (&path == &paths[(size_t) active])
            path.save (handedOver);
        else
            path.load (handedOver);
    }

    // A shape's DC blocker joining the one playing glides down to its corner; there the two become the new shape's own.
    if (path.joins)
    {
        if (! both)
        {
            path.joins = false;
        }
        else if (path.joinCorner <= (float) dcBlockerFrequency)
        {
            // The same filter now, and a linear one: the sum of what the two hold is what one fed the sum holds.
            for (auto& channel : path.channels)
            {
                channel.offsets[(size_t) other].ic1 = channel.offsets[(size_t) playing].ic1 + channel.joining.ic1;
                channel.offsets[(size_t) other].ic2 = channel.offsets[(size_t) playing].ic2 + channel.joining.ic2;
            }

            path.joins = false;
        }
        else
        {
            path.setJoinCorner (getJoinCornerAfter (path.joinCorner));
        }
    }
}

// A sample of the sound's rate, at the curve's rate: each of its samples there through the band, the curve and the tone, on
// each channel, and the copy of what came in the same way. playCurveInPasses() plays the common stretch through the same
// sums in passes: a change to what a sample goes through here is made there too, or the two no longer play the same samples
// (the saturator's hashes in tests/SaturatorTests.cpp tell).
forcedinline void Saturator::playAtCurveRate (Path& path, int i, const PathSample& now) noexcept
{
    const auto factor = now.factor;
    const auto fastChannels = now.fast, fastDryChannels = now.dry;
    const auto numChannels = now.numChannels;
    const auto usesDry = now.usesDry;
    const auto playing = now.playing, other = now.other;
    const auto playingShape = now.playingShape, otherShape = now.otherShape;
    const auto both = now.both;
    const auto split = now.split;
    const auto at = now.at;
    const auto gain = now.gain, out = now.out, point = now.point;
    const auto fade = now.fade, share = now.share;
    const auto lowShare = now.lowShare, highShare = now.highShare, heard = now.heard;
    const auto straightGain = now.straightGain;
    const auto highPassShare = now.highPassShare;
    const auto joins = path.joins;

    for (int k = 0; k < factor; ++k)
    {
        const auto j = (size_t) (i * factor + k);

        for (int s = 0; s < 2; ++s)
        {
            const auto slotShape = slotShapes[(size_t) s];

            if ((s == other && ! both) || slotShape == Shape::crush || path.restedFor[(size_t) s] >= 2 * dsp::AntialiasedCurve::delay)
                continue;

            path.pointLevels[(size_t) s] = playShape (slotShape, path.points[(size_t) s], point);
            ++path.restedFor[(size_t) s];
        }

        ++path.paddedAt;

        for (int c = 0; c < numChannels; ++c)
        {
            auto& state = path.channels[(size_t) c];
            auto* samples = fastChannels[(size_t) c];
            const auto x = samples[j];
            auto into = x, outside = 0.0f;

            // The band, split off at its edges: what is above Low Cut and below High Cut goes into the curve, and what is outside
            // it waits beside the curve as a straight line, turned by the other crossover's all-pass as the band is.
            if (split)
            {
                auto above = x, below = 0.0f;

                if (lowShare > 0.0f)
                {
                    const auto bands = state.low.process (x);
                    above = x + lowShare * (bands.high - x);
                    below = lowShare * bands.low;
                }

                auto inBand = above, top = 0.0f;

                if (highShare > 0.0f)
                {
                    const auto bands = state.high.process (above);
                    inBand = above + highShare * (bands.low - above);
                    top = highShare * bands.high;
                    below += highShare * (state.high.processAllPass (below) - below);
                }

                into = x + share * (inBand - x);
                outside = share * (below + top);
            }

            // Into the curve, around its working point, or rounded to Crush's steps; its offset taken off where it is
            // lopsided; the drive taken back off as Auto Gain says; faded from one shape to another. The DC blocker
            // plays all along, so that it has settled on the sound when the curve becomes lopsided and the sound fades
            // to its way; while the curve is even, the sound goes round it, as it came.
            const auto playCurveOf = [&] (int s, Shape slotShape)
            {
                const auto index = (size_t) s;
                auto& curve = state.curves[index];

                if (slotShape == Shape::crush)
                {
                    const auto step = gain / crushLevels;
                    return playShape (slotShape, curve, into / step) * step;
                }

                return (playShape (slotShape, curve, into * gain + point) - path.pointLevels[index]) * controls.steepness[index][at];
            };

            const auto finish = [&] (int s, float y, float blockedY)
            {
                const auto index = (size_t) s;

                if (const auto blocked = controls.dcShare[index][at]; blocked > 0.0f)
                    y += blocked * (blockedY - y);

                return y * controls.back[index][at];
            };

            const auto playingY = playCurveOf (playing, playingShape);
            const auto playingBlocked = state.offsets[(size_t) playing].process (playingY, path.offsetFilter);
            auto played = finish (playing, playingY, playingBlocked);

            if (both)
            {
                // A shape joining: the one playing's DC blocker, and another on what it plays differently.
                const auto otherY = playCurveOf (other, otherShape);
                const auto otherBlocked = joins ? playingBlocked + state.joining.process (otherY - playingY, path.joinFilter)
                                                : state.offsets[(size_t) other].process (otherY, path.offsetFilter);
                const auto otherPlayed = finish (other, otherY, otherBlocked);
                played += fade * (otherPlayed - played);
            }

            auto sound = played, around = 0.0f;

            // What the curve bent of the band (what it played, less the band as a straight line would play it) through a
            // high-pass at Low Cut, so that what it makes under the band stays out; the band itself as it came.
            if (split)
            {
                const auto straight = state.straight.process (into, dsp::StraightCurve {}) * straightGain;
                auto bent = played - straight;

                if (highPassShare > 0.0f)
                    bent += highPassShare * (state.bentHighPass.process (bent, path.highPass) - bent);

                sound = straight + bent;
                around = state.outside.process (outside, dsp::StraightCurve {});
            }

            sound = state.highTilt.process (state.lowTilt.process (sound, path.lowTilt), path.highTilt);
            auto y = sound * out + heard * around;

            // As many samples later as make its way a whole number of the sound's samples.
            if (path.padding > 0)
            {
                state.padded[path.paddedAt & 7u] = y;
                y = state.padded[(path.paddedAt - (unsigned) path.padding) & 7u];
            }

            samples[j] = y;

            if (usesDry)
            {
                auto* drySamples = fastDryChannels[(size_t) c];
                auto v = drySamples[j];

                if (split)
                {
                    auto turned = v;

                    if (lowShare > 0.0f)
                        turned += lowShare * (state.dryLow.processAllPass (turned) - turned);

                    if (highShare > 0.0f)
                        turned += highShare * (state.dryHigh.processAllPass (turned) - turned);

                    v += share * (turned - v);
                }

                v = state.dryStraight.process (v, dsp::StraightCurve {});

                if (path.padding > 0)
                {
                    state.dryPadded[path.paddedAt & 7u] = v;
                    v = state.dryPadded[(path.paddedAt - (unsigned) path.padding) & 7u];
                }

                drySamples[j] = v;
            }
        }
    }
}

// As late as the latency set by hand, where a path's Quality comes sooner.
void Saturator::delayToLatency (Path& path, float* const* channels, float* const* dry, int numChannels, int length, bool usesDry) noexcept
{
    for (int c = 0; c < numChannels; ++c)
    {
        auto& state = path.channels[(size_t) c];

        for (int i = 0; i < length; ++i)
        {
            state.late.push (channels[c][i]);
            channels[c][i] = state.late.read (path.delay);

            if (usesDry)
            {
                state.dryLate.push (dry[c][i]);
                dry[c][i] = state.dryLate.read (path.delay);
            }
        }
    }
}

bool Saturator::canPlayInPasses (const Path& path, const PathSample& now, int length) const noexcept
{
    if (now.both || now.split || now.usesDry || handOverAt >= 0)
        return false;

    // The working point where it has rested: followFades() and playAtCurveRate() play its curve beside the sound while it
    // moves and for a moment after.
    const auto point = path.lastBias;

    for (size_t i = 0; i < (size_t) length; ++i)
        if (! juce::exactlyEqual (controls.bias[i], point))
            return false;

    return now.playingShape == Shape::crush || path.restedFor[(size_t) now.playing] >= 2 * dsp::AntialiasedCurve::delay;
}

void Saturator::playInPasses (Path& path, const PathSample& now, int length) noexcept
{
    const auto total = length * now.factor;

    for (int from = 0; from < total; from += passLength)
    {
        const auto to = std::min (total, from + passLength);

        switch (now.playingShape)
        {
            case Shape::tape:
                playCurveInPasses<dsp::TapeCurve> (path, now, from, to);
                break;
            case Shape::tube:
                playCurveInPasses<dsp::TubeCurve> (path, now, from, to);
                break;
            case Shape::hard:
                playCurveInPasses<dsp::HardCurve> (path, now, from, to);
                break;
            case Shape::fold:
                playCurveInPasses<dsp::FoldCurve> (path, now, from, to);
                break;
            case Shape::crush:
                playCurveInPasses<dsp::CrushCurve> (path, now, from, to);
                break;
            case Shape::soft:
                playCurveInPasses<dsp::SoftCurve> (path, now, from, to);
                break;
        }
    }
}

// The samples from `from` to `to` at the curve's rate, each through what playAtCurveRate() plays it through where only the
// playing slot plays, without the band and the copy for the mix: the same sums in the same order on each sample, so the
// same samples. A change to what a sample goes through in playAtCurveRate() is made here too.
template <typename Curve>
void Saturator::playCurveInPasses (Path& path, const PathSample& now, int from, int to) noexcept
{
    constexpr auto crushes = std::is_same_v<Curve, dsp::CrushCurve>;
    const auto shift = std::countr_zero ((unsigned) now.factor); // a sample at the curve's rate to the sound's
    const auto playing = (size_t) now.playing;
    const auto point = path.lastBias;
    const auto pointLevel = path.pointLevels[playing];
    const auto count = to - from;
    const auto& steepness = controls.steepness[playing];

    for (int c = 0; c < now.numChannels; ++c)
    {
        const auto* samples = now.fast[(size_t) c];
        auto& curve = path.channels[(size_t) c].curves[playing];
        auto& curved = passCurved[(size_t) c];

        // Into the curve, and its integral there: no sample waits for another.
        for (int n = 0; n < count; ++n)
        {
            const auto j = from + n;
            const auto gain = controls.drive[(size_t) (j >> shift)];
            float input = 0.0f;

            if constexpr (crushes)
            {
                const auto step = gain / crushLevels;
                input = samples[j] / step;
            }
            else
            {
                input = samples[j] * gain + point;
            }

            passInputs[(size_t) n] = input;
            passIntegrals[(size_t) n] = Curve::integral ((double) input);
        }

        // The averaging, from one sample to the next.
        for (int n = 0; n < count; ++n)
        {
            const auto at = (size_t) ((from + n) >> shift);
            const auto played = curve.processIntegral ((double) passInputs[(size_t) n], passIntegrals[(size_t) n], Curve {});

            if constexpr (crushes)
                curved[(size_t) n] = played * (controls.drive[at] / crushLevels);
            else
                curved[(size_t) n] = (played - pointLevel) * steepness[at];
        }
    }

    // The DC blocker, the drive taken back off, the tone and the output, both channels side by side.
    const auto& dcShare = controls.dcShare[playing];
    const auto& back = controls.back[playing];
    constexpr auto around = 0.0f; // what is outside the band: none
    auto paddedAt = path.paddedAt;

    for (int n = 0; n < count; ++n)
    {
        const auto j = from + n;
        const auto at = (size_t) (j >> shift);
        const auto out = controls.output[at], heard = 1.0f - controls.listen[at], blocked = dcShare[at];
        path.setTilt (controls.tilt[at]); // worked out again where it moved
        ++paddedAt;

        for (int c = 0; c < now.numChannels; ++c)
        {
            auto& state = path.channels[(size_t) c];
            const auto playingY = passCurved[(size_t) c][(size_t) n];
            const auto playingBlocked = state.offsets[playing].process (playingY, path.offsetFilter);
            auto y = playingY;

            if (blocked > 0.0f)
                y += blocked * (playingBlocked - y);

            auto sound = y * back[at];
            sound = state.highTilt.process (state.lowTilt.process (sound, path.lowTilt), path.highTilt);
            auto value = sound * out + heard * around;

            if (path.padding > 0)
            {
                state.padded[paddedAt & 7u] = value;
                value = state.padded[(paddedAt - (unsigned) path.padding) & 7u];
            }

            now.fast[(size_t) c][j] = value;
        }
    }

    path.paddedAt = paddedAt;
}

void Saturator::playPath (Path& path, float* const* channels, float* const* dry, int numChannels, int length, bool usesDry)
{
    juce::dsp::AudioBlock<float> audio (channels, (size_t) numChannels, (size_t) length);
    auto fast = path.filters->processSamplesUp (audio);

    // The copy of what came in, for the mix: through the same filters, as late as the sound and its phase turned alike, a
    // straight line in the curve's place and the band's all-passes in its split's.
    if (usesDry && ! path.dryInStep)
        startDryWay (path);

    juce::dsp::AudioBlock<float> came;
    juce::dsp::AudioBlock<float> fastDry;

    if (usesDry)
    {
        came = juce::dsp::AudioBlock<float> (dry, (size_t) numChannels, (size_t) length);
        fastDry = path.dryFilters->processSamplesUp (came);
    }

    PathSample now { .numChannels = numChannels,
                     .usesDry = usesDry,
                     .playing = slot,
                     .other = 1 - slot,
                     .playingShape = slotShapes[(size_t) slot],
                     .otherShape = slotShapes[(size_t) (1 - slot)],
                     .both = slotFading,
                     .split = splitting,
                     .factor = path.factor };

    for (int c = 0; c < numChannels; ++c)
    {
        now.fast[(size_t) c] = fast.getChannelPointer ((size_t) c);

        if (usesDry)
            now.dry[(size_t) c] = fastDry.getChannelPointer ((size_t) c);
    }

    auto stepIndex = 0;
    const auto inPasses = canPlayInPasses (path, now, length);

    if (inPasses)
    {
        // What the loop below would do at its samples, done first: the band's edges move (where the band is out, they set
        // what nothing plays), and a joining DC blocker goes as no shape is beside the one playing (followFades()).
        while (stepIndex < numSteps)
            path.setStep (steps[(size_t) stepIndex++]);

        path.joins = false;
        playInPasses (path, now, length);
    }

    for (int i = 0; i < length && ! inPasses; ++i)
    {
        while (stepIndex < numSteps && steps[(size_t) stepIndex].at == i)
            path.setStep (steps[(size_t) stepIndex++]);

        const auto at = (size_t) i;
        const auto playing = (size_t) now.playing, other = (size_t) now.other;
        path.setTilt (controls.tilt[at]);
        now.at = at;
        now.gain = controls.drive[at];
        now.out = controls.output[at];
        now.point = controls.bias[at];
        now.fade = controls.slotFade[at];
        now.share = controls.bandShare[at];
        now.lowShare = controls.lowShare[at];
        now.highShare = controls.highShare[at];
        now.heard = 1.0f - controls.listen[at];
        now.straightGain =
            controls.straightGain[playing][at] + now.fade * (controls.straightGain[other][at] - controls.straightGain[playing][at]);
        now.highPassShare = now.share * now.lowShare;

        followFades (path, i, now);
        playAtCurveRate (path, i, now);
    }

    path.filters->processSamplesDown (audio);

    if (usesDry)
        path.dryFilters->processSamplesDown (came);

    path.dryInStep = usesDry;

    if (path.delay > 0)
        delayToLatency (path, channels, dry, numChannels, length, usesDry);
}
} // namespace phazite::devices
