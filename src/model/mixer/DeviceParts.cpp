// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceParts.h"
#include "devices/age/Age.h"
#include "devices/amp/Amp.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/DynamicsCurve.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "devices/tuner/Tuner.h"
#include "devices/vocoder/Vocoder.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Devices.h"
#include "model/commands/CommandRegistry.h"

#include <PhaziteText/model-mixer.h>

#include <iterator>

namespace phazite
{
namespace words = ::phazite::text::model::mixer;

namespace
{
    using Values = std::vector<std::pair<devices::DeviceParameter, float>>;

    struct Part
    {
        const char* typeID;
        text::Text name, synonyms;
        Values start;
    };

    // A dynamic band of the EQ over the sharp sounds of a voice, which turns them down as they get loud. Its other bands are as
    // the EQ starts: they do nothing.
    Values getDeEsser()
    {
        using devices::Equalizer;
        constexpr auto band = 5; // the sixth, which is the nearest as the EQ starts
        const auto field = [] (Equalizer::Field f) { return Equalizer::getParameterIndex (band, f); };

        return { { field (Equalizer::on), 1.0f },           { field (Equalizer::type), (float) Equalizer::BandType::bell },
                 { field (Equalizer::frequency), 7000.0f }, { field (Equalizer::q), 2.0f },
                 { field (Equalizer::dynamic), -8.0f },     { field (Equalizer::threshold), -32.0f } };
    }

    // The Compressor's curve as a gate: nothing under -50 dB, all of it from there on, over an edge of 1 dB. It opens at once,
    // stays open over a wave's zeros and closes slowly, so that what rings on isn't cut off.
    Values getGate()
    {
        using devices::Compressor;
        namespace curves = devices::curves;
        const auto closed = curves::axisForDecibels (-51.0f), open = curves::axisForDecibels (-50.0f);
        const float points[][2] { { 0.0f, 0.0f }, { closed, 0.0f }, { open, open }, { 1.0f, 1.0f } };
        Values values { { Compressor::mode, (float) Compressor::Mode::compress },
                        { Compressor::attack, 150.0f },
                        { Compressor::levelHold, 20.0f },
                        { Compressor::release, 1.0f },
                        { Compressor::points, (float) std::size (points) } };

        for (int i = 0; i < (int) std::size (points); ++i)
        {
            const auto place = [i] (curves::PointField f)
            { return devices::DeviceParameter::atIndex ((int) Compressor::points + curves::getPointParameter (i, f)); };
            values.push_back ({ place (curves::pointX), points[i][0] });
            values.push_back ({ place (curves::pointY), points[i][1] });
        }

        return values;
    }

    const std::vector<Part>& getParts()
    {
        using namespace devices;
        namespace parts = words::deviceParts;

        static const std::vector<Part> all {
            { Sampler::typeID, parts::slicer::name, parts::slicer::synonyms, { { Sampler::mode, (float) Sampler::Mode::slice } } },
            { Equalizer::typeID, parts::deEsser::name, parts::deEsser::synonyms, getDeEsser() },
            { Compressor::typeID, parts::gate::name, parts::gate::synonyms, getGate() },
            { Compressor::typeID, parts::ducker::name, parts::ducker::synonyms, { { Compressor::mode, (float) Compressor::Mode::duck } } },
            { Compressor::typeID,
              parts::transientShaper::name,
              parts::transientShaper::synonyms,
              { { Compressor::mode, (float) Compressor::Mode::transient } } },
            { Saturator::typeID, parts::clipper::name, parts::clipper::synonyms, { { Saturator::shape, (float) Saturator::Shape::hard } } },
            { Saturator::typeID,
              parts::wavefolder::name,
              parts::wavefolder::synonyms,
              { { Saturator::shape, (float) Saturator::Shape::fold } } },
            { Saturator::typeID,
              parts::bitcrusher::name,
              parts::bitcrusher::synonyms,
              { { Saturator::shape, (float) Saturator::Shape::crush } } },
            { Saturator::typeID, parts::exciter::name, parts::exciter::synonyms, { { Saturator::band, 1.0f } } }, // the highs alone
            { Age::typeID, parts::vinyl::name, parts::vinyl::synonyms, { { Age::medium, (float) Age::Medium::record } } },
            { Age::typeID, parts::tape::name, parts::tape::synonyms, { { Age::medium, (float) Age::Medium::tape } } },
            { Delay::typeID, parts::pingPongDelay::name, parts::pingPongDelay::synonyms, { { Delay::pingPong, 1.0f } } },
            { Reverb::typeID, parts::roomReverb::name, parts::roomReverb::synonyms, { { Reverb::mode, (float) Reverb::room } } },
            { Reverb::typeID, parts::plateReverb::name, parts::plateReverb::synonyms, { { Reverb::mode, (float) Reverb::plate } } },
            { Reverb::typeID, parts::hallReverb::name, parts::hallReverb::synonyms, { { Reverb::mode, (float) Reverb::hall } } },
            { Reverb::typeID,
              parts::convolutionReverb::name,
              parts::convolutionReverb::synonyms,
              { { Reverb::mode, (float) Reverb::impulse }, { Reverb::source, (float) impulse::Source::sound } } },
            { Reverb::typeID,
              parts::reverseReverb::name,
              parts::reverseReverb::synonyms,
              { { Reverb::mode, (float) Reverb::impulse }, { Reverb::source, (float) impulse::Source::reverse } } },
            { Reverb::typeID,
              parts::gatedReverb::name,
              parts::gatedReverb::synonyms,
              { { Reverb::mode, (float) Reverb::impulse }, { Reverb::source, (float) impulse::Source::gate } } },
            { Motion::typeID, parts::chorus::name, parts::chorus::synonyms, { { Motion::mode, (float) Motion::Mode::chorus } } },
            { Motion::typeID, parts::flanger::name, parts::flanger::synonyms, { { Motion::mode, (float) Motion::Mode::flanger } } },
            { Motion::typeID, parts::phaser::name, parts::phaser::synonyms, { { Motion::mode, (float) Motion::Mode::phaser } } },
            // A chorus with none of the sound it comes from beside it: the sweep is heard as the pitch going up and down, both
            // sides at once.
            { Motion::typeID,
              parts::vibrato::name,
              parts::vibrato::synonyms,
              { { Motion::mode, (float) Motion::Mode::chorus },
                { Motion::delay, 3.0f },
                { Motion::depth, 0.17f },
                { Motion::rate, 5.5f },
                { Motion::shape, 0.0f }, // a sine
                { Motion::stereo, 0.0f },
                { Motion::mix, 1.0f } } },
            { Time::typeID, parts::halfTime::name, parts::halfTime::synonyms, { { Time::mode, (float) Time::Mode::halfSpeed } } },
            { Time::typeID, parts::stutter::name, parts::stutter::synonyms, { { Time::mode, (float) Time::Mode::stutter } } },
            { Time::typeID, parts::tapeStop::name, parts::tapeStop::synonyms, { { Time::mode, (float) Time::Mode::tapeStop } } }
        };

        return all;
    }

    struct OtherWords
    {
        const char* typeID;
        text::Text synonyms;
    };

    const std::vector<OtherWords>& getAllOtherWords()
    {
        using namespace devices;
        namespace others = words::deviceSynonyms;

        static const std::vector<OtherWords> all { { Synth::typeID, others::synth },
                                                   { FmSynth::typeID, others::fm },
                                                   { Sampler::typeID, others::sampler },
                                                   { DrumSampler::typeID, others::drumSampler },
                                                   { Equalizer::typeID, others::eq },
                                                   { FilterEffect::typeID, others::filter },
                                                   { Compressor::typeID, others::compressor },
                                                   { Multiband::typeID, others::multiband },
                                                   { Limiter::typeID, others::limiter },
                                                   { Saturator::typeID, others::saturator },
                                                   { Amp::typeID, others::amp },
                                                   { Age::typeID, others::age },
                                                   { Delay::typeID, others::delay },
                                                   { Reverb::typeID, others::reverb },
                                                   { Motion::typeID, others::motion },
                                                   { Time::typeID, others::time },
                                                   { Vocoder::typeID, others::vocoder },
                                                   { Stereo::typeID, others::stereo },
                                                   { Tuner::typeID, others::tuner } };

        return all;
    }
} // namespace

std::vector<DevicePart> getDeviceParts (const juce::String& typeID)
{
    std::vector<DevicePart> found;
    const auto* info = findOwnDevice (typeID.toStdString());

    if (info == nullptr)
        return found;

    for (const auto& part : getParts())
    {
        if (typeID != part.typeID)
            continue;

        DevicePart made { part.name, splitSynonyms (part.synonyms), {} };

        for (const auto& [parameter, value] : part.start)
            made.start.emplace_back (toString (info->parameters[(size_t) parameter.getIndex()].id), value);

        found.push_back (std::move (made));
    }

    return found;
}

juce::StringArray getOtherDeviceWords (const juce::String& typeID)
{
    for (const auto& device : getAllOtherWords())
        if (typeID == device.typeID)
            return splitSynonyms (device.synonyms);

    return {};
}
} // namespace phazite
