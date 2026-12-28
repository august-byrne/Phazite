// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Pitch.h"
#include "ChordShifter.h"
#include "VoiceShifter.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"

#include <PhaziteText/devices-pitch.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::pitch;

    constexpr std::string_view modes[] = { words::modes::voice, words::modes::bass, words::modes::chords };
    constexpr std::string_view modeIDs[] = { "Voice", "Bass", "Chords" }; // the names saved in projects
    constexpr float longestDelay = 100.0f;                                // milliseconds
    constexpr double delayFadeSeconds = 0.02;                             // from one delay to another

    // The IDs are saved in projects.
    constexpr auto parameters = makeParameterTable<Pitch::numParameters> ({
        { Pitch::mode,
          { .id = "mode",
            .name = words::parameters::mode,
            .maximum = (float) (Pitch::numModes - 1),
            .defaultValue = 0.0f,
            .unit = Unit::choice,
            .choices = modes,
            .choiceIDs = modeIDs,
            .help = words::help::mode } },
        { Pitch::pitch,
          { .id = "pitch",
            .name = words::parameters::pitch,
            .minimum = -24.0f,
            .maximum = 24.0f,
            .defaultValue = 0.0f,
            .unit = Unit::semitones,
            .step = 1.0f } },
        { Pitch::fine,
          { .id = "fine",
            .name = words::parameters::fine,
            .minimum = -50.0f,
            .maximum = 50.0f,
            .defaultValue = 0.0f,
            .unit = Unit::cents } },
        { Pitch::formant,
          { .id = "formant",
            .name = words::parameters::formant,
            .minimum = -12.0f,
            .maximum = 12.0f,
            .defaultValue = 0.0f,
            .unit = Unit::semitones,
            .help = words::help::formant } },
        { Pitch::keepFormants,
          { .id = "keepFormants",
            .name = words::parameters::keepFormants,
            .defaultValue = 1.0f,
            .unit = Unit::toggle,
            .help = words::help::keepFormants } },
        { Pitch::glide,
          { .id = "glide",
            .name = words::parameters::glide,
            .maximum = 2000.0f,
            .defaultValue = 0.0f,
            .unit = Unit::milliseconds,
            .midpoint = 200.0f,
            .help = words::help::glide } },
        { Pitch::spread,
          { .id = "spread",
            .name = words::parameters::spread,
            .maximum = 50.0f,
            .defaultValue = 0.0f,
            .unit = Unit::cents,
            .help = words::help::spread } },
        { Pitch::delay,
          { .id = "delay",
            .name = words::parameters::delay,
            .maximum = longestDelay,
            .defaultValue = 0.0f,
            .unit = Unit::milliseconds,
            .help = words::help::delay } },
        { Pitch::mix, { .id = mixParameterID, .name = words::parameters::mix, .defaultValue = 1.0f, .unit = Unit::percent } },
    });

    double toRatio (double semitones) noexcept
    {
        return std::exp2 (semitones / 12.0);
    }

    Pitch::Mode getMode (std::span<const float> values) noexcept
    {
        return values.size() > (size_t) Pitch::mode ? choice<Pitch::Mode> (values, Pitch::mode, Pitch::numModes) : Pitch::Mode::voice;
    }

    double getDepth (Pitch::Mode mode) noexcept
    {
        return mode == Pitch::Mode::bass ? VoiceShifter::bass : VoiceShifter::singer;
    }
} // namespace

const DeviceInfo Pitch::info { .typeID = typeID,
                               .presetFolder = "Pitch",
                               .name = words::name,
                               .kind = DeviceKind::effect,
                               .family = DeviceFamily::voice,
                               .parameters = parameters };

int Pitch::getLatencySamplesFor (std::span<const float> values) const
{
    const auto set = getMode (values);
    return set == Mode::chords ? ChordShifter::getLatencyFor (sampleRate) : VoiceShifter::getLatencyFor (sampleRate, getDepth (set));
}

void Pitch::takeValuesBeforePrepare (std::span<const float> values)
{
    modeSetByHand = getMode (values);
}

void Pitch::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    step = getShiftStep (sampleRate);
    fadeSamples = std::max (1, (int) std::lround (delayFadeSeconds * sampleRate));
    otherSide.assign ((size_t) step, 0.0f);

    if (modeSetByHand == Mode::chords)
        shifter = std::make_unique<ChordShifter>();
    else
        shifter = std::make_unique<VoiceShifter> (getDepth (modeSetByHand));

    shifter->prepare (sampleRate);

    for (auto& line : lines)
        line.prepare ((int) std::lround (longestDelay * 0.001 * sampleRate));

    tailSeconds.store (shifter->getTailSamples() / sampleRate, std::memory_order_relaxed);
    reset();
}

void Pitch::reset()
{
    if (shifter != nullptr)
        shifter->reset();

    for (auto& line : lines)
        line.reset();

    untilStep = 0;
    semitones.reset();
    readAt = fadesTo = faded = 0;
    isDelaySet = false;

    for (auto& tone : tones)
        tone.hertz.set (0.0f);
}

// What the next step is played with.
void Pitch::takeValues (std::span<const float> values) noexcept
{
    if (! semitones.aimed || ! juce::exactlyEqual (semitones.to, values[pitch]))
    {
        if (const auto samples = (int) std::lround (values[glide] * 0.001 * sampleRate); samples > 0)
            semitones.glide (values[pitch], samples);
        else
            semitones.jump (values[pitch]);
    }

    const auto formants = toRatio (values[formant]);
    const auto keepsFormants = isOn (values, keepFormants);

    for (size_t side = 0; side < shifts.sides.size(); ++side)
    {
        const auto cents = values[fine] + (side == 0 ? values[spread] : -values[spread]);
        const auto moved = semitones.now() + 0.01f * cents;
        const auto ratio = toRatio (moved);
        shifts.sides[side] = { .pitch = ratio, .formants = keepsFormants ? formants : formants * ratio };
        shownShifts[side].set (moved);
    }

    semitones.advance (step);

    // One delay is faded to whole before the next.
    if (readAt == fadesTo)
        fadesTo = (int) std::lround (values[delay] * 0.001 * sampleRate);

    if (! std::exchange (isDelaySet, true))
        readAt = fadesTo;
}

void Pitch::delayWhatIsMoved (float* const* sides, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        const auto isFading = readAt != fadesTo;
        const auto share = isFading ? (float) ++faded / (float) fadeSamples : 0.0f;

        for (size_t side = 0; side < lines.size(); ++side)
        {
            auto& line = lines[side];
            line.push (sides[side][i]);
            const auto sample = line.read (readAt);
            sides[side][i] = isFading ? sample + share * (line.read (fadesTo) - sample) : sample;
        }

        if (faded == fadeSamples)
        {
            readAt = fadesTo;
            faded = 0;
        }
    }
}

Played Pitch::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    silenceWhatIsNotSound (block);
    const auto& values = block.parameters;

    if (block.numChannels <= 0 || shifter == nullptr)
        return { .tailSeconds = getTailSeconds() };

    for (int done = 0; done < block.numSamples;)
    {
        if (untilStep == 0)
        {
            untilStep = step;
            takeValues (values);
        }

        const auto length = std::min (block.numSamples - done, untilStep);
        float* const sides[numShiftedSides] { block.channels[0] + done,
                                              block.numChannels > 1 ? block.channels[1] + done : otherSide.data() };

        if (block.numChannels == 1)
            std::copy_n (sides[0], length, sides[1]);

        shifter->process (sides, length, shifts);
        delayWhatIsMoved (sides, length);
        done += length;
        untilStep -= length;
    }

    const auto heard = shifter->getTones();

    for (size_t i = 0; i < tones.size(); ++i)
    {
        const auto tone = i < heard.size() ? heard[i] : HeardTone {};
        tones[i].hertz.set (tone.hertz);
        tones[i].level.set (tone.level);
    }

    blocksPlayed.fetch_add (1, std::memory_order_relaxed);
    tailSeconds.store ((shifter->getTailSamples() + std::max (readAt, fadesTo)) / sampleRate, std::memory_order_relaxed);
    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
