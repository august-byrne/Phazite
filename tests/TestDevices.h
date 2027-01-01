// SPDX-License-Identifier: AGPL-3.0-or-later
// Devices made for tests, which songs hold and Phazite's engine plays as its own (registered as such:
// model/base/internal/Devices.h): an effect (a gain), an instrument that plays the velocity of the note it holds, one
// that plays its frequency as a level (on a logarithmic travel), an effect with latency and a mix (a delay), an effect
// of any latency, an effect that plays its sidechain, one that takes a share of the time, one that calls a test, and one
// gone wrong.
#pragma once

#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "devices/core/Clock.h"
#include "devices/core/DeviceInfo.h"
#include "devices/core/Processor.h"
#include "devices/dsp/DelayLine.h"
#include "model/base/internal/Devices.h"
#include "model/mixer/internal/Mixer.h"

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <span>
#include <vector>

namespace phazite::test
{
inline constexpr std::string_view testGainModes[] = { "Normal", "Inverted" };

inline constexpr devices::ParameterInfo testGainParameters[] = {
    { .id = "gain", .name = "Gain", .minimum = -60.0f, .maximum = 12.0f, .defaultValue = 0.0f, .unit = devices::Unit::decibels },
    { .id = "mode",
      .name = "Mode",
      .minimum = 0.0f,
      .maximum = 1.0f,
      .defaultValue = 0.0f,
      .unit = devices::Unit::choice,
      .choices = testGainModes,
      .choiceIDs = testGainModes },
};

// Scales the sound by its gain, upside down when inverted; 64 samples of latency and a 1.5 s tail, as if it had them.
struct TestGain final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestGain";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Gain",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument,
                                                .parameters = testGainParameters };

    void prepare (double, int) override { prepared = true; }
    void reset() override {}

    devices::Played process (const devices::ProcessContext& block) override
    {
        const auto gain = juce::Decibels::decibelsToGain (block.parameters[0]) * (block.parameters[1] > 0.5f ? -1.0f : 1.0f);

        for (int channel = 0; channel < block.numChannels; ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                block.channels[channel][i] *= gain;

        lastValues.assign (block.parameters.begin(), block.parameters.end());
        lastNumChannels = block.numChannels;
        beats[(size_t) processed % beats.size()] = block.beat;
        ++processed;
        return { .wakesWhenValuesChange = wakesOnValues, .tailSeconds = getTailSeconds() };
    }

    int getLatencySamples() const override { return 64; }
    double getTailSeconds() const override { return 1.5; }

    bool prepared = false;
    bool wakesOnValues = false; // whether it asks its runner to wake it for a change of its values
    std::vector<float> lastValues;
    int lastNumChannels = 0;
    int processed = 0;               // stretches
    std::array<double, 64> beats {}; // where the song was as each stretch began, the last 64 (by processed, round)
};

// Test Gain with a sidechain, which it takes and never hears: a sidechain set on it through the model
// (model/mixer/internal/Sidechain.h: setSidechainSource()) changes nothing of its own sound, but what the song plays around
// it (the key's wait). 64 samples of latency and a 1.5 s tail, as Test Gain.
struct TestKeyedGain final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestKeyedGain";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Keyed Gain",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument,
                                                .parameters = testGainParameters,
                                                .hasSidechain = true };

    void prepare (double, int) override {}
    void reset() override {}

    devices::Played process (const devices::ProcessContext& block) override
    {
        const auto gain = juce::Decibels::decibelsToGain (block.parameters[0]) * (block.parameters[1] > 0.5f ? -1.0f : 1.0f);

        for (int channel = 0; channel < block.numChannels; ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                block.channels[channel][i] *= gain;

        return { .tailSeconds = getTailSeconds() };
    }

    int getLatencySamples() const override { return 64; }
    double getTailSeconds() const override { return 1.5; }
};

inline constexpr devices::ParameterInfo testToneParameters[] = {
    { .id = "level", .name = "Level", .minimum = 0.0f, .maximum = 1.0f, .defaultValue = 1.0f, .unit = devices::Unit::percent },
};

// Plays the velocity of the note it holds, and keeps every event it was given.
struct TestTone final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestTone";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Tone",
                                                .kind = devices::DeviceKind::instrument,
                                                .family = devices::DeviceFamily::instrument,
                                                .parameters = testToneParameters };

    void prepare (double, int) override {}
    void reset() override { held = 0.0f; }

    devices::Played process (const devices::ProcessContext& block) override
    {
        ++processed;
        received.insert (received.end(), block.events.begin(), block.events.end());
        size_t next = 0;

        for (int i = 0; i < block.numSamples; ++i)
        {
            for (; next < block.events.size() && block.events[next].sample <= i; ++next)
            {
                const auto& event = block.events[next];

                if (event.type == devices::NoteEvent::Type::noteOn)
                    held = event.value;
                else if (event.type == devices::NoteEvent::Type::noteOff || event.type == devices::NoteEvent::Type::allNotesOff)
                    held = 0.0f;
            }

            block.channels[0][i] += held;
            block.channels[1][i] += held;
        }

        return devices::restsOnceQuiet;
    }

    float held = 0.0f;
    std::vector<devices::NoteEvent> received;
    int processed = 0; // stretches
};

inline constexpr devices::ParameterInfo testFrequencyParameters[] = {
    { .id = "frequency",
      .name = "Frequency",
      .minimum = 20.0f,
      .maximum = 20000.0f,
      .defaultValue = 1000.0f,
      .unit = devices::Unit::hertz,
      .scale = devices::Scale::logarithmic },
};

// Plays its frequency as a level, 1 at 20 kHz, on both channels: what its automation and its modulation move it to, sample
// by sample, which a render shows. It never sleeps.
struct TestFrequency final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestFrequency";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Frequency",
                                                .kind = devices::DeviceKind::instrument,
                                                .family = devices::DeviceFamily::instrument,
                                                .parameters = testFrequencyParameters };

    void prepare (double, int) override {}
    void reset() override {}

    devices::Played process (const devices::ProcessContext& block) override
    {
        const auto level = block.parameters[0] / 20000.0f;

        for (int channel = 0; channel < std::min (2, block.numChannels); ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                block.channels[channel][i] += level;

        return devices::neverRests;
    }
};

inline constexpr devices::ParameterInfo testDelayParameters[] = {
    { .id = devices::mixParameterID, .name = "Mix", .defaultValue = 1.0f, .unit = devices::Unit::percent },
};

// Puts out what comes in 64 samples late and upside down, and says so; its plug-in applies its mix.
struct TestDelay final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestDelay";
    static constexpr int latency = 64;
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Delay",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument,
                                                .parameters = testDelayParameters };

    void prepare (double, int) override
    {
        for (auto& line : lines)
            line.prepare (latency);
    }

    void reset() override
    {
        for (auto& line : lines)
            line.reset();
    }

    devices::Played process (const devices::ProcessContext& block) override
    {
        for (int channel = 0; channel < block.numChannels; ++channel)
        {
            for (int i = 0; i < block.numSamples; ++i)
            {
                lines[(size_t) channel].push (block.channels[channel][i]);
                block.channels[channel][i] = -lines[(size_t) channel].read (latency);
            }
        }

        return devices::restsOnceQuiet;
    }

    int getLatencySamples() const override { return latency; }

    std::array<devices::dsp::DelayLine, 2> lines;
};

inline constexpr devices::ParameterInfo testLatencyParameters[] = {
    { .id = "samples", .name = "Samples", .minimum = 0.0f, .maximum = 65536.0f, .defaultValue = 0.0f, .unit = devices::Unit::none },
};

// Puts out what comes in so many samples late (its parameter, as it is prepared: a change makes it anew, as a plug-in whose
// latency changes is), as it says: a device of any latency, for delay compensation.
struct TestLatency final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestLatency";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Latency",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument,
                                                .parameters = testLatencyParameters };

    void takeValuesBeforePrepare (std::span<const float> values) override { latency = values.empty() ? 0 : (int) values[0]; }

    void prepare (double, int) override
    {
        for (auto& line : lines)
            line.prepare (std::max (1, latency));
    }

    void reset() override
    {
        for (auto& line : lines)
            line.reset();
    }

    devices::Played process (const devices::ProcessContext& block) override
    {
        if (latency == 0)
            return devices::neverRests;

        for (int channel = 0; channel < block.numChannels; ++channel)
        {
            for (int i = 0; i < block.numSamples; ++i)
            {
                lines[(size_t) channel].push (block.channels[channel][i]);
                block.channels[channel][i] = lines[(size_t) channel].read (latency);
            }
        }

        return devices::neverRests;
    }

    int getLatencySamples() const override { return latency; }
    int getLatencySamplesFor (std::span<const float> values) const override { return values.empty() ? 0 : (int) values[0]; }

    int latency = 0;
    std::array<devices::dsp::DelayLine, 2> lines;
};

// Puts out, in place of what comes in, where it is told the song is at each sample (its place in samples, over 65,536, so
// that a float holds it exactly) while the song plays, and silence while it is stopped: a render shows which place a device
// is given for the sound it plays. It never sleeps.
struct TestPlace final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestPlace";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Place",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument };

    void prepare (double, int) override {}
    void reset() override {}

    devices::Played process (const devices::ProcessContext& block) override
    {
        for (int channel = 0; channel < std::min (2, block.numChannels); ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                block.channels[channel][i] = block.isPlaying ? (float) (block.songSample + i) / 65536.0f : 0.0f;

        return devices::neverRests;
    }
};

// Puts out its sidechain's sound in place of what comes in (silence without one), so a render shows what reaches it.
struct TestSidechain final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestSidechain";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Sidechain",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument,
                                                .hasSidechain = true };

    void prepare (double, int) override {}
    void reset() override {}

    devices::Played process (const devices::ProcessContext& block) override
    {
        for (int channel = 0; channel < block.numChannels; ++channel)
            for (int i = 0; i < block.numSamples; ++i)
                block.channels[channel][i] = channel < block.numSidechainChannels ? block.sidechain[channel][i] : 0.0f;

        return devices::restsOnceQuiet;
    }
};

// Takes a fifth of the time of what it plays, as a device busy working out its sound would, and leaves the sound as it
// is; it never sleeps on silence. For the CPU meters: while a test holds the clock the engine measures devices by
// (devices/core/Clock.h, HeldClock), it moves that clock on by a fifth of each block's time, exactly, and takes none of the
// machine's; otherwise it works for that long by the wall clock.
struct TestBusy final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestBusy";
    static constexpr double share = 0.2;
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Busy",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument };

    void prepare (double rate, int) override { sampleRate = rate; }
    void reset() override {}

    devices::Played process (const devices::ProcessContext& block) override
    {
        const auto blockSeconds = block.numSamples / sampleRate;

        if (devices::Clock::advance (share * blockSeconds * 1000.0)) // held: moved on, by as long as it would take
            return devices::neverRests;

        const auto until = juce::Time::getHighResolutionTicks() + juce::Time::secondsToHighResolutionTicks (share * blockSeconds);

        while (juce::Time::getHighResolutionTicks() < until)
        {
        }

        return devices::neverRests;
    }

    double sampleRate = 44100.0;
};

// Leaves the sound as it is, and calls what a test gives it each time it plays a block, on the thread that plays it: for
// what a test does in the middle of the audio device's block, once the strips before its own have played (on the master,
// once every track has). The test gives it before the song plays and takes it back after.
struct TestHook final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestHook";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Hook",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument };
    static inline std::function<void()> onBlock;

    void prepare (double, int) override {}
    void reset() override {}

    devices::Played process (const devices::ProcessContext&) override
    {
        if (onBlock != nullptr)
            onBlock();

        return devices::neverRests;
    }
};

// A device gone wrong: what it plays is no number until the song has played this many samples, blocks of 512 whole, and the
// sound that came in from then on.
struct TestPoison final : devices::Processor
{
    static constexpr const char* typeID = "phaziteTestPoison";
    static constexpr devices::DeviceInfo info { .typeID = typeID,
                                                .name = "Test Poison",
                                                .kind = devices::DeviceKind::effect,
                                                .family = devices::DeviceFamily::instrument };
    static constexpr int numBad = 8 * 512;

    void prepare (double, int) override {}
    void reset() override { played = 0; }

    devices::Played process (const devices::ProcessContext& block) override
    {
        if (played < numBad)
            for (int channel = 0; channel < block.numChannels; ++channel)
                std::fill_n (block.channels[channel], block.numSamples, std::numeric_limits<float>::quiet_NaN());

        played += block.numSamples;
        return devices::neverRests;
    }

private:
    int played = 0;
};

// Registers them as devices songs can hold, once.
inline void registerTestDevices()
{
    [[maybe_unused]] static const bool registered = []
    {
        const auto add = [] (const devices::DeviceInfo& info, DeviceFactory make) { registerDeviceType (info, make); };
        add (TestGain::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestGain>(); });
        add (TestKeyedGain::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestKeyedGain>(); });
        add (TestTone::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestTone>(); });
        add (TestFrequency::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestFrequency>(); });
        add (TestDelay::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestDelay>(); });
        add (TestSidechain::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestSidechain>(); });
        add (TestBusy::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestBusy>(); });
        add (TestLatency::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestLatency>(); });
        add (TestPlace::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestPlace>(); });
        add (TestHook::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestHook>(); });
        add (TestPoison::info, []() -> std::unique_ptr<devices::Processor> { return std::make_unique<TestPoison>(); });
        return true;
    }();
}

// A new test device of that type at the end of a track's devices (an instrument in place of its instrument), as a model
// function adds one, in the caller's undo step; its ID.
inline DeviceID addTestDevice (Song& song, TrackID track, const char* type)
{
    registerTestDevices();
    return addOwnDevice (song, track, type);
}
} // namespace phazite::test
