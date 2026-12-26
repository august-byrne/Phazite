// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MeasuredInstrumentFile.h"
#include "model/base/Json.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace phazite
{
namespace
{
    using devices::MeasuredInstrument;

    // What a file may hold at most, so that a damaged one asks for no more than an instrument needs; and the names in it
    // (each with its colon), which JUCE's reader looks through one after another as it reads the next.
    constexpr int mostTimes = 64, mostLayers = 8, mostNotes = 128, mostPartials = 128, mostPlayers = 16, mostNames = 5000;

    // The file's names.
    namespace keys
    {
        const juce::Identifier release { "release" }, spread { "spread" }, times { "times" }, noiseBands { "noiseBands" },
            noiseTimes { "noiseTimes" }, layers { "layers" }, velocities { "velocities" }, notes { "notes" }, key { "key" },
            level { "level" }, partials { "partials" }, noise { "noise" }, slide { "slide" };
        const juce::Identifier held { "held" }, players { "players" }, detune { "detune" }, vibratoRate { "vibratoRate" },
            vibratoDepth { "vibratoDepth" }, shimmer { "shimmer" }, drift { "drift" }, sway { "sway" }, width { "width" };
    } // namespace keys

    std::optional<float> readNumber (const juce::var& value, double low, double high)
    {
        if (! value.isDouble() && ! value.isInt() && ! value.isInt64())
            return std::nullopt;

        const auto number = (double) value;
        return std::isfinite (number) && number >= low && number <= high ? std::optional ((float) number) : std::nullopt;
    }

    std::optional<int> readWhole (const juce::var& value, int low, int high)
    {
        const auto number = readNumber (value, low, high);
        return number.has_value() && juce::exactlyEqual (*number, std::floor (*number)) ? std::optional ((int) *number) : std::nullopt;
    }

    // Numbers that rise, each times a scale: at least two.
    std::optional<std::vector<float>> readRising (const juce::var& value, double low, double high, float scale)
    {
        const auto* list = value.getArray();

        if (list == nullptr || list->size() < 2 || list->size() > mostTimes)
            return std::nullopt;

        std::vector<float> numbers;

        for (const auto& each : *list)
        {
            const auto number = readNumber (each, low, high);

            if (! number.has_value() || (! numbers.empty() && *number * scale <= numbers.back()))
                return std::nullopt;

            numbers.push_back (*number * scale);
        }

        return numbers;
    }

    // A line's levels, one for each of the times.
    std::optional<std::vector<float>> readLevels (const juce::String& letters, float level, size_t numTimes)
    {
        if ((size_t) letters.length() != numTimes)
            return std::nullopt;

        std::vector<float> levels;

        for (const auto letter : letters)
        {
            const auto isUpper = letter >= 'A' && letter <= 'Z';

            if (! isUpper && ! (letter >= 'a' && letter <= 'z'))
                return std::nullopt;

            levels.push_back (level - 2.0f * (float) (isUpper ? letter - 'A' : 26 + (letter - 'a')));
        }

        return levels;
    }

    std::optional<MeasuredInstrument::Note> readNote (const juce::var& value, const MeasuredInstrument& instrument)
    {
        const auto key = readWhole (value[keys::key], 0, 127);
        const auto level = readNumber (value[keys::level], -60.0, 60.0);
        const auto* partials = value[keys::partials].getArray();
        const auto* noise = value[keys::noise].getArray();

        if (! key.has_value() || ! level.has_value() || partials == nullptr || partials->isEmpty() || partials->size() > mostPartials
            || noise == nullptr || (size_t) noise->size() + 1 != instrument.noiseEdges.size())
            return std::nullopt;

        MeasuredInstrument::Note note { .key = *key };

        for (const auto& each : *partials)
        {
            const auto parts = juce::StringArray::fromTokens (each.toString(), " ", "");

            if (parts.size() != 3)
                return std::nullopt;

            const auto ratio = readFiniteDouble (parts[0]), phase = readFiniteDouble (parts[1]);
            auto levels = readLevels (parts[2], *level, instrument.times.size());

            if (! ratio.has_value() || *ratio <= 0.0 || *ratio > 1000.0 || ! phase.has_value() || *phase < 0.0 || *phase > 1.0
                || ! levels.has_value() || (instrument.held.has_value() && ! juce::exactlyEqual (*ratio, std::floor (*ratio))))
                return std::nullopt;

            note.partials.push_back ({ *ratio, *phase, std::move (*levels) });
        }

        for (const auto& each : *noise)
        {
            auto levels = readLevels (each.toString(), *level, instrument.noiseTimes.size());

            if (! levels.has_value())
                return std::nullopt;

            note.noise.push_back (std::move (*levels));
        }

        if (const auto& slide = value[keys::slide]; ! slide.isVoid())
        {
            const auto* cents = slide.getArray();

            if (! instrument.held.has_value() || cents == nullptr || (size_t) cents->size() != instrument.times.size())
                return std::nullopt;

            for (const auto& each : *cents)
            {
                const auto number = readNumber (each, -1200.0, 1200.0);

                if (! number.has_value())
                    return std::nullopt;

                note.slide.push_back (*number);
            }

            if (! juce::exactlyEqual (note.slide.back(), 0.0f))
                return std::nullopt;
        }

        return note;
    }

    std::optional<MeasuredInstrument::Held> readHeld (const juce::var& value)
    {
        const auto players = readWhole (value[keys::players], 1, mostPlayers);
        const auto detune = readNumber (value[keys::detune], 0.0, 100.0);
        const auto vibratoRate = readNumber (value[keys::vibratoRate], 0.5, 20.0);
        const auto vibratoDepth = readNumber (value[keys::vibratoDepth], 0.0, 200.0);
        const auto shimmer = readNumber (value[keys::shimmer], 0.0, 12.0);
        const auto drift = readNumber (value[keys::drift], 0.0, 100.0);
        const auto sway = readNumber (value[keys::sway], 0.0, 0.5);
        const auto width = readNumber (value[keys::width], 0.0, 1.0);

        if (! players.has_value() || ! detune.has_value() || ! vibratoRate.has_value() || ! vibratoDepth.has_value()
            || ! shimmer.has_value() || ! drift.has_value() || ! sway.has_value() || ! width.has_value())
            return std::nullopt;

        return MeasuredInstrument::Held { .players = *players,
                                          .detune = *detune,
                                          .vibratoRate = *vibratoRate,
                                          .vibratoDepth = *vibratoDepth,
                                          .shimmer = *shimmer,
                                          .drift = *drift,
                                          .sway = *sway,
                                          .width = *width };
    }

    std::optional<MeasuredInstrument::Layer> readLayer (const juce::var& value, const MeasuredInstrument& instrument)
    {
        const auto* velocities = value[keys::velocities].getArray();
        const auto* notes = value[keys::notes].getArray();

        if (velocities == nullptr || velocities->size() != 2 || notes == nullptr || notes->isEmpty() || notes->size() > mostNotes)
            return std::nullopt;

        const auto low = readWhole (velocities->getReference (0), 1, 127), high = readWhole (velocities->getReference (1), 1, 127);

        if (! low.has_value() || ! high.has_value() || *low > *high)
            return std::nullopt;

        MeasuredInstrument::Layer layer { .lowVelocity = *low, .highVelocity = *high };

        for (const auto& each : *notes)
        {
            auto note = readNote (each, instrument);

            if (! note.has_value() || (! layer.notes.empty() && note->key <= layer.notes.back().key))
                return std::nullopt;

            layer.notes.push_back (std::move (*note));
        }

        return layer;
    }
} // namespace

std::optional<MeasuredInstrument> readMeasuredInstrument (std::string_view bytes)
{
    if (bytes.size() > mostMeasuredInstrumentBytes || std::count (bytes.begin(), bytes.end(), ':') > mostNames
        || ! juce::CharPointer_UTF8::isValidString (bytes.data(), (int) bytes.size()))
        return std::nullopt;

    const auto file = parseJson (juce::String::fromUTF8 (bytes.data(), (int) bytes.size()));
    const auto release = readNumber (file[keys::release], 0.0, 100.0), spread = readNumber (file[keys::spread], 0.0, 1.0);
    auto times = readRising (file[keys::times], 0.0, 60000.0, 0.001f),
         noiseTimes = readRising (file[keys::noiseTimes], 0.0, 60000.0, 0.001f);
    auto noiseEdges = readRising (file[keys::noiseBands], 1.0, 20000.0, 1.0f);
    const auto* layers = file[keys::layers].getArray();

    const auto startsAtZero = [] (const std::optional<std::vector<float>>& read)
    { return read.has_value() && juce::exactlyEqual (read->front(), 0.0f); };

    if (! release.has_value() || ! spread.has_value() || ! startsAtZero (times) || ! startsAtZero (noiseTimes) || ! noiseEdges.has_value()
        || layers == nullptr || layers->isEmpty() || layers->size() > mostLayers)
        return std::nullopt;

    MeasuredInstrument instrument { .times = std::move (*times),
                                    .noiseEdges = std::move (*noiseEdges),
                                    .noiseTimes = std::move (*noiseTimes),
                                    .release = *release,
                                    .spread = *spread };

    if (const auto& held = file[keys::held]; ! held.isVoid())
    {
        instrument.held = readHeld (held);

        // Its noise has to hold by the time its round begins, or the round's end wouldn't meet its start.
        if (! instrument.held.has_value() || instrument.noiseTimes.back() > instrument.times.back())
            return std::nullopt;
    }

    for (const auto& each : *layers)
    {
        auto layer = readLayer (each, instrument);

        if (! layer.has_value())
            return std::nullopt;

        instrument.layers.push_back (std::move (*layer));
    }

    return instrument;
}
} // namespace phazite
