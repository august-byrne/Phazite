// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ValueText.h"
#include "devices/core/Values.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/base/UnitText.h"
#include "model/base/Utf8.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <PhaziteText/ui-components.h>
#include <PhaziteText/units.h>

#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components;
namespace units = ::phazite::text::units;

namespace
{
    std::optional<double> parseNumber (const juce::String& text)
    {
        const auto t = text.trim();

        if (t.isEmpty() || ! t.containsOnly ("+-.0123456789") || ! t.containsAnyOf ("0123456789"))
            return {};

        const auto value = t.getDoubleValue(); // no exponent: none that JUCE's reader could overflow
        return std::isfinite (value) ? std::optional (value) : std::nullopt;
    }

    // Three significant digits, as audio tools show values: "1.20", "12.5", "125", by what the value is once rounded ("10.0", not
    // "10.00"). (Told no decimals, juce::String writes as many as the value has: "700.052".)
    juce::String withThreeDigits (double value)
    {
        const auto size = std::abs (value);
        return size < 99.95 ? juce::String (value, size < 9.995 ? 2 : 1) : juce::String (roundToNearestInt (value));
    }

    // To a tenth, and "0.0" rather than "-0.0".
    juce::String withOneDecimal (double value)
    {
        return juce::String (roundToNearestInt (value * 10.0) / 10.0, 1); // a loudness a plug-in's infinite samples made
    }

    // "+7", "-15", and "0" without a sign, with the decimals given.
    juce::String withSign (double value, int decimals)
    {
        const auto size = juce::String (std::abs (value), decimals);

        if (size.removeCharacters ("0.").isEmpty()) // it rounds to zero
            return size;

        return (value > 0.0 ? "+" : "-") + size;
    }

    // A pitch, whole semitones without decimals and any other to a hundredth, a cent, so that a pitch a little off never reads
    // as a whole one: "+7", "+6.97", "+0.5", "0".
    juce::String withCents (double semitones)
    {
        const auto hundredths = juce::roundToInt (semitones * 100.0);
        return withSign (hundredths / 100.0, hundredths % 100 == 0 ? 0 : (hundredths % 10 == 0 ? 1 : 2));
    }

    // A note's name as Phazite writes them, middle C (60) as "C4", in sharps; or the note a name or a number gives: "C4",
    // "f#1", "Bb2", "60", and a name with cents above or below it, as FabFilter's fields take one: "C#3+13" (49.13).
    juce::String formatNote (float value)
    {
        return juce::MidiMessage::getMidiNoteName (juce::roundToInt (value), true, true, 4);
    }

    std::optional<double> parseNote (const juce::String& text)
    {
        if (const auto number = parseNumber (text))
            return number;

        static constexpr int steps[] = { 9, 11, 0, 2, 4, 5, 7 }; // A to G, from C
        const auto t = text.removeCharacters (" ").toUpperCase();

        if (t.isEmpty() || t[0] < 'A' || t[0] > 'G')
            return {};

        auto note = steps[t[0] - 'A'];
        auto rest = t.substring (1);

        if (rest.startsWithChar ('#'))
            ++note;
        else if (rest.startsWithChar ('B'))
            --note;

        if (rest.startsWithChar ('#') || rest.startsWithChar ('B'))
            rest = rest.substring (1);

        // The octave ("-1" for the lowest), then the cents, signed, if any.
        const auto sign = rest.startsWithChar ('-') ? 1 : 0;
        const auto octaveLength = sign + rest.substring (sign).initialSectionContainingOnly ("0123456789").length();
        const auto octave = parseNumber (rest.substring (0, octaveLength));
        const auto cents = rest.substring (octaveLength);

        if (! octave.has_value())
            return {};

        auto offset = 0.0;

        if (cents.isNotEmpty())
        {
            const auto amount = parseNumber (cents);

            if (! amount.has_value() || ! (cents.startsWithChar ('+') || cents.startsWithChar ('-')))
                return {};

            offset = *amount / 100.0;
        }

        return note + 12.0 * (*octave + 1.0) + offset;
    }

    // The frequency a note plays at, A4 (69) at 440 Hz.
    double getNoteFrequency (double note)
    {
        return 440.0 * std::pow (2.0, (note - 69.0) / 12.0);
    }
} // namespace

juce::String formatDecibels (double dB)
{
    if (std::isnan (dB) || dB <= silenceDb)
        return units::decibels (units::infinity::below);

    if (std::isinf (dB)) // a peak a plug-in's infinite samples made
        return units::decibels (units::infinity::above);

    const auto tenths = roundToNearestInt (dB * 10.0);

    if (tenths == 0)
        return units::decibels (juce::String (0.0, 1)); // not "-0.0 dB"

    return units::decibels ((tenths > 0 ? "+" : "") + juce::String (tenths / 10.0, 1));
}

std::optional<double> parseDecibels (const juce::String& text)
{
    auto number = text.trim().toLowerCase();
    cutAtUnit (number, units::decibels_text); // "-6 dBFS" too

    if (isTypedWord (number, units::infinity::below, units::infinity::belowTyped))
        return silenceDb;

    return parseNumber (number);
}

juce::String formatPan (double pan)
{
    const auto percent = juce::roundToInt (std::abs (pan) * 100.0);

    if (percent == 0)
        return units::pan::center;

    return pan < 0.0 ? units::pan::left (juce::String (percent)) : units::pan::right (juce::String (percent));
}

juce::String formatPanShort (double pan)
{
    const juce::String percent (juce::roundToInt (std::abs (pan) * 100.0));

    if (percent == "0")
        return units::pan::centerShort;

    return pan < 0.0 ? units::pan::leftShort (percent) : units::pan::rightShort (percent);
}

std::optional<double> parsePan (const juce::String& text)
{
    const auto t = text.trim().toLowerCase();

    if (isTypedWord (t, units::pan::center, units::pan::centerTyped))
        return 0.0;

    auto withoutSide = t;
    const bool left = dropUnit (withoutSide, {}, units::pan::leftTyped);
    const bool right = ! left && dropUnit (withoutSide, {}, units::pan::rightTyped);

    if (auto percent = parseNumber (t.retainCharacters ("+-.0123456789"));
        percent.has_value() && (left || right || t.containsOnly ("+-.0123456789 %")))
    {
        const auto amount = juce::jlimit (0.0, 100.0, std::abs (*percent)) / 100.0;
        const bool isLeft = left || (! right && *percent < 0.0);
        return isLeft ? -amount : amount;
    }

    return {};
}

juce::String formatTempoValue (double bpm)
{
    auto number = juce::String (bpm, 2);

    if (number.containsChar ('.'))
        number = number.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");

    return number;
}

juce::String formatTempo (double bpm)
{
    return units::tempo (formatTempoValue (bpm));
}

std::optional<double> parseTempo (const juce::String& text)
{
    auto t = text.trim().toLowerCase();
    dropUnit (t, units::tempo_text);
    return parseNumber (t);
}

juce::String formatTimeSignature (TimeSignature signature)
{
    return juce::String (signature.numerator) + "/" + juce::String (signature.denominator);
}

std::optional<TimeSignature> parseTimeSignature (const juce::String& text)
{
    auto numbers = juce::StringArray::fromTokens (text, "/ ", {});
    numbers.removeEmptyStrings();

    if (numbers.size() != 2 || ! text.containsOnly ("0123456789/ ") || numbers[0].length() > 2 || numbers[1].length() > 2)
        return {};

    const TimeSignature signature { numbers[0].getIntValue(), numbers[1].getIntValue() };
    return isValid (signature) ? std::optional (signature) : std::nullopt;
}

juce::String formatSongTime (double seconds)
{
    const auto tenths = (juce::int64) std::floor (std::max (0.0, seconds) * 10.0 + 1.0e-6);
    const auto minutes = tenths / 600, inMinute = tenths % 600;
    return juce::String (minutes) + ":" + juce::String (inMinute / 10).paddedLeft ('0', 2) + "." + juce::String (inMinute % 10);
}

std::optional<double> parseSongTime (const juce::String& text)
{
    const auto t = text.trim();

    if (t.isEmpty() || ! t.containsOnly ("0123456789:.") || ! t.containsAnyOf ("0123456789"))
        return {};

    const auto parts = juce::StringArray::fromTokens (t, ":", {});

    if (parts.size() > 3)
        return {};

    // Each part counts sixty of the next: hours, minutes and seconds, whichever are there.
    auto seconds = 0.0;

    for (const auto& part : parts)
    {
        if (part.isEmpty() || part.indexOfChar ('.') != part.lastIndexOfChar ('.'))
            return {};

        seconds = seconds * 60.0 + readDouble (part);
    }

    return seconds;
}

juce::String formatLoudness (double lufs)
{
    return units::loudness (withOneDecimal (lufs));
}

std::optional<double> parseLoudness (const juce::String& text)
{
    auto t = text.trim().toLowerCase();
    dropUnit (t, units::loudness_text, units::loudnessTyped);
    return parseNumber (t);
}

juce::String formatTruePeak (double dBTP)
{
    return units::truePeak (withOneDecimal (dBTP));
}

std::optional<double> parseTruePeak (const juce::String& text)
{
    auto t = text.trim().toLowerCase();
    dropUnit (t, units::truePeak_text, units::truePeakTyped);
    return parseNumber (t);
}

juce::String formatDuration (double seconds)
{
    const auto whole = juce::jmax (0, roundToNearestInt (seconds)); // a file's header says how long it is
    return juce::String (whole / 60) + ":" + juce::String (whole % 60).paddedLeft ('0', 2);
}

juce::String formatSampleRate (double hz)
{
    auto number = juce::String (hz / 1000.0, 1);

    if (number.endsWith (".0"))
        number = number.dropLastCharacters (2);

    return units::kilohertz (number);
}

juce::String getShowInFolderText()
{
#if JUCE_MAC
    return words::valueText::showInFolder::finder;
#elif JUCE_WINDOWS
    return words::valueText::showInFolder::explorer;
#else
    return words::valueText::showInFolder::fileManager;
#endif
}
} // namespace phazite::ui

namespace phazite::ui
{
juce::String formatParameterValue (const devices::ParameterInfo& parameter, float value)
{
    using devices::Unit;

    switch (parameter.unit)
    {
        case Unit::hertz:
            // A range of less than an octave (a tuning's reference) with a tenth of a hertz more, as tuners show it: "440.0 Hz".
            if (parameter.maximum < 2.0f * parameter.minimum && value < 1000.0f)
                return units::hertz (juce::String (value, 1));

            return value >= 1000.0f ? units::kilohertz (withThreeDigits (value / 1000.0)) : units::hertz (withThreeDigits (value));

        case Unit::decibels:
            return formatDecibels (value);

        case Unit::percent:
            return units::percent (juce::String (juce::roundToInt (value * 100.0f)));

        case Unit::milliseconds:
            return value >= 1000.0f ? units::seconds (withThreeDigits (value / 1000.0)) : units::milliseconds (withThreeDigits (value));

        case Unit::seconds:
            return value < 1.0f ? units::milliseconds (withThreeDigits (value * 1000.0)) : units::seconds (withThreeDigits (value));

        case Unit::semitones:
            return units::semitones (withCents (value));

        case Unit::cents:
        {
            const auto tenths = juce::roundToInt (value * 10.0f);
            return units::cents (withSign (tenths / 10.0, tenths % 10 == 0 ? 0 : 1));
        }

        case Unit::degrees:
        {
            // To a tenth of a degree, a whole one without decimals.
            const auto tenths = juce::roundToInt (value * 10.0f);
            return units::degrees (juce::String (tenths / 10.0, tenths % 10 == 0 ? 0 : 1));
        }

        case Unit::note:
            return formatNote (value);

        case Unit::ratio:
            return units::ratio (juce::String (value, 1));

        case Unit::pan:
            return formatPan (value);

        case Unit::choice:
        {
            const auto index = juce::roundToInt (value - parameter.minimum);

            if (juce::isPositiveAndBelow (index, (int) parameter.choices.size()))
                return toString (parameter.choices[(size_t) index]);

            return juce::String (index + 1);
        }

        case Unit::toggle:
            return devices::isOn (value) ? units::toggle::on : units::toggle::off;

        case Unit::none:
            // A whole number where it steps by whole numbers (a count); else to two decimals.
            if (parameter.step.has_value() && *parameter.step >= 1.0f)
                return juce::String (juce::roundToInt (value));

            break;
    }

    return juce::String (value, 2);
}

std::optional<float> parseParameterValue (const devices::ParameterInfo& parameter, const juce::String& text)
{
    using devices::Unit;
    auto t = text.trim().toLowerCase();
    std::optional<double> value;

    switch (parameter.unit)
    {
        case Unit::choice:
        {
            for (size_t i = 0; i < parameter.choices.size(); ++i)
                if (t == toString (parameter.choices[i]).toLowerCase())
                    return devices::constrain (parameter, parameter.minimum + (float) i);

            // A choice's number, counted from 1.
            if (const auto number = parseNumber (t))
                return devices::constrain (parameter, parameter.minimum + (float) (*number - 1.0));

            return {};
        }

        case Unit::toggle:
            if (isTypedWord (t, units::toggle::on, units::toggle::onTyped))
                return 1.0f;

            if (isTypedWord (t, units::toggle::off, units::toggle::offTyped))
                return 0.0f;

            return {};

        case Unit::decibels:
            value = parseDecibels (t);
            break;

        case Unit::hertz:
        {
            // A note's name plays at its frequency: "A4" is 440 Hz.
            if (t.isNotEmpty() && t[0] >= 'a' && t[0] <= 'g')
            {
                if (const auto note = parseNote (t))
                    value = getNoteFrequency (*note);

                break;
            }

            const auto kilo = dropUnit (t, units::kilohertz_text, units::kilohertzTyped);

            if (! kilo)
                dropUnit (t, units::hertz_text);

            value = parseNumber (t);

            if (value.has_value() && kilo)
                *value *= 1000.0;

            break;
        }

        case Unit::milliseconds:
        case Unit::seconds:
        {
            // Milliseconds or seconds, whichever was typed; a plain number is in the parameter's unit.
            const auto inMilliseconds =
                dropUnit (t, units::milliseconds_text) || (! dropUnit (t, units::seconds_text) && parameter.unit == Unit::milliseconds);
            value = parseNumber (t);

            if (value.has_value())
            {
                if (parameter.unit == Unit::seconds && inMilliseconds)
                    *value /= 1000.0;
                else if (parameter.unit == Unit::milliseconds && ! inMilliseconds)
                    *value *= 1000.0;
            }

            break;
        }

        case Unit::percent:
            dropUnit (t, units::percent_text);
            value = parseNumber (t);

            if (value.has_value())
                *value /= 100.0;

            break;

        case Unit::semitones:
        {
            // Semitones, or octaves of twelve.
            const auto octaves = dropUnit (t, {}, units::octavesTyped);

            if (! octaves)
                dropUnit (t, units::semitones_text, units::semitonesTyped);

            value = parseNumber (t);

            if (value.has_value() && octaves)
                *value *= 12.0;

            break;
        }

        case Unit::cents:
            dropUnit (t, units::cents_text, units::centsTyped);
            value = parseNumber (t);
            break;

        case Unit::degrees:
            dropUnit (t, units::degrees_text, units::degreesTyped); // the degree sign, or a word for it

            value = parseNumber (t);
            break;

        case Unit::note:
            value = parseNote (t);
            break;

        case Unit::ratio:
            dropUnit (t, units::ratio_text);
            value = parseNumber (t);
            break;

        case Unit::pan:
            value = parsePan (text);
            break;

        case Unit::none:
            value = parseNumber (t);
            break;
    }

    if (! value.has_value())
        return {};

    return devices::constrain (parameter, (float) *value);
}
} // namespace phazite::ui
