// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LevelSource.h"
#include "internal/LevelSource.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <utility>

namespace phazite
{
struct LevelSource::Impl
{
    // What finds the meters, those it found last, and where this reads each from, which starts again with another meter: one of
    // all of a sound, or one of each of its two sides.
    std::function<LevelMeterPair()> find;
    LevelMeterPair meters {};
    std::array<engine::LevelMeter::Reader, 2> readers;

    // The meters now, found again each time: what plays the song makes its meters anew (another plan, another device), and
    // one that has gone is never read. Whether there is one.
    bool refresh()
    {
        const auto now = find != nullptr ? find() : LevelMeterPair {};

        for (size_t i = 0; i < now.size(); ++i)
            if (now[i] != meters[i])
                readers[i] = {};

        meters = now;
        return meters[0] != nullptr;
    }

    bool isPair() const noexcept { return meters[1] != nullptr; }
};

LevelSource makeLevelSource (std::function<engine::LevelMeter*()> find)
{
    return makePairLevelSource ([findOne = std::move (find)] { return LevelMeterPair { findOne != nullptr ? findOne() : nullptr }; });
}

LevelSource makePairLevelSource (std::function<LevelMeterPair()> find)
{
    auto impl = std::make_unique<LevelSource::Impl>();
    impl->find = std::move (find);
    impl->refresh();
    return LevelSource (std::move (impl));
}

LevelSource::LevelSource() = default;

LevelSource::LevelSource (std::unique_ptr<Impl> i)
    : impl (std::move (i))
{
}

LevelSource::LevelSource (LevelSource&&) noexcept = default;
LevelSource& LevelSource::operator= (LevelSource&&) noexcept = default;
LevelSource::~LevelSource() = default;

void LevelSource::refresh()
{
    if (impl != nullptr)
        impl->refresh();
}

bool LevelSource::isMeasuring() const
{
    return impl != nullptr && impl->refresh();
}

int LevelSource::getNumChannels() const
{
    if (! isMeasuring())
        return 0;

    return impl->isPair() ? 2 : impl->meters[0]->getNumChannels();
}

float LevelSource::getAndClearLevel (int channel)
{
    if (! isMeasuring())
        return silenceDb;

    // A pair's channel is its meter's only one.
    const auto side = impl->isPair() ? (size_t) juce::jlimit (0, 1, channel) : 0;
    return juce::Decibels::gainToDecibels (impl->meters[side]->getPeakSince (impl->readers[side], impl->isPair() ? 0 : channel), silenceDb);
}

float LevelSource::getHighestLevel() const
{
    auto highest = 0.0f;

    if (isMeasuring())
        for (const auto* meter : impl->meters)
            if (meter != nullptr)
                highest = std::max (highest, meter->getHighestPeak());

    return juce::Decibels::gainToDecibels (highest, silenceDb);
}

void LevelSource::forgetHighestLevel()
{
    if (isMeasuring())
        for (auto* meter : impl->meters)
            if (meter != nullptr)
                meter->forgetHighestPeak();
}
} // namespace phazite
