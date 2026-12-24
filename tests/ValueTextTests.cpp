// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "ui/components/ValueText.h"

#include <functional>
#include <optional>
#include <utility>

TEST_CASE ("Decibels read as people write them")
{
    CHECK (phazite::ui::formatDecibels (-6.0) == "-6.0 dB");
    CHECK (phazite::ui::formatDecibels (2.46) == "+2.5 dB");
    CHECK (phazite::ui::formatDecibels (-0.04) == "0.0 dB");
    CHECK (phazite::ui::formatDecibels (-120.0) == "-inf dB");

    CHECK (phazite::ui::parseDecibels ("-6 dB").value_or (99.0) == doctest::Approx (-6.0));
    CHECK (phazite::ui::parseDecibels ("+3dB").value_or (99.0) == doctest::Approx (3.0));
    CHECK (phazite::ui::parseDecibels (" 0.5 ").value_or (99.0) == doctest::Approx (0.5));
    CHECK (phazite::ui::parseDecibels ("-inf dB").value_or (99.0) == doctest::Approx (phazite::ui::silenceDb));
    CHECK_FALSE (phazite::ui::parseDecibels ("loud").has_value());
    CHECK_FALSE (phazite::ui::parseDecibels ("").has_value());
}

TEST_CASE ("Pan reads as center or a percentage left or right")
{
    CHECK (phazite::ui::formatPan (0.0) == "Center");
    CHECK (phazite::ui::formatPan (0.004) == "Center");
    CHECK (phazite::ui::formatPan (-0.3) == "30% left");
    CHECK (phazite::ui::formatPan (1.0) == "100% right");

    for (const auto pan : { -1.0, -0.3, 0.0, 0.55, 1.0 })
        CHECK (phazite::ui::parsePan (phazite::ui::formatPan (pan)).value_or (99.0) == doctest::Approx (pan));

    CHECK (phazite::ui::parsePan ("-40").value_or (99.0) == doctest::Approx (-0.4));
    CHECK (phazite::ui::parsePan ("25 R").value_or (99.0) == doctest::Approx (0.25));
    CHECK_FALSE (phazite::ui::parsePan ("somewhere").has_value());
}

TEST_CASE ("A device parameter's value reads as its unit says, and back")
{
    using phazite::devices::ParameterInfo;
    using phazite::devices::Unit;
    using phazite::ui::formatParameterValue;
    using phazite::ui::parseParameterValue;

    const auto parse = [] (const ParameterInfo& parameter, const char* text)
    { return parseParameterValue (parameter, text).value_or (-999.0f); };

    const ParameterInfo hertz { .id = "f",
                                .name = "F",
                                .minimum = 20.0f,
                                .maximum = 20000.0f,
                                .defaultValue = 1000.0f,
                                .unit = Unit::hertz };
    CHECK (formatParameterValue (hertz, 120.0f) == "120 Hz");
    CHECK (formatParameterValue (hertz, 45.5f) == "45.5 Hz");
    CHECK (formatParameterValue (hertz, 700.052f) == "700 Hz"); // three digits, not all it has ("700.052 Hz" until 2026-12-22)
    CHECK (formatParameterValue (hertz, 99.97f) == "100 Hz");
    CHECK (formatParameterValue (hertz, 1200.0f) == "1.20 kHz");
    CHECK (formatParameterValue (hertz, 9996.0f) == "10.0 kHz");
    CHECK (formatParameterValue (hertz, 12500.0f) == "12.5 kHz");
    CHECK (parse (hertz, "1.2k") == doctest::Approx (1200.0f));
    CHECK (parse (hertz, "1.5 kHz") == doctest::Approx (1500.0f));
    CHECK (parse (hertz, "80 Hz") == doctest::Approx (80.0f));
    CHECK (parse (hertz, "1200") == doctest::Approx (1200.0f));
    CHECK (parse (hertz, "5") == doctest::Approx (20.0f)); // kept to the range
    CHECK_FALSE (parseParameterValue (hertz, "loud").has_value());

    // A note's name reads as its frequency, as FabFilter's fields read one, with cents after it if any.
    CHECK (parse (hertz, "A4") == doctest::Approx (440.0f));
    CHECK (parse (hertz, "a3") == doctest::Approx (220.0f));
    CHECK (parse (hertz, "C#3+13") == doctest::Approx (440.0 * std::pow (2.0, (49.13 - 69.0) / 12.0)).epsilon (0.0001));
    CHECK_FALSE (parseParameterValue (hertz, "H4").has_value());

    // A range of less than an octave, a tuning's reference, shows a tenth of a hertz more.
    const ParameterInfo reference { .id = "r",
                                    .name = "Reference",
                                    .minimum = 415.0f,
                                    .maximum = 466.0f,
                                    .defaultValue = 440.0f,
                                    .unit = Unit::hertz };
    CHECK (formatParameterValue (reference, 440.0f) == "440.0 Hz");
    CHECK (formatParameterValue (reference, 432.5f) == "432.5 Hz");
    CHECK (parse (reference, "440.0 Hz") == doctest::Approx (440.0f));

    // A plain number to two decimals; a count, which steps by whole numbers, whole.
    const ParameterInfo plain { .id = "p", .name = "P", .minimum = 0.0f, .maximum = 10.0f };
    CHECK (formatParameterValue (plain, 2.5f) == "2.50");
    const ParameterInfo count { .id = "c", .name = "C", .minimum = 2.0f, .maximum = 64.0f, .defaultValue = 16.0f, .step = 1.0f };
    CHECK (formatParameterValue (count, 8.0f) == "8");
    CHECK (formatParameterValue (count, 64.0f) == "64");
    CHECK (parse (count, "8") == doctest::Approx (8.0f));

    const ParameterInfo gain { .id = "g", .name = "G", .minimum = -24.0f, .maximum = 24.0f, .unit = Unit::decibels };
    CHECK (formatParameterValue (gain, 3.0f) == "+3.0 dB");
    CHECK (parse (gain, "-6") == doctest::Approx (-6.0f));

    const ParameterInfo amount { .id = "a", .name = "A", .unit = Unit::percent };
    CHECK (formatParameterValue (amount, 0.35f) == "35%");
    CHECK (parse (amount, "35%") == doctest::Approx (0.35f));
    CHECK (parse (amount, "50") == doctest::Approx (0.5f));

    const ParameterInfo attack { .id = "t", .name = "T", .minimum = 0.0f, .maximum = 5000.0f, .unit = Unit::milliseconds };
    CHECK (formatParameterValue (attack, 12.5f) == "12.5 ms");
    CHECK (formatParameterValue (attack, 2.5f) == "2.50 ms");
    CHECK (formatParameterValue (attack, 1200.0f) == "1.20 s");
    CHECK (parse (attack, "250ms") == doctest::Approx (250.0f));
    CHECK (parse (attack, "1.5 s") == doctest::Approx (1500.0f));
    CHECK (parse (attack, "40") == doctest::Approx (40.0f));

    const ParameterInfo decay { .id = "d", .name = "D", .minimum = 0.0f, .maximum = 30.0f, .unit = Unit::seconds };
    CHECK (formatParameterValue (decay, 0.25f) == "250 ms");
    CHECK (formatParameterValue (decay, 1.2f) == "1.20 s");
    CHECK (parse (decay, "300 ms") == doctest::Approx (0.3f));
    CHECK (parse (decay, "2") == doctest::Approx (2.0f));

    const ParameterInfo tune { .id = "n", .name = "N", .minimum = -24.0f, .maximum = 24.0f, .unit = Unit::semitones };
    CHECK (formatParameterValue (tune, 7.0f) == "+7 st");
    CHECK (formatParameterValue (tune, -12.0f) == "-12 st");
    CHECK (formatParameterValue (tune, 0.0f) == "0 st");
    CHECK (formatParameterValue (tune, 0.5f) == "+0.5 st");
    CHECK (parse (tune, "+7 st") == doctest::Approx (7.0f));

    // A pitch reads to a cent, so that one a little off never reads as a whole semitone (6.97 read "+7 st"); and it is typed
    // in octaves too.
    CHECK (formatParameterValue (tune, 6.97f) == "+6.97 st");
    CHECK (formatParameterValue (tune, -0.25f) == "-0.25 st");
    CHECK (formatParameterValue (tune, 6.999f) == "+7 st"); // within a tenth of a cent
    CHECK (parse (tune, "6.97") == doctest::Approx (6.97f));
    CHECK (parse (tune, "1 oct") == doctest::Approx (12.0f));
    CHECK (parse (tune, "-7 semitones") == doctest::Approx (-7.0f));

    const ParameterInfo fine { .id = "c", .name = "C", .minimum = -100.0f, .maximum = 100.0f, .unit = Unit::cents };
    CHECK (formatParameterValue (fine, -15.0f) == "-15 ct");
    CHECK (formatParameterValue (fine, 12.5f) == "+12.5 ct");
    CHECK (parse (fine, "-15 cents") == doctest::Approx (-15.0f));

    // An angle to a tenth of a degree, with its sign or in words.
    const ParameterInfo angle { .id = "a", .name = "A", .maximum = 360.0f, .unit = Unit::degrees };
    const auto degreeSign = juce::String::fromUTF8 ("\xc2\xb0");
    CHECK (formatParameterValue (angle, 180.0f) == "180" + degreeSign);
    CHECK (formatParameterValue (angle, 320.4f) == "320.4" + degreeSign);
    CHECK (formatParameterValue (angle, 0.0f) == "0" + degreeSign);
    CHECK (parse (angle, "90") == doctest::Approx (90.0f));
    CHECK (parseParameterValue (angle, "320.4" + degreeSign).value_or (-999.0f) == doctest::Approx (320.4f));
    CHECK (parse (angle, "45 deg") == doctest::Approx (45.0f));
    CHECK (parse (angle, "270 degrees") == doctest::Approx (270.0f));
    CHECK (parse (angle, "400") == doctest::Approx (360.0f)); // kept to its range
    CHECK_FALSE (parseParameterValue (angle, "half").has_value());

    const ParameterInfo root { .id = "k", .name = "K", .maximum = 127.0f, .defaultValue = 60.0f, .unit = Unit::note, .step = 1.0f };
    CHECK (formatParameterValue (root, 61.0f) == "C#4");
    CHECK (parse (root, "C4") == doctest::Approx (60.0f));
    CHECK (parse (root, "Bb2") == doctest::Approx (46.0f));
    CHECK (parse (root, "C-1") == doctest::Approx (0.0f));
    CHECK (parse (root, "C#3+13") == doctest::Approx (49.0f)); // in its whole steps
    CHECK_FALSE (parseParameterValue (root, "C#3+").has_value());

    const ParameterInfo ratio { .id = "r", .name = "R", .minimum = 1.0f, .maximum = 20.0f, .defaultValue = 4.0f, .unit = Unit::ratio };
    CHECK (formatParameterValue (ratio, 4.0f) == "4.0:1");
    CHECK (parse (ratio, "8:1") == doctest::Approx (8.0f));

    static constexpr std::string_view shapes[] = { "Sine", "Saw", "Square" };
    const ParameterInfo shape { .id = "s", .name = "S", .minimum = 0.0f, .maximum = 2.0f, .unit = Unit::choice, .choices = shapes };
    CHECK (formatParameterValue (shape, 1.0f) == "Saw");
    CHECK (parse (shape, "square") == doctest::Approx (2.0f));
    CHECK (parse (shape, "1") == doctest::Approx (0.0f)); // the first choice
    CHECK_FALSE (parseParameterValue (shape, "triangle").has_value());

    const ParameterInfo power { .id = "p", .name = "P", .unit = Unit::toggle };
    CHECK (formatParameterValue (power, 1.0f) == "On");
    CHECK (formatParameterValue (power, 0.0f) == "Off");
    CHECK (parse (power, "off") == doctest::Approx (0.0f));

    const ParameterInfo q { .id = "q", .name = "Q", .minimum = 0.1f, .maximum = 18.0f, .defaultValue = 0.71f };
    CHECK (formatParameterValue (q, 0.71f) == "0.71");
    CHECK (parse (q, "2.5") == doctest::Approx (2.5f));

    // What a value shows, read back, is the value again (to the digits shown).
    for (const auto& [parameter, value] : { std::pair { hertz, 632.0f }, std::pair { hertz, 4370.0f }, std::pair { gain, -7.5f },
                                            std::pair { attack, 87.5f }, std::pair { decay, 3.25f }, std::pair { tune, -5.0f } })
    {
        CAPTURE (value);
        CHECK (parse (parameter, formatParameterValue (parameter, value).toRawUTF8()) == doctest::Approx (value).epsilon (0.005));
    }
}

TEST_CASE ("Tempos read in beats per minute, to a hundredth, and time signatures as beats over the note")
{
    CHECK (phazite::ui::formatTempo (120.0) == "120 BPM");
    CHECK (phazite::ui::formatTempo (128.5) == "128.5 BPM");
    CHECK (phazite::ui::formatTempo (87.25) == "87.25 BPM");
    CHECK (phazite::ui::formatTempo (99.999) == "100 BPM");

    // The number alone, which a range of tempos is written with ("50 to 260 BPM"), not cut from the shown text.
    CHECK (phazite::ui::formatTempoValue (120.0) == "120");
    CHECK (phazite::ui::formatTempoValue (128.5) == "128.5");
    CHECK (phazite::ui::formatTempoValue (99.999) == "100");

    CHECK (phazite::ui::parseTempo ("128").value_or (0.0) == doctest::Approx (128.0));
    CHECK (phazite::ui::parseTempo (" 128.5 bpm ").value_or (0.0) == doctest::Approx (128.5));
    CHECK (phazite::ui::parseTempo ("90BPM").value_or (0.0) == doctest::Approx (90.0));
    CHECK_FALSE (phazite::ui::parseTempo ("fast").has_value());
    CHECK_FALSE (phazite::ui::parseTempo ("").has_value());

    CHECK (phazite::ui::formatTimeSignature ({ 6, 8 }) == "6/8");
    CHECK (phazite::ui::parseTimeSignature ("6/8") == phazite::TimeSignature { 6, 8 });
    CHECK (phazite::ui::parseTimeSignature (" 11 / 16 ") == phazite::TimeSignature { 11, 16 });
    CHECK (phazite::ui::parseTimeSignature ("7 8") == phazite::TimeSignature { 7, 8 });

    for (const auto* text : { "", "6", "6/", "/8", "6/8/4", "6/7", "0/4", "33/4", "-3/4", "3.5/4", "six eight", "100000000006/8" })
    {
        CAPTURE (text);
        CHECK_FALSE (phazite::ui::parseTimeSignature (text).has_value());
    }
}

TEST_CASE ("Loudness, true peaks, durations and sample rates read as export tools write them")
{
    CHECK (phazite::ui::formatLoudness (-14.0) == "-14.0 LUFS");
    CHECK (phazite::ui::formatLoudness (-23.04) == "-23.0 LUFS");
    CHECK (phazite::ui::parseLoudness ("-14").value_or (0.0) == doctest::Approx (-14.0));
    CHECK (phazite::ui::parseLoudness (" -16.5 LUFS ").value_or (0.0) == doctest::Approx (-16.5));
    CHECK (phazite::ui::parseLoudness ("-24 lkfs").value_or (0.0) == doctest::Approx (-24.0));
    CHECK_FALSE (phazite::ui::parseLoudness ("loud").has_value());

    CHECK (phazite::ui::formatTruePeak (-1.0) == "-1.0 dBTP");
    CHECK (phazite::ui::formatTruePeak (-0.04) == "0.0 dBTP");
    CHECK (phazite::ui::parseTruePeak ("-2 dBTP").value_or (0.0) == doctest::Approx (-2.0));
    CHECK (phazite::ui::parseTruePeak ("-0.5dB").value_or (0.0) == doctest::Approx (-0.5));
    CHECK_FALSE (phazite::ui::parseTruePeak ("").has_value());

    CHECK (phazite::ui::formatDuration (4.4) == "0:04");
    CHECK (phazite::ui::formatDuration (151.0) == "2:31");
    CHECK (phazite::ui::formatDuration (3665.0) == "61:05");

    CHECK (phazite::ui::formatSampleRate (44100.0) == "44.1 kHz");
    CHECK (phazite::ui::formatSampleRate (48000.0) == "48 kHz");
    CHECK (phazite::ui::formatSampleRate (88200.0) == "88.2 kHz");

    CHECK (phazite::ui::getShowInFolderText().startsWith ("Show in "));
}

TEST_CASE ("A value typed with an ending the readers took before reads as it did: with or without a space, in any case, signed")
{
    using phazite::devices::ParameterInfo;
    using phazite::devices::Unit;
    using Reader = std::function<std::optional<double> (const juce::String&)>;

    // Each ending in the forms a user types it ("6dB", "-6 db", "+6 DB", "6.5 Db"), read as the number times the ending's
    // scale. A decimal comma ("6,5 dB") was never read, and isn't.
    const auto check = [] (const Reader& read, const char* ending, double scale)
    {
        const auto e = juce::String::fromUTF8 (ending);
        const std::pair<juce::String, double> forms[] = { { "6" + e, 6.0 },
                                                          { "-6 " + e.toLowerCase(), -6.0 },
                                                          { " +6  " + e.toUpperCase() + " ", 6.0 },
                                                          { "6.5 " + e.substring (0, 1).toUpperCase() + e.substring (1), 6.5 } };

        for (const auto& [typed, number] : forms)
        {
            CAPTURE (typed.toStdString());
            const auto value = read (typed);
            REQUIRE (value.has_value());
            CHECK (*value == doctest::Approx (number * scale));
        }

        CAPTURE (ending);
        CHECK_FALSE (read ("6,5 " + e).has_value());
    };

    const auto parameter = [] (const ParameterInfo& info) -> Reader
    {
        return [info] (const juce::String& typed) -> std::optional<double>
        {
            const auto value = phazite::ui::parseParameterValue (info, typed);
            return value.has_value() ? std::optional<double> (*value) : std::nullopt;
        };
    };

    // Decibels: the text before the first "db", whatever follows it ("-6 dBFS").
    for (const auto* ending : { "db", "dbfs", "dbu", "dbtp" })
        check (phazite::ui::parseDecibels, ending, 1.0);

    check (phazite::ui::parseTruePeak, "dbtp", 1.0);
    check (phazite::ui::parseTruePeak, "db", 1.0);

    for (const auto* ending : { "lufs", "lkfs", "lu" })
        check (phazite::ui::parseLoudness, ending, 1.0);

    check (phazite::ui::parseTempo, "bpm", 1.0);

    // A pan's percentage to a side ("6 L", "+6 right": the side's, whatever the sign), or a signed one ("-6%").
    for (const auto* ending : { "left", "l", "right", "r", "%" })
    {
        const auto e = juce::String (ending);
        const auto bySign = e == "%";
        const auto side = e.startsWith ("l") ? -1.0 : 1.0;
        const std::pair<juce::String, double> forms[] = { { "6" + e, 0.06 * side },
                                                          { "-6 " + e, bySign ? -0.06 : 0.06 * side },
                                                          { " +6  " + e.toUpperCase() + " ", 0.06 * side },
                                                          { "6.5 " + e.substring (0, 1).toUpperCase() + e.substring (1), 0.065 * side } };

        for (const auto& [typed, pan] : forms)
        {
            CAPTURE (typed.toStdString());
            CHECK (phazite::ui::parsePan (typed).value_or (99.0) == doctest::Approx (pan));
        }
    }

    // A device's parameters, each unit's endings.
    const ParameterInfo hertz { .id = "f", .name = "F", .minimum = -20000.0f, .maximum = 20000.0f, .unit = Unit::hertz };
    check (parameter (hertz), "hz", 1.0);
    check (parameter (hertz), "khz", 1000.0);
    check (parameter (hertz), "k", 1000.0);

    const ParameterInfo milliseconds { .id = "m", .name = "M", .minimum = -100000.0f, .maximum = 100000.0f, .unit = Unit::milliseconds };
    check (parameter (milliseconds), "ms", 1.0);
    check (parameter (milliseconds), "s", 1000.0);

    const ParameterInfo seconds { .id = "s", .name = "S", .minimum = -1000.0f, .maximum = 1000.0f, .unit = Unit::seconds };
    check (parameter (seconds), "s", 1.0);
    check (parameter (seconds), "ms", 0.001);

    const ParameterInfo percent { .id = "p", .name = "P", .minimum = -10.0f, .maximum = 10.0f, .unit = Unit::percent };
    check (parameter (percent), "%", 0.01);

    const ParameterInfo decibels { .id = "d", .name = "D", .minimum = -100.0f, .maximum = 100.0f, .unit = Unit::decibels };
    check (parameter (decibels), "db", 1.0);
    check (parameter (decibels), "dbfs", 1.0);

    const ParameterInfo semitones { .id = "n", .name = "N", .minimum = -100.0f, .maximum = 100.0f, .unit = Unit::semitones };

    for (const auto* ending : { "st", "semitones", "semitone", "semis", "semi" })
        check (parameter (semitones), ending, 1.0);

    for (const auto* ending : { "octaves", "octave", "oct" })
        check (parameter (semitones), ending, 12.0);

    const ParameterInfo cents { .id = "c", .name = "C", .minimum = -100.0f, .maximum = 100.0f, .unit = Unit::cents };

    for (const auto* ending : { "cents", "cent", "ct" })
        check (parameter (cents), ending, 1.0);

    const ParameterInfo degrees { .id = "a", .name = "A", .minimum = -360.0f, .maximum = 360.0f, .unit = Unit::degrees };

    for (const auto* ending : { "\xc2\xb0", "degrees", "degree", "deg" })
        check (parameter (degrees), ending, 1.0);

    const ParameterInfo ratio { .id = "r", .name = "R", .minimum = -20.0f, .maximum = 20.0f, .unit = Unit::ratio };
    check (parameter (ratio), ":1", 1.0);

    // The words, in any case.
    for (const auto* word : { "-inf", "-INF", "-Infinity", "-inf dB", "-INFINITY DB", "-inf dBFS" })
    {
        CAPTURE (word);
        CHECK (phazite::ui::parseDecibels (word).value_or (99.0) == doctest::Approx (phazite::ui::silenceDb));
    }

    for (const auto* word : { "center", "Centre", "C", " CENTER " })
    {
        CAPTURE (word);
        CHECK (phazite::ui::parsePan (word).value_or (99.0) == doctest::Approx (0.0));
    }

    const ParameterInfo power { .id = "w", .name = "W", .unit = Unit::toggle };

    for (const auto* word : { "on", "On", "ON", "1", "yes", "Yes", "true", "TRUE" })
    {
        CAPTURE (word);
        CHECK (phazite::ui::parseParameterValue (power, word).value_or (-1.0f) == doctest::Approx (1.0f));
    }

    for (const auto* word : { "off", "Off", "OFF", "0", "no", "NO", "false", "False" })
    {
        CAPTURE (word);
        CHECK (phazite::ui::parseParameterValue (power, word).value_or (-1.0f) == doctest::Approx (0.0f));
    }
}
