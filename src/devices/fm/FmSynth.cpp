// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FmSynth.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/ParameterTexts.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-fmsynth.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::fmsynth;

    using Field = FmSynth::Field;
    constexpr int numOperators = FmSynth::numOperators;

    // The algorithms by what they look like: what each is good for is the editor's to say.
    constexpr std::string_view algorithmNames[] = { words::algorithmNames::stack,        words::algorithmNames::twoIntoStack,
                                                    words::algorithmNames::chainAndOne,  words::algorithmNames::threeIntoOne,
                                                    words::algorithmNames::twoPairs,     words::algorithmNames::stackAndOne,
                                                    words::algorithmNames::oneIntoThree, words::algorithmNames::fourCarriers };
    constexpr std::string_view algorithmIDs[] = {
        "Stack", "Two Into Stack", "Chain And One", "Three Into One", "Two Pairs", "Stack And One", "One Into Three", "Four Carriers"
    }; // the names saved in projects
    constexpr std::string_view waves[] = { words::waves::sine, words::waves::triangle, words::waves::saw, words::waves::square };
    constexpr std::string_view waveIDs[] = { "Sine", "Triangle", "Saw", "Square" }; // the names saved in projects
    constexpr std::string_view phases[] = { words::phases::reset, words::phases::free };
    constexpr std::string_view phaseIDs[] = { "Reset", "Free" }; // the names saved in projects
    constexpr std::string_view lfoShapes[] = { words::lfoShapes::sine,    words::lfoShapes::triangle, words::lfoShapes::sawUp,
                                               words::lfoShapes::sawDown, words::lfoShapes::square,   words::lfoShapes::random };
    constexpr std::string_view lfoShapeIDs[] = {
        "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "Random"
    }; // the names saved in projects
    constexpr std::string_view lfoTargets[] = { words::lfoTargets::pitch, words::lfoTargets::timbre, words::lfoTargets::level,
                                                words::lfoTargets::cutoff };
    constexpr std::string_view lfoTargetIDs[] = { "Pitch", "Timbre", "Level", "Cutoff" }; // the names saved in projects
    constexpr std::string_view voiceModes[] = { words::voiceModes::poly, words::voiceModes::mono };
    constexpr std::string_view voiceModeIDs[] = { "Poly", "Mono" }; // the names saved in projects

    static_assert (std::size (algorithmNames) == (size_t) FmSynth::numAlgorithms);

    // clang-format off
    // Which operators modulate each (bit j: operator j + 1), and which are heard: Yamaha's 4-operator algorithms, as its DX21,
    // DX100 and TX81Z have them, but for two that differ from these only in where the feedback is or are rarely used.
    constexpr FmSynth::Algorithm algorithms[] = {
        { { 0b0010, 0b0100, 0b1000, 0 }, 0b0001 }, // 4 > 3 > 2 > 1: a stack, growling basses, leads
        { { 0b0010, 0b1100, 0,      0 }, 0b0001 }, // 4 + 3 > 2 > 1: two into a stack, the TX81Z's Lately Bass
        { { 0b0110, 0,      0b1000, 0 }, 0b0001 }, // 4 > 3 + 2 > 1: a chain and a single, mallets and plucks
        { { 0b1110, 0,      0,      0 }, 0b0001 }, // 4 + 3 + 2 > 1: three into one, rich basses
        { { 0b0010, 0,      0b1000, 0 }, 0b0101 }, // 4 > 3 | 2 > 1: two pairs, the electric piano's, bells, brass
        { { 0,      0b0100, 0b1000, 0 }, 0b0011 }, // 4 > 3 > 2 | 1: a stack beside one more, a growl over a clean sub
        { { 0b1000, 0b1000, 0b1000, 0 }, 0b0111 }, // 4 > 3, 2, 1: one modulator under three carriers, brass, strings
        { { 0,      0,      0,      0 }, 0b1111 }, // 4 | 3 | 2 | 1: four side by side, organs, additive
    };

    // Each field of an operator, in FmSynth::Field's order, after its number from 1: saved in projects ("op1On") and shown
    // ("Op 1 On").
    constexpr std::string_view fieldIDs[] = { "On",     "Wave",  "Feedback", "Phase",   "Ratio",       "Fine",       "Detune",
                                              "Fixed",  "Frequency", "Level", "Velocity", "KeyScale", "Attack", "Decay",
                                              "Sustain", "Release", "AttackCurve", "DecayCurve", "ReleaseCurve" };
    constexpr std::string_view fieldNames[] = { words::fields::on, words::fields::wave, words::fields::feedback, words::fields::phase, words::fields::ratio, words::fields::fine, words::fields::detune, words::fields::fixed, words::fields::frequency, words::fields::level, words::fields::velocity, words::fields::keyScale, words::fields::attack, words::fields::decay, words::fields::sustain, words::fields::release, words::fields::attackCurve, words::fields::decayCurve, words::fields::releaseCurve };
    static_assert (std::size (fieldIDs) == FmSynth::fieldsPerOperator && std::size (fieldNames) == FmSynth::fieldsPerOperator);

    constexpr auto operatorIDs = makePartTexts<numOperators> ("op", 1, "", fieldIDs);
    constexpr auto operatorNames = makePartNames<numOperators> (words::operatorField_text, 1, fieldNames);

    // A new synth's operators (finished rather than blank): a soft electric piano in two pairs, as the DX7's E.PIANO 1 is
    // built. Operators 1 and 3 are its carriers, a few cents apart, so that they beat as a tine piano's tines do; operator 2,
    // at 14 times the pitch, strikes the tine's bright, bell-like attack and fades within a third of a second; operator 4, at
    // the pitch and fed back a little, is its body. Velocity mostly changes how bright it is, as a played piano does; nothing
    // sustains.
    struct OperatorDefaults
    {
        float ratio, detune, level, velocity, keyScale, feedback, attack, decay, sustain, release;
    };

    constexpr OperatorDefaults operatorDefaults[numOperators] = {
        { 1.0f,   4.0f, 1.0f,  0.25f, 0.0f,  0.0f, 1.0f, 3000.0f, 0.0f, 400.0f },
        { 14.0f,  0.0f, 0.3f,  0.9f,  0.25f, 0.0f, 0.5f, 350.0f,  0.0f, 300.0f },
        { 1.0f,  -4.0f, 1.0f,  0.25f, 0.0f,  0.0f, 1.0f, 2500.0f, 0.0f, 400.0f },
        { 1.0f,   0.0f, 0.45f, 0.7f,  0.0f,  0.1f, 1.0f, 1200.0f, 0.0f, 300.0f },
    };
    // clang-format on

    constexpr ParameterInfo makeTime (std::string_view id, std::string_view name, float minimum, float defaultValue)
    {
        return { .id = id,
                 .name = name,
                 .minimum = minimum,
                 .maximum = 10000.0f,
                 .defaultValue = defaultValue,
                 .unit = Unit::milliseconds,
                 .midpoint = 300.0f };
    }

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

    constexpr ParameterInfo makePercent (std::string_view id, std::string_view name, float defaultValue, float minimum = 0.0f,
                                         float maximum = 1.0f)
    {
        return { .id = id, .name = name, .minimum = minimum, .maximum = maximum, .defaultValue = defaultValue, .unit = Unit::percent };
    }

    constexpr ParameterInfo makeToggle (std::string_view id, std::string_view name, float defaultValue)
    {
        return { .id = id, .name = name, .maximum = 1.0f, .defaultValue = defaultValue, .unit = Unit::toggle };
    }

    constexpr ParameterInfo makeCurve (std::string_view id, std::string_view name, float defaultValue)
    {
        return { .id = id, .name = name, .minimum = -1.0f, .maximum = 1.0f, .defaultValue = defaultValue, .unit = Unit::percent };
    }

    consteval auto makeParameters()
    {
        ParameterTable<FmSynth::numParameters> made;
        made.set (FmSynth::algorithm,
                  makeChoice ("algorithm", words::parameters::algorithm, algorithmNames, algorithmIDs, 4.0f)); // two pairs, the piano's
        made.set (FmSynth::timbre, makePercent ("timbre", words::parameters::timbre, 1.0f, 0.0f, 2.0f));

        for (int op = 0; op < numOperators; ++op)
        {
            const auto& defaults = operatorDefaults[op];
            const auto set = [&made, op] (Field field, ParameterInfo parameter)
            {
                const auto text = (size_t) (op * FmSynth::fieldsPerOperator + field);
                parameter.id = operatorIDs[text].view();
                parameter.name = operatorNames[text].view();
                made.set (FmSynth::getParameterIndex (op, field), parameter);
            };

            set (Field::on, makeToggle ({}, {}, 1.0f));
            set (Field::wave, makeChoice ({}, {}, waves, waveIDs, 0.0f));
            set (Field::feedback, makePercent ({}, {}, defaults.feedback, -1.0f, 1.0f));

            // Where in its wave it starts each note while the phases reset: a whole turn is the start again.
            set (Field::startPhase, { .minimum = 0.0f, .maximum = 360.0f, .defaultValue = 0.0f, .unit = Unit::degrees });

            // Whole ratios and halves, the harmonics and the octave below, which keep a sound in tune; Fine between them.
            set (Field::ratio,
                 { .minimum = 0.5f, .maximum = 32.0f, .defaultValue = defaults.ratio, .unit = Unit::none, .midpoint = 4.0f, .step = 0.5f });
            set (Field::fine, { .minimum = 0.0f, .maximum = 0.49f, .defaultValue = 0.0f, .unit = Unit::none, .step = 0.01f });
            set (Field::detune, { .minimum = -50.0f, .maximum = 50.0f, .defaultValue = defaults.detune, .unit = Unit::cents });
            set (Field::fixed, makeToggle ({}, {}, 0.0f));
            set (Field::frequency,
                 { .minimum = 1.0f, .maximum = 10000.0f, .defaultValue = 440.0f, .unit = Unit::hertz, .scale = Scale::logarithmic });
            set (Field::level, makePercent ({}, {}, defaults.level));
            set (Field::velocity, makePercent ({}, {}, defaults.velocity));
            set (Field::keyScale, makePercent ({}, {}, defaults.keyScale, -1.0f, 1.0f));
            set (Field::attack, makeTime ({}, {}, 0.5f, defaults.attack));
            set (Field::decay, makeTime ({}, {}, 0.0f, defaults.decay));
            set (Field::sustain, makePercent ({}, {}, defaults.sustain));
            set (Field::release, makeTime ({}, {}, 0.5f, defaults.release));
            set (Field::attackCurve, makeCurve ({}, {}, dsp::Adsr::analogAttackCurve));
            set (Field::decayCurve, makeCurve ({}, {}, dsp::Adsr::analogSettleCurve));
            set (Field::releaseCurve, makeCurve ({}, {}, dsp::Adsr::analogSettleCurve));
        }

        made.set (FmSynth::pitchAmount, { .id = "pitchAmount",
                                          .name = words::parameters::pitchAmount,
                                          .minimum = -48.0f,
                                          .maximum = 48.0f,
                                          .defaultValue = 0.0f,
                                          .unit = Unit::semitones });
        made.set (FmSynth::pitchDecay, { .id = "pitchDecay",
                                         .name = words::parameters::pitchDecay,
                                         .minimum = 1.0f,
                                         .maximum = 2000.0f,
                                         .defaultValue = 60.0f,
                                         .unit = Unit::milliseconds,
                                         .midpoint = 100.0f });
        made.set (FmSynth::keyTime, makePercent ("keyTime", words::parameters::keyTime, 0.25f));
        made.set (FmSynth::phase, makeChoice ("phase", words::parameters::phase, phases, phaseIDs, 0.0f));
        made.set (FmSynth::filterOn, makeToggle ("filterOn", words::parameters::filterOn, 0.0f));
        made.set (FmSynth::filterType,
                  makeChoice ("filterType", words::parameters::filterType, dsp::filterModeNames, dsp::filterModeIDs, 0.0f));
        made.set (FmSynth::cutoff, { .id = "cutoff",
                                     .name = words::parameters::cutoff,
                                     .minimum = 20.0f,
                                     .maximum = 20000.0f,
                                     .defaultValue = 5000.0f,
                                     .unit = Unit::hertz,
                                     .scale = Scale::logarithmic });
        made.set (FmSynth::resonance, makePercent ("resonance", words::parameters::resonance, 0.1f));
        made.set (FmSynth::filterSlope,
                  asScale (makeChoice ("filterSlope", words::parameters::filterSlope, dsp::filterSlopeNames, dsp::filterSlopeIDs, 1.0f)));

        // The filter's envelope as the Synth's Envelope 2 is and its velocity as the sampler's, but for an amount of none at
        // first: the filter stays where its cutoff is until its envelope is turned up.
        made.set (FmSynth::filterEnvelope, { .id = "filterEnvelope",
                                             .name = words::parameters::filterEnvelope,
                                             .minimum = -48.0f,
                                             .maximum = 48.0f,
                                             .defaultValue = 0.0f,
                                             .unit = Unit::semitones });
        made.set (FmSynth::keyTracking, makePercent ("keyTracking", words::parameters::keyTracking, 0.5f));
        made.set (FmSynth::filterVelocity, makePercent ("filterVelocity", words::parameters::filterVelocity, 0.0f));

        // The envelope's switch, as the sampler's: on at first, so that its amount moves the cutoff as it is set.
        made.set (FmSynth::filterEnvelopeOn, { .id = "filterEnvelopeOn",
                                               .name = words::parameters::filterEnvelopeOn,
                                               .maximum = 1.0f,
                                               .defaultValue = 1.0f,
                                               .unit = Unit::toggle,
                                               .help = words::help::filterEnvelopeOn });
        made.set (FmSynth::filterAttack, makeTime ("filterAttack", words::parameters::filterAttack, 0.0f, 1.0f));
        made.set (FmSynth::filterDecay, makeTime ("filterDecay", words::parameters::filterDecay, 0.0f, 400.0f));
        made.set (FmSynth::filterSustain, makePercent ("filterSustain", words::parameters::filterSustain, 0.2f));
        made.set (FmSynth::filterRelease, makeTime ("filterRelease", words::parameters::filterRelease, 0.0f, 300.0f));
        made.set (FmSynth::filterAttackCurve,
                  makeCurve ("filterAttackCurve", words::parameters::filterAttackCurve, dsp::Adsr::analogAttackCurve));
        made.set (FmSynth::filterDecayCurve,
                  makeCurve ("filterDecayCurve", words::parameters::filterDecayCurve, dsp::Adsr::analogSettleCurve));
        made.set (FmSynth::filterReleaseCurve,
                  makeCurve ("filterReleaseCurve", words::parameters::filterReleaseCurve, dsp::Adsr::analogSettleCurve));
        made.set (FmSynth::lfoOn, makeToggle ("lfoOn", words::parameters::lfoOn, 0.0f));
        made.set (FmSynth::lfoShape, makeChoice ("lfoShape", words::parameters::lfoShape, lfoShapes, lfoShapeIDs, 0.0f));
        made.set (FmSynth::lfoTarget, makeChoice ("lfoTarget", words::parameters::lfoTarget, lfoTargets, lfoTargetIDs, 0.0f));
        made.set (FmSynth::lfoRate, { .id = "lfoRate",
                                      .name = words::parameters::lfoRate,
                                      .minimum = 0.05f,
                                      .maximum = 20.0f,
                                      .defaultValue = 5.0f,
                                      .unit = Unit::hertz,
                                      .scale = Scale::logarithmic });
        made.set (FmSynth::lfoDepth, makePercent ("lfoDepth", words::parameters::lfoDepth, 0.25f));
        made.set (FmSynth::voiceMode, makeChoice ("voiceMode", words::parameters::voiceMode, voiceModes, voiceModeIDs, 0.0f));
        made.set (FmSynth::glide, { .id = "glide",
                                    .name = words::parameters::glide,
                                    .minimum = 0.0f,
                                    .maximum = 2000.0f,
                                    .defaultValue = 0.0f,
                                    .unit = Unit::milliseconds,
                                    .midpoint = 200.0f });
        made.set (
            FmSynth::bendRange,
            { .id = "bendRange", .name = words::parameters::bendRange, .maximum = 24.0f, .defaultValue = 2.0f, .unit = Unit::semitones });
        made.set (FmSynth::spread,
                  { .id = "spread", .name = words::parameters::spread, .maximum = 50.0f, .defaultValue = 0.0f, .unit = Unit::cents });
        made.set (FmSynth::outputLevel, { .id = "level",
                                          .name = words::parameters::level,
                                          .minimum = -36.0f,
                                          .maximum = 6.0f,
                                          .defaultValue = -6.0f,
                                          .unit = Unit::decibels });
        return made.make();
    }

    constexpr auto parameters = makeParameters();

    constexpr int sustainPedal = 64, modulationWheel = 1; // MIDI controller numbers
    constexpr double lowestCutoff = 20.0;
    constexpr float twoPi = juce::MathConstants<float>::twoPi;
    // Feedback at full, in radians for what the operator puts out at its full level: the DX7's feedback 7, one cycle, as
    // Dexed's engine (msfa) works it out, 2^(FB - 7) cycles, so that its 6, π, is at half: the brightest saw and the squarest
    // square, past which the sound turns rough and at full toward noise, as the DX7's 7 does.
    constexpr float strongestFeedback = twoPi;

    // What the carriers' sum is turned down by, 5 dB, so that a new FM synth plays its chords about as loud as a new synth
    // does and under full scale: its electric piano's two carriers start in phase and add up.
    constexpr float carrierHeadroom = 0.56234133f;

    // Where an operator starts each note while the phases reset, in cycles, from 0 up to 1: its Phase's degrees, a whole
    // turn the start again.
    float getStartPhase (std::span<const float> values, int op) noexcept
    {
        const auto turns = values[(size_t) FmSynth::getParameterIndex (op, Field::startPhase)] / 360.0f;
        return turns - std::floor (turns);
    }

    // A band-limited wave's level at a place in its cycle (from 0 to 1), by straight lines between its samples.
    float readLevel (const Wavetable::Level& level, float place) noexcept
    {
        const auto length = (float) level.length;
        auto at = place * length;

        if (at >= length)
            at -= length;

        const auto index = (int) at;
        const auto* s = level.samples + index;
        return s[0] + (at - (float) index) * (s[1] - s[0]);
    }

    // What an algorithm's operators are, worked out once a block: each one on, each one heard, and each one's wave.
    struct Roles
    {
        std::array<bool, numOperators> isOn {}, carries {};
        std::array<FmSynth::Wave, numOperators> shapes {};
        int numCarriers = 0;
    };

    Roles getRoles (const FmSynth::Algorithm& shape, std::span<const float> values)
    {
        Roles roles;

        for (int i = 0; i < numOperators; ++i)
        {
            roles.isOn[(size_t) i] = isOn (values, FmSynth::getParameterIndex (i, Field::on));
            roles.carries[(size_t) i] = ((shape.carriers >> i) & 1) != 0;
            roles.shapes[(size_t) i] = choice<FmSynth::Wave> (values, FmSynth::getParameterIndex (i, Field::wave), (int) std::size (waves));
            roles.numCarriers += roles.carries[(size_t) i] ? 1 : 0;
        }

        return roles;
    }

    // One sample, at twice the rate, of one of a voice's lanes: its operators from the highest down, each taking what
    // modulates it into its phase, in radians, and its own wave fed back, the last two of what it fed back averaged so that
    // it doesn't hunt: as it is (toward a saw), or squared (toward a square: a squared wave is the same in each half of its
    // cycle, so that it leaves only odd harmonics). Each operator's output at its level and envelope goes into outputs where
    // asked for; it returns what the carriers make, summed. The synth's oscillators and levels, and its editor's drawing's.
    template <typename Oscillators, typename Levels>
    forcedinline float runOperators (Oscillators& ops, const Levels& levels, const FmSynth::Algorithm& shape, const Roles& roles,
                                     const std::array<float, numOperators>& envelopes, float* outputs) noexcept
    {
        std::array<float, numOperators> made {}; // each operator's wave
        auto heard = 0.0f;

        for (int o = numOperators - 1; o >= 0; --o)
        {
            auto& op = ops[(size_t) o];
            const auto& level = levels[(size_t) o];

            if (! roles.isOn[(size_t) o] || op.silent)
            {
                op.before = op.fedBack;
                op.fedBack = 0.0f;

                if (outputs != nullptr)
                    outputs[o] = 0.0f;

                continue;
            }

            auto modulation = std::abs (level.feedback) * 0.5f * (op.fedBack + op.before);

            for (int from = o + 1; from < numOperators; ++from)
                if ((shape.modulatedBy[(size_t) o] >> from) & 1)
                    modulation += made[(size_t) from] * levels[(size_t) from].depth * envelopes[(size_t) from];

            auto place = op.phase + modulation / twoPi;
            place -= std::floor (place);
            auto wave = 0.0f;

            switch (roles.shapes[(size_t) o])
            {
                case FmSynth::Wave::sine:
                    wave = dsp::sineOfPhase (place);
                    break;
                case FmSynth::Wave::triangle:
                    wave = readLevel (op.triangle, place);
                    break;
                case FmSynth::Wave::saw:
                    wave = readLevel (op.saw, place);
                    break;
                case FmSynth::Wave::square:
                    wave = readLevel (op.saw, place < 0.5f ? place + 0.5f : place - 0.5f) - readLevel (op.saw, place);
                    break;
            }

            made[(size_t) o] = wave;
            const auto output = wave * envelopes[(size_t) o] * level.gain;
            op.before = op.fedBack;
            op.fedBack = level.feedback < 0.0f ? wave * output : output;
            op.phase += op.increment;

            if (op.phase >= 1.0f)
                op.phase -= 1.0f;

            if (roles.carries[(size_t) o])
                heard += wave * level.depth * envelopes[(size_t) o];

            if (outputs != nullptr)
                outputs[o] = output;
        }

        return heard;
    }
} // namespace

const DeviceInfo FmSynth::info { .typeID = typeID,
                                 .presetFolder = "FM",
                                 .name = words::name,
                                 .kind = DeviceKind::instrument,
                                 .family = DeviceFamily::instrument,
                                 .parameters = parameters };

const FmSynth::Algorithm& FmSynth::getAlgorithm (int index) noexcept
{
    return algorithms[(size_t) std::clamp (index, 0, numAlgorithms - 1)];
}

std::uint8_t FmSynth::getTargets (int algorithmIndex, int op) noexcept
{
    const auto& shape = getAlgorithm (algorithmIndex);
    std::uint8_t targets = 0;

    for (int below = 0; below < numOperators; ++below)
        if ((shape.modulatedBy[(size_t) below] >> op) & 1)
            targets = (std::uint8_t) (targets | (1 << below));

    return targets;
}

float FmSynth::getModulationIndex (float level) noexcept
{
    return 2.0f * twoPi * level * level;
}

FmSynth::FmSynth()
    : sawTable (dsp::getBandLimitedWaves().saw.get()),
      triangleTable (dsp::getBandLimitedWaves().triangle.get())
{
    // Where each voice's operators start while their phases run free: spread, so that the first notes don't all start alike.
    juce::Random spreadPhases (0x464d);

    for (auto& voice : voices)
        for (auto& lane : voice.lanes)
            for (auto& op : lane.ops)
                op.phase = spreadPhases.nextFloat();
}

void FmSynth::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    const auto g = std::tan (juce::MathConstants<double>::pi * dcBlockHertz / sampleRate);
    dcA1 = 1.0 / (1.0 + g * (g + juce::MathConstants<double>::sqrt2));
    dcA2 = g * dcA1;
    dcA3 = g * dcA2;

    for (auto& voice : voices)
    {
        for (auto& envelope : voice.envelopes)
            envelope.prepare (sampleRate);

        voice.filterEnvelope.prepare (sampleRate);

        for (auto& lane : voice.lanes)
            lane.filter.prepare (dsp::getLongestCombDelay (lowestCutoff, sampleRate));
    }

    lfo.prepare (sampleRate);
    reset();
}

void FmSynth::reset()
{
    for (auto& voice : voices)
    {
        for (auto& envelope : voice.envelopes)
            envelope.reset();

        voice.filterEnvelope.reset();

        for (auto& lane : voice.lanes)
        {
            for (auto& op : lane.ops)
                op.fedBack = op.before = 0.0f;

            lane.down.reset();
            lane.filter.reset();
            lane.dcState = {};
        }

        voice.note = -1;
        voice.held = voice.sustained = voice.active = false;
        voice.fade = 1.0f;
        voice.fadeStep = 0.0f;
        voice.filterIsSet = false;
    }

    lfo.reset();
    grid.reset();
    stepLfo.fill (0.0f);
    heldKeys.clear();
    voices.restartCount();
    lastNote = -1.0f;
    bend = modWheel = 0.0f;
    pedalDown = false;
    shownMode = -1;
}

double FmSynth::getTailSeconds() const
{
    return (double) tailSeconds.load (std::memory_order_relaxed);
}

void FmSynth::releaseVoice (Voice& voice)
{
    voice.held = voice.sustained = false;

    for (auto& envelope : voice.envelopes)
        envelope.noteOff();

    voice.filterEnvelope.noteOff();
}

void FmSynth::letGoOf (int note)
{
    // A key played again while its key or the pedal still holds its voice lets the voice go as its key coming up would: it
    // rings out over its release while the new note takes a voice of its own, and the key's first note-off lets go of that,
    // so that a key never holds two voices (Synth::letGoOf()).
    for (size_t i = 0; i < (size_t) maxVoices; ++i)
        if (auto& voice = voices[i]; voice.note == note && (voice.held || voice.sustained))
            releaseVoice (voice);
}

void FmSynth::stealVoice (Voice& voice)
{
    // What it played fades out from a copy of it over a few milliseconds, while it starts the new note from silence
    // (VoicePool.h). A key played again as it rings out takes a voice too, as the Synth's does: its tail rings on untouched,
    // and the new note starts as any does (its operators from their places in their waves, unless the phases run free).
    auto& fading = voices.take (voice, (float) (1.0 / (stealFadeSeconds * sampleRate)));
    fading.note = -1;
    fading.held = fading.sustained = false;

    for (auto& envelope : voice.envelopes)
        envelope.reset();

    voice.filterEnvelope.reset();
    voice.active = false;
}

void FmSynth::beginNote (Voice& voice, int note, float velocityValue, std::span<const float> values)
{
    // Its envelopes shorter up the keys, longer down them, from the note's first stage on (a stage keeps the times it
    // started with).
    voice.timeScale = std::clamp (std::exp2 (-values[keyTime] * ((float) note - 60.0f) / 12.0f), 0.125f, 8.0f);
    setEnvelopes (voice, values);

    // Each operator's level as velocity and the key make it, kept for the note.
    for (int i = 0; i < numOperators; ++i)
    {
        const auto sensitivity = values[(size_t) getParameterIndex (i, Field::velocity)];
        const auto keyScaleValue = values[(size_t) getParameterIndex (i, Field::keyScale)];
        const auto byVelocity = 1.0f - sensitivity + sensitivity * velocityValue * velocityValue;
        const auto byKey = std::clamp (std::exp2 (-keyScaleValue * ((float) note - 60.0f) / 12.0f), 0.0625f, 4.0f);
        voice.levels[(size_t) i].noteGain = byVelocity * byKey;
        voice.envelopes[(size_t) i].noteOn();
    }

    voice.filterEnvelope.noteOn();

    // Two lanes while it is spread, for the note's whole life; in each, every operator from its own place in its wave (the
    // wave's start, unless its Phase says otherwise), unless the phases run free.
    const auto resets = choice<Phase> (values, phase) == Phase::reset;
    voice.numLanes = values[spread] > 0.0f ? maxLanes : 1;

    for (auto& lane : voice.lanes)
    {
        for (int i = 0; i < numOperators; ++i)
        {
            auto& op = lane.ops[(size_t) i];
            op.fedBack = op.before = 0.0f;

            if (resets)
                op.phase = getStartPhase (values, i);
        }

        lane.down.reset();
        lane.filter.reset();
        lane.dcState = {};
    }

    voice.velocity = velocityValue;
    voice.pitchEnvelope = 1.0f;
    voice.filterIsSet = false;
    voice.active = true;
    voice.stepPending = true;
    voice.age = 0;
    voices.stamp (voice);

    // At its full level, whatever fade the voice was in when its last note ended (one cut as playback stopped can end its
    // release first): left fading, the new note would fade out at once.
    voice.fade = 1.0f;
    voice.fadeStep = 0.0f;
}

void FmSynth::setEnvelopes (Voice& voice, std::span<const float> values) noexcept
{
    const auto scale = voice.timeScale * 0.001f;

    for (int i = 0; i < numOperators; ++i)
    {
        const auto at = [i, &values] (Field field) { return values[(size_t) getParameterIndex (i, field)]; };
        auto& envelope = voice.envelopes[(size_t) i];
        envelope.setParameters (at (Field::attack) * scale, at (Field::decay) * scale, at (Field::sustain), at (Field::release) * scale);
        envelope.setCurves (at (Field::attackCurve), at (Field::decayCurve), at (Field::releaseCurve));
    }

    // The filter's too: Key Time shortens every envelope of a note alike, as Operator's Time < Key does, so that a pluck's
    // filter closes with its level up the keys.
    voice.filterEnvelope.setParameters (values[filterAttack] * scale, values[filterDecay] * scale, values[filterSustain],
                                        values[filterRelease] * scale);
    voice.filterEnvelope.setCurves (values[filterAttackCurve], values[filterDecayCurve], values[filterReleaseCurve]);
}

void FmSynth::startNote (int note, float velocityValue, std::span<const float> values, bool portamento)
{
    const auto glidesIn = portamento && lastNote >= 0.0f;
    const auto from = glidesIn || (values[glide] > 0.0f && lastNote >= 0.0f) ? lastNote : (float) note;
    lastNote = (float) note;

    const auto seconds = values[glide] > 0.0f ? (double) values[glide] * 0.001 : portamentoSeconds;
    const auto slideFrom = [&] (float pitch)
    { return glidesIn ? std::abs ((float) note - pitch) / (float) std::max (1.0, seconds * sampleRate) : 0.0f; };

    if (choice<int> (values, voiceMode) == 1)
    {
        // Mono: the key goes on top of those held; with one held already, the voice glides to it without starting again.
        heldKeys.press (note);

        auto& voice = voices[0];

        if (voice.fadeStep > 0.0f)
            stealVoice (voice);

        const auto legato = voice.active && voice.held;

        if (! legato)
        {
            if (voice.active)
                stealVoice (voice);

            beginNote (voice, note, velocityValue, values);
            voice.pitch = from;
        }

        voice.note = note;
        voice.target = (float) note;
        voice.held = true;
        voice.sustained = false;
        voice.slidePerSample = slideFrom (voice.pitch);
        return;
    }

    letGoOf (note);
    auto& voice = voices.find();

    if (voice.active)
        stealVoice (voice);

    beginNote (voice, note, velocityValue, values);
    voice.note = note;
    voice.held = true;
    voice.sustained = false;
    voice.target = (float) note;
    voice.pitch = from;
    voice.slidePerSample = slideFrom (from);
}

void FmSynth::stopNote (int note, std::span<const float> values)
{
    if (choice<int> (values, voiceMode) == 1)
    {
        heldKeys.release (note);
        auto& voice = voices[0];

        if (voice.note != note || ! voice.held)
            return;

        if (! heldKeys.isEmpty())
        {
            voice.note = heldKeys.getNewest();
            voice.target = (float) voice.note;
            voice.slidePerSample = 0.0f;
            lastNote = voice.target;
            return;
        }
    }

    // The voice its key holds, one at most (letGoOf()): what rings out of the key already rings on, its release not begun
    // again.
    for (auto& voice : voices)
    {
        if (voice.note == note && voice.held)
        {
            if (pedalDown)
            {
                voice.held = false;
                voice.sustained = true;
            }
            else
            {
                releaseVoice (voice);
            }
        }
    }
}

void FmSynth::slideTo (int note, float seconds)
{
    for (size_t i = 0; i < (size_t) maxVoices; ++i)
    {
        if (auto& voice = voices[i]; voice.active && (voice.held || voice.sustained) && voice.fadeStep <= 0.0f)
        {
            voice.target = (float) note;
            voice.slidePerSample = std::abs (voice.target - voice.pitch) / (float) std::max (1.0, (double) seconds * sampleRate);
        }
    }

    lastNote = (float) note;
}

void FmSynth::handle (const NoteEvent& event, std::span<const float> values)
{
    switch (event.type)
    {
        case NoteEvent::Type::noteOn:
        case NoteEvent::Type::portamentoOn:
            startNote (event.number, event.value, values, event.type == NoteEvent::Type::portamentoOn);
            break;

        case NoteEvent::Type::slide:
            slideTo (event.number, event.value);
            break;

        case NoteEvent::Type::noteOff:
            stopNote (event.number, values);
            break;

        case NoteEvent::Type::pitchBend:
            bend = event.value;
            break;

        case NoteEvent::Type::aftertouch: // it doesn't play by pressure, and has no programs
        case NoteEvent::Type::channelPressure:
        case NoteEvent::Type::programChange:
            break;

        case NoteEvent::Type::controller:
            if (event.number == sustainPedal)
            {
                pedalDown = event.value >= 0.5f;

                if (! pedalDown)
                    for (auto& voice : voices)
                        if (voice.sustained)
                            releaseVoice (voice);
            }
            else if (event.number == modulationWheel)
            {
                modWheel = event.value;
            }

            break;

        case NoteEvent::Type::allNotesOff:
        {
            heldKeys.clear();
            pedalDown = false;
            const auto stopStep = (float) (1.0 / (stopFadeSeconds * sampleRate));

            voices.forEachSounding (
                [&] (Voice& voice)
                {
                    releaseVoice (voice);

                    if (! songPlaying && voice.age < justBegunSeconds * sampleRate)
                        voice.fadeStep = std::max (voice.fadeStep, stopStep);
                });

            break;
        }
    }
}

double FmSynth::getFilterMagnitude (std::span<const float> values, double cutoffHertz, double frequency, double rate)
{
    const dsp::FilterSettings settings { .mode = dsp::toFilterMode (values[filterType]),
                                         .frequency = cutoffHertz,
                                         .resonance = values[resonance],
                                         .steep = dsp::isSteep (values[filterSlope]),
                                         .q = dsp::getResonanceQ (values[resonance]) };
    return dsp::getMagnitude (dsp::makeMultimode (settings, rate), frequency, rate);
}

void FmSynth::render (float* left, float* right, int numSamples, std::span<const float> values, bool playing, std::int64_t songSample)
{
    const auto algorithmIndex = choice<int> (values, algorithm);
    const auto& shape = getAlgorithm (algorithmIndex);
    const auto filterMode = dsp::toFilterMode (values[filterType]);
    const auto steep = dsp::isSteep (values[filterSlope]);
    const auto q = dsp::getResonanceQ (values[resonance]);
    const auto outputGain = dsp::decibelsToGain (values[outputLevel]);
    const auto lfoAim = choice<LfoTarget> (values, lfoTarget);
    const auto depth = isOn (values, lfoOn) ? std::clamp (values[lfoDepth] + modWheel, 0.0f, 1.0f) : 0.0f;
    const auto filtered = isOn (values, filterOn);
    const auto envelopeAmount = isOn (values, filterEnvelopeOn) ? values[filterEnvelope] : 0.0f;
    const auto velocityRange = values[filterVelocity] * dsp::filterVelocityRange;
    const auto lfoWave = choice<dsp::LfoShape> (values, lfoShape);
    const auto glideSamples = (double) values[glide] * 0.001 * sampleRate;
    const auto bent = bend * values[bendRange];
    const auto nyquistLimit = 0.45 * sampleRate;
    const auto oversampled = 2.0 * sampleRate;
    const auto pitchFall = (float) std::exp (-1.0 / (std::max (1.0f, values[pitchDecay]) * 0.001 * sampleRate));
    const auto pitchSweep = values[pitchAmount];
    const auto halfSpread = 0.5f * values[spread]; // each lane's cents from the note, while spread

    // What is heard is the carriers' sum, a square root of their number down, so that algorithms with more of them stay
    // about as loud, with the headroom.
    const auto roles = getRoles (shape, values);
    const auto carrierNorm = carrierHeadroom / std::sqrt ((float) std::max (1, roles.numCarriers));
    const auto limit = std::clamp (1.0 - 20000.0 / oversampled, 0.45, 0.9);

    grid.startBlock (playing, songSample);

    for (int begin = 0; begin < numSamples;)
    {
        // Control steps on the song's own grid while it plays (dsp/ControlGrid.h), so that what plays doesn't depend on how
        // the samples come: a step a block's end or an event cuts short goes on in the next stretch with the values it began
        // with. The LFO's values for the step come as it begins.
        const auto stretch = grid.next (numSamples - begin);
        const auto length = stretch.length, stepAt = stretch.at, untilNextStep = stretch.untilNextStep;

        if (stretch.newStep)
            for (int i = 0; i < untilNextStep; ++i)
                stepLfo[(size_t) i] = lfo.next (lfoWave);

        const auto glideStep = glideSamples <= 1.0 ? 1.0f : (float) (1.0 - std::exp (-untilNextStep / glideSamples));
        const auto lfoNow = stepLfo[(size_t) stepAt];
        const auto pitchMove = lfoAim == LfoTarget::pitch ? depth * lfoNow : 0.0f;
        const auto cutoffMove = lfoAim == LfoTarget::cutoff ? depth * 24.0f * lfoNow : 0.0f;
        const auto timbreNow = values[timbre] * (lfoAim == LfoTarget::timbre ? std::max (0.0f, 1.0f + depth * lfoNow) : 1.0f);

        for (auto& voice : voices)
        {
            if (! voice.active)
                continue;

            // Pitch, the operators' levels and the filter, once a step, and as the voice (re)starts.
            if (stretch.newStep || voice.stepPending)
            {
                voice.stepPending = false;

                if (voice.slidePerSample > 0.0f)
                {
                    const auto stepSize = voice.slidePerSample * (float) untilNextStep;
                    const auto gap = voice.target - voice.pitch;
                    voice.pitch = std::abs (gap) <= stepSize ? voice.target : voice.pitch + std::copysign (stepSize, gap);
                    voice.slidePerSample = std::abs (gap) <= stepSize ? 0.0f : voice.slidePerSample;
                }
                else
                {
                    voice.pitch += (voice.target - voice.pitch) * glideStep;
                }

                // Each operator's level now, its depth or gain and its feedback's, and in each lane its pitch, at twice the rate;
                // one too high to play stays silent.
                const auto note = (double) (voice.pitch + bent + pitchMove + pitchSweep * voice.pitchEnvelope);
                const auto noteFrequency = dsp::noteToFrequency (note);

                for (int i = 0; i < numOperators; ++i)
                {
                    const auto at = [i, &values] (Field field) { return values[(size_t) getParameterIndex (i, field)]; };
                    auto& levels = voice.levels[(size_t) i];
                    levels.gain = levels.noteGain * getCarrierGain (at (Field::level));
                    levels.depth =
                        roles.carries[(size_t) i] ? levels.gain : levels.noteGain * getModulationIndex (at (Field::level)) * timbreNow;
                    levels.feedback = std::clamp (at (Field::feedback) * timbreNow, -1.0f, 1.0f) * strongestFeedback;
                    const auto tuned = isOn (values, getParameterIndex (i, Field::fixed))
                                           ? (double) at (Field::frequency)
                                           : noteFrequency * (double) (at (Field::ratio) + at (Field::fine));

                    for (int l = 0; l < voice.numLanes; ++l)
                    {
                        const auto cents = at (Field::detune) + (voice.numLanes > 1 ? (l == 0 ? -halfSpread : halfSpread) : 0.0f);
                        const auto increment = std::max (0.0, tuned * std::exp2 ((double) cents / 1200.0)) / oversampled;
                        auto& op = voice.lanes[(size_t) l].ops[(size_t) i];
                        op.silent = increment >= limit;
                        op.increment = (float) increment;
                        const auto chosen = Wavetable::chooseLevel (limit / std::max (1.0e-9, increment));
                        op.saw = sawTable->getLevel (0, chosen);
                        op.triangle = triangleTable->getLevel (0, chosen);
                    }
                }

                if (filtered)
                {
                    // The cutoff by the key and the LFO, then by its envelope, as far as that has got, and by the note's velocity,
                    // as the sampler's filter moves; an amount and a velocity of none leave it as it was.
                    auto moves = values[keyTracking] * (voice.pitch - 60.0f) + cutoffMove;

                    if (! juce::exactlyEqual (envelopeAmount, 0.0f))
                        moves += envelopeAmount * voice.filterEnvelope.getLevel();

                    if (velocityRange > 0.0f)
                        moves += velocityRange * (voice.velocity - 1.0f);

                    const auto cutoffHertz =
                        std::clamp ((double) values[cutoff] * std::pow (2.0, moves / 12.0), lowestCutoff, nyquistLimit);
                    const dsp::FilterSettings settings { .mode = filterMode,
                                                         .frequency = cutoffHertz,
                                                         .resonance = values[resonance],
                                                         .steep = steep,
                                                         .q = q };

                    if (! voice.filterIsSet || ! dsp::areSame (settings, voice.filterSettings))
                    {
                        const auto coefficients = dsp::makeMultimode (settings, sampleRate);

                        // Glided to over the step, and after a step of one sample (the grid cut it short), over the next one too.
                        for (int l = 0; l < voice.numLanes; ++l)
                            voice.lanes[(size_t) l].filter.set (coefficients,
                                                                untilNextStep > 1 ? untilNextStep : untilNextStep + controlStep);

                        voice.filterSettings = settings;
                        voice.filterIsSet = true;
                    }
                }
            }

            voice.age = std::min (voice.age + length, 1 << 30);

            for (int i = 0; i < length; ++i)
            {
                // Each operator's envelope, once a sample, which both lanes play.
                std::array<float, numOperators> envelopes {};

                for (int o = 0; o < numOperators; ++o)
                    envelopes[(size_t) o] = voice.envelopes[(size_t) o].next();

                voice.filterEnvelope.next();
                voice.pitchEnvelope *= pitchFall;
                std::array<float, maxLanes> lanes {};

                for (int l = 0; l < voice.numLanes; ++l)
                {
                    auto& lane = voice.lanes[(size_t) l];
                    const auto first = runOperators (lane.ops, voice.levels, shape, roles, envelopes, nullptr) * carrierNorm;
                    const auto second = runOperators (lane.ops, voice.levels, shape, roles, envelopes, nullptr) * carrierNorm;
                    const auto out = lane.down.down (first, second);

                    // Without what FM leaves off centre (a modulator at or a few cents off its carrier's ratio, heavy feedback),
                    // which would offset what is heard: its DC blocker, a state-variable high-pass (Cytomic's).
                    auto& [s1, s2] = lane.dcState;
                    const auto v3 = (double) out - s2;
                    const auto v1 = dcA1 * s1 + dcA2 * v3;
                    const auto v2 = s2 + dcA2 * s1 + dcA3 * v3;
                    s1 = 2.0 * v1 - s1;
                    s2 = 2.0 * v2 - s2;
                    const auto centred = (float) ((double) out - juce::MathConstants<double>::sqrt2 * v1 - v2);
                    lanes[(size_t) l] = filtered ? lane.filter.process (centred) : centred;
                }

                auto gain = outputGain * voice.fade;

                // A voice taken for another note, or cut as playback stopped, fades out; faded, it is free, and silent for the
                // rest of its step, where its filters still hold its sound (a note begun on it starts at its full level).
                if (voice.fadeStep > 0.0f && (voice.fade -= voice.fadeStep) <= 0.0f)
                {
                    voice.fade = 0.0f;
                    voice.fadeStep = 0.0f;
                    voice.active = false;

                    for (auto& envelope : voice.envelopes)
                        envelope.reset();

                    voice.filterEnvelope.reset();
                }

                if (lfoAim == LfoTarget::level)
                    gain *= 1.0f - depth * 0.5f * (1.0f + stepLfo[(size_t) (stepAt + i)]);

                // Spread, the lower lane on the left and the higher on the right; a mono output takes both.
                const auto spreadOut = voice.numLanes > 1;

                if (right != nullptr)
                {
                    left[begin + i] += lanes[0] * gain;
                    right[begin + i] += lanes[spreadOut ? 1 : 0] * gain;
                }
                else
                {
                    left[begin + i] += (spreadOut ? 0.5f * (lanes[0] + lanes[1]) : lanes[0]) * gain;
                }
            }

            // Done once every carrier that is on has let go.
            auto sounding = false;

            for (int o = 0; o < numOperators; ++o)
                if (roles.carries[(size_t) o] && roles.isOn[(size_t) o] && voice.envelopes[(size_t) o].isActive())
                    sounding = true;

            // Its filter's envelope ends with it, wherever it had got to, so that the voice's next note starts it from
            // nothing.
            if (! sounding)
            {
                voice.active = false;
                voice.note = -1;
                voice.filterEnvelope.reset();
            }
        }

        begin += length;
    }
}

Played FmSynth::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto& values = block.parameters;

    if (block.numChannels == 0)
        return { .tailSeconds = getTailSeconds() };

    songPlaying = block.isPlaying;

    // A switch between poly and mono lets go of every note, so that none is left hanging.
    const auto modeNow = choice<int> (values, voiceMode);

    if (modeNow != shownMode)
    {
        if (shownMode >= 0)
            for (auto& voice : voices)
                if (voice.active)
                    releaseVoice (voice);

        heldKeys.clear();
        shownMode = modeNow;
    }

    // Each sounding voice's operators' envelopes, their times as its key scales them (a note sets its own as it starts).
    auto longestRelease = 0.0f;

    for (int i = 0; i < numOperators; ++i)
        longestRelease = std::max (longestRelease, values[(size_t) getParameterIndex (i, Field::release)]);

    for (auto& voice : voices)
        if (voice.active)
            setEnvelopes (voice, values);

    lfo.setRate (values[lfoRate]);
    tailSeconds.store (longestRelease * 0.001f * 8.0f, std::memory_order_relaxed); // the lowest notes' envelopes, at their longest

    auto* left = block.channels[0];
    auto* right = block.numChannels > 1 ? block.channels[1] : nullptr;
    size_t next = 0;

    for (int done = 0; done < block.numSamples;)
    {
        while (next < block.events.size() && block.events[next].sample <= done)
            handle (block.events[next++], values);

        const auto until = next < block.events.size() ? std::min (block.numSamples, block.events[next].sample) : block.numSamples;
        render (left + done, right != nullptr ? right + done : nullptr, until - done, values, block.isPlaying,
                block.songSample + (block.isPlaying ? done : 0));
        done = until;
    }

    while (next < block.events.size())
        handle (block.events[next++], values);

    activeVoices.store ((int) std::count_if (voices.begin(), voices.begin() + maxVoices, [] (const Voice& each) { return each.active; }),
                        std::memory_order_relaxed);

    // For the editor: the newest voice, and the LFO.
    const Voice* newest = nullptr;

    for (size_t i = 0; i < (size_t) maxVoices; ++i)
        if (const auto& voice = voices[i]; voice.active && (newest == nullptr || voice.started > newest->started))
            newest = &voice;

    for (size_t o = 0; o < (size_t) numOperators; ++o)
        shown.envelopes[o].set (newest != nullptr ? newest->envelopes[o].getLevel() : 0.0f);

    shown.filterEnvelope.set (newest != nullptr ? newest->filterEnvelope.getLevel() : 0.0f);
    shown.cutoff.set (newest != nullptr && newest->filterIsSet && isOn (values, filterOn) ? (float) newest->filterSettings.frequency
                                                                                          : 0.0f);
    shown.lfoPhase.set (lfo.getPhase());
    return { .tailSeconds = getTailSeconds() };
}

void FmSynth::draw (std::span<const float> values, std::span<const float, numOperators> envelopeLevels, Drawing& drawing)
{
    // A note at middle C as render() plays it, at drawnPerCycle samples a cycle of its pitch rather than at twice the sample
    // rate, each operator's envelope held where given, and each from its own place in its wave while the phases reset; two
    // cycles first, so that what is fed back settles (an operator at a whole or a half ratio is back at its place by then).
    const auto& shape = getAlgorithm (choice<int> (values, algorithm, numAlgorithms));
    const auto roles = getRoles (shape, values);
    const auto resets = choice<Phase> (values, phase, (int) std::size (phases)) == Phase::reset;
    const auto noteFrequency = dsp::noteToFrequency (60.0);
    const auto rate = noteFrequency * (double) drawnPerCycle;
    constexpr double limit = 0.45; // the highest an operator plays, as a part of the rate
    std::array<Oscillator, numOperators> ops {};
    std::array<OperatorLevel, numOperators> levels {};
    std::array<float, numOperators> envelopes {};
    const auto* saws = dsp::getBandLimitedWaves().saw.get();
    const auto* triangles = dsp::getBandLimitedWaves().triangle.get();

    for (int i = 0; i < numOperators; ++i)
    {
        const auto at = [i, &values] (Field field) { return values[(size_t) getParameterIndex (i, field)]; };
        auto& level = levels[(size_t) i];
        level.gain = getCarrierGain (at (Field::level));
        level.depth = roles.carries[(size_t) i] ? level.gain : getModulationIndex (at (Field::level)) * values[timbre];
        level.feedback = std::clamp (at (Field::feedback) * values[timbre], -1.0f, 1.0f) * strongestFeedback;
        const auto tuned = isOn (values, getParameterIndex (i, Field::fixed))
                               ? (double) at (Field::frequency)
                               : noteFrequency * (double) (at (Field::ratio) + at (Field::fine));
        const auto increment = std::max (0.0, tuned * std::exp2 ((double) at (Field::detune) / 1200.0)) / rate;
        auto& op = ops[(size_t) i];
        op.phase = resets ? getStartPhase (values, i) : 0.0f;
        op.silent = increment >= limit;
        op.increment = (float) increment;
        const auto chosen = Wavetable::chooseLevel (limit / std::max (1.0e-9, increment));
        op.saw = saws->getLevel (0, chosen);
        op.triangle = triangles->getLevel (0, chosen);
        envelopes[(size_t) i] = std::clamp (envelopeLevels[(size_t) i], 0.0f, 1.0f);
    }

    const auto norm = carrierHeadroom / std::sqrt ((float) std::max (1, roles.numCarriers));
    std::array<float, numOperators> outputs {};

    for (int n = -2 * drawnPerCycle; n < drawnLength; ++n)
    {
        const auto heard = runOperators (ops, levels, shape, roles, envelopes, outputs.data()) * norm;

        if (n < 0)
            continue;

        drawing.heard[(size_t) n] = heard;

        for (size_t o = 0; o < (size_t) numOperators; ++o)
            drawing.operators[o][(size_t) n] = outputs[o];
    }
}
} // namespace phazite::devices
