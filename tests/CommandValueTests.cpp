// SPDX-License-Identifier: AGPL-3.0-or-later
// The values commands take and give back (src/model/commands/CommandValue.h): their kinds and conversions, and JSON read
// from anyone and written.
#include "TestHelpers.h"
#include "model/commands/CommandValue.h"

#include <PhaziteText/model-commands.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <string_view>

namespace
{
namespace words = ::phazite::text::model::commands;
using phazite::CommandValue;
using Kind = CommandValue::Kind;

CommandValue read (std::string_view json)
{
    const auto result = phazite::readJson (json);
    INFO (json);
    INFO (result.error);
    REQUIRE (result.value.has_value());
    CHECK (result.error.isEmpty());
    return *result.value;
}

juce::String refusal (std::string_view json, const phazite::JsonLimits& limits = {})
{
    const auto result = phazite::readJson (json, limits);
    INFO (json);
    CHECK_FALSE (result.value.has_value());
    CHECK (result.error.isNotEmpty());
    return result.error;
}

juce::String textOf (std::string_view json)
{
    const auto value = read (json);
    REQUIRE (value.getKind() == Kind::text);
    return *value.asText();
}

// A value of any kind, nested at most depth levels, from a fixed seed: text with any character, numbers of any size.
CommandValue makeRandomValue (std::mt19937_64& random, int depth)
{
    const auto pick = std::uniform_int_distribution<int> (0, depth > 0 ? 6 : 4) (random);

    switch (pick)
    {
        case 0:
            return {};
        case 1:
            return CommandValue ((random() & 1) != 0);
        case 2:
            return CommandValue ((std::int64_t) random());
        case 3:
        {
            double number = 0.0;

            do
                number = std::bit_cast<double> ((std::uint64_t) random());
            while (! std::isfinite (number));

            return CommandValue (number);
        }
        case 4:
        {
            juce::String text;
            const auto length = std::uniform_int_distribution<int> (0, 12) (random);

            for (int i = 0; i < length; ++i)
            {
                auto character = (juce::juce_wchar) std::uniform_int_distribution<int> (1, 0x10ffff) (random);

                if (character >= 0xd800 && character <= 0xdfff)
                    character = 0xe000;

                if ((random() & 3) == 0)
                    character = (juce::juce_wchar) std::uniform_int_distribution<int> (1, 0x7f) (random);

                text += juce::String::charToString (character);
            }

            return CommandValue (text);
        }
        case 5:
        {
            auto list = CommandValue::makeList();
            const auto count = std::uniform_int_distribution<int> (0, 4) (random);

            for (int i = 0; i < count; ++i)
                list.add (makeRandomValue (random, depth - 1));

            return list;
        }
        default:
        {
            auto record = CommandValue::makeRecord();
            const auto count = std::uniform_int_distribution<int> (0, 4) (random);

            for (int i = 0; i < count; ++i)
                record.set ("m" + juce::String (i) + juce::String::charToString ((juce::juce_wchar) (0x4e00 + i)),
                            makeRandomValue (random, depth - 1));

            return record;
        }
    }
}

bool sameBits (const CommandValue& a, const CommandValue& b)
{
    if (a.getKind() != b.getKind() || a.size() != b.size())
        return false;

    if (a.getKind() == Kind::number)
        return std::bit_cast<std::uint64_t> (*a.asNumber()) == std::bit_cast<std::uint64_t> (*b.asNumber());

    if (a.getKind() == Kind::list || a.getKind() == Kind::record)
    {
        for (int i = 0; i < a.size(); ++i)
            if (a.getName (i) != b.getName (i) || ! sameBits (a[i], b[i]))
                return false;

        return true;
    }

    return a == b;
}
} // namespace

TEST_CASE ("A command value is of one kind, and reads as another only where that holds its value")
{
    CHECK (CommandValue().isNone());
    CHECK (CommandValue (true).getKind() == Kind::boolean);
    CHECK (CommandValue (3).getKind() == Kind::integer);
    CHECK (CommandValue ((std::int64_t) -3).getKind() == Kind::integer);
    CHECK (CommandValue (2.5).getKind() == Kind::number);
    CHECK (CommandValue ("words").getKind() == Kind::text); // not taken as a bool
    CHECK (CommandValue (juce::String ("words")).getKind() == Kind::text);
    CHECK (CommandValue (std::numeric_limits<double>::quiet_NaN()).isNone());
    CHECK (CommandValue (std::numeric_limits<double>::infinity()).isNone());

    // An ID's raw value past std::int64_t's greatest is that greatest.
    CHECK (CommandValue (std::numeric_limits<std::uint64_t>::max()).asInteger() == std::numeric_limits<std::int64_t>::max());
    CHECK (CommandValue ((std::uint64_t) 12).asInteger() == 12);

    // A whole number is a number; a number is a whole number only where it is whole and within range.
    CHECK (CommandValue (7).asNumber() == 7.0);
    CHECK (CommandValue (2.0).asInteger() == 2);
    CHECK_FALSE (CommandValue (2.5).asInteger().has_value());
    CHECK_FALSE (CommandValue (1.0e19).asInteger().has_value());
    CHECK_FALSE (CommandValue (-1.0e19).asInteger().has_value());

    // Nothing else converts.
    CHECK_FALSE (CommandValue (true).asInteger().has_value());
    CHECK_FALSE (CommandValue (1).asBoolean().has_value());
    CHECK_FALSE (CommandValue ("1").asNumber().has_value());
    CHECK_FALSE (CommandValue (1).asText().has_value());
    CHECK_FALSE (CommandValue().asBoolean().has_value());

    // Different kinds are different values, even where they hold the same number.
    CHECK_FALSE (CommandValue (2) == CommandValue (2.0));
    CHECK (CommandValue (2) == CommandValue ((std::int64_t) 2));
}

TEST_CASE ("A list and a record hold their values in order, and give none past their end")
{
    auto list = CommandValue::makeList();
    CHECK (list.isList());
    CHECK (list.size() == 0);
    list.add (1);
    list.add ("two");
    CHECK (list.size() == 2);
    CHECK (list[1] == CommandValue ("two"));
    CHECK (list[2].isNone());
    CHECK (list[-1].isNone());
    CHECK (list.find ("two") == nullptr);

    CommandValue becomesList;
    becomesList.add (true);
    CHECK (becomesList.isList());

    CommandValue record;
    record.set ("b", 1);
    record.set ("a", 2);
    record.set ("b", 3); // replaces, keeping its place
    CHECK (record.isRecord());
    REQUIRE (record.size() == 2);
    CHECK (record.getName (0) == "b");
    CHECK (record[0] == CommandValue (3));
    CHECK (record.getName (1) == "a");
    CHECK (record.getName (2).isEmpty());
    REQUIRE (record.find ("a") != nullptr);
    CHECK (*record.find ("a") == CommandValue (2));
    CHECK (record.find ("c") == nullptr);

    // Order counts in a record.
    CommandValue other;
    other.set ("a", 2);
    other.set ("b", 3);
    CHECK_FALSE (record == other);
}

TEST_CASE ("JSON is read as values of every kind, nested, with white space between them")
{
    CHECK (read ("null").isNone());
    CHECK (read ("true") == CommandValue (true));
    CHECK (read ("false") == CommandValue (false));
    CHECK (read ("0") == CommandValue (0));
    CHECK (read ("-0").getKind() == Kind::integer);
    CHECK (read ("-12") == CommandValue (-12));
    CHECK (read ("9223372036854775807") == CommandValue (std::numeric_limits<std::int64_t>::max()));
    CHECK (read ("-9223372036854775808") == CommandValue (std::numeric_limits<std::int64_t>::min()));
    CHECK (read ("9223372036854775808") == CommandValue (9223372036854775808.0)); // past std::int64_t: a number
    CHECK (read ("2.0") == CommandValue (2.0));
    CHECK (read ("2.0").asInteger() == 2);
    CHECK (read ("1e3") == CommandValue (1000.0));
    CHECK (read ("1E-2") == CommandValue (0.01));
    CHECK (read ("-1.5e+2") == CommandValue (-150.0));
    CHECK (read ("\"\"") == CommandValue (juce::String()));
    CHECK (read (" \t\r\n[ ]\n") == CommandValue::makeList());
    CHECK (read ("{}") == CommandValue::makeRecord());

    // A number too small to hold is 0 (one too large is refused: below), however its digits write it.
    CHECK (read ("1e-400") == CommandValue (0.0));
    CHECK (read ("1" + std::string (400, '0') + "e-800") == CommandValue (0.0));
    CHECK (read ("0." + std::string (400, '0') + "1") == CommandValue (0.0));
    CHECK (read ("1" + std::string (400, '0') + "e-390") == CommandValue (1.0e10));

    const auto nested = read (" { \"notes\" : [ { \"pitch\" : 60 , \"start\" : 0.5 } , [ ] , null ] , \"replace\" : true } ");
    REQUIRE (nested.isRecord());
    REQUIRE (nested.size() == 2);
    CHECK (nested.getName (0) == "notes");
    const auto& notes = *nested.find ("notes");
    REQUIRE (notes.size() == 3);
    CHECK (*notes[0].find ("pitch") == CommandValue (60));
    CHECK (*notes[0].find ("start") == CommandValue (0.5));
    CHECK (notes[1] == CommandValue::makeList());
    CHECK (notes[2].isNone());
    CHECK (*nested.find ("replace") == CommandValue (true));
}

TEST_CASE ("JSON's text is read with its escapes, and made valid where it isn't")
{
    CHECK (textOf (R"("a\"b\\c\/d\b\f\n\r\t")") == juce::String ("a\"b\\c/d\b\f\n\r\t"));
    CHECK (textOf (R"("\u00e9\u4E2D")") == juce::String (juce::CharPointer_UTF8 ("\xc3\xa9\xe4\xb8\xad")));
    CHECK (textOf ("\"\xc3\xa9\xf0\x9f\x8e\xb5\"") == juce::String (juce::CharPointer_UTF8 ("\xc3\xa9\xf0\x9f\x8e\xb5")));

    // A surrogate pair is one character; one alone, or NUL, is U+FFFD.
    const auto replacement = juce::String::charToString ((juce::juce_wchar) 0xfffd);
    CHECK (textOf (R"("\ud83c\udfb5")") == juce::String (juce::CharPointer_UTF8 ("\xf0\x9f\x8e\xb5")));
    CHECK (textOf (R"("\ud83cx")") == replacement + "x");
    CHECK (textOf (R"("\ud83c\u0041")") == replacement + "A");
    CHECK (textOf (R"("\udfb5")") == replacement);
    CHECK (textOf (R"("a\u0000b")") == "a" + replacement + "b");

    // Bytes that aren't UTF-8: each that starts no character, or a character cut short, is U+FFFD, and the byte that cut it
    // short is read again.
    CHECK (textOf ("\"a\xff"
                   "b\"")
           == "a" + replacement + "b");
    CHECK (textOf ("\"\xc3"
                   "b\"")
           == replacement + "b");
    CHECK (textOf ("\"\xe4\xb8\"") == replacement);
    CHECK (textOf ("\"\xf0\x9f\x8e\"") == replacement);
    CHECK (textOf ("\"\xc0\xaf\"") == replacement + replacement); // an overlong form
    CHECK (textOf ("\"\xed\xa0\x80\"") == replacement);           // a surrogate written in UTF-8
    CHECK (textOf ("\"\xf4\x90\x80\x80\"") == replacement);       // past U+10FFFF
    CHECK (textOf ("\"\x80\"") == replacement);                   // a byte that only continues a character
}

TEST_CASE ("JSON that isn't, or is past a limit, is refused with why and where")
{
    using juce::int64;

    CHECK (refusal ("") == words::json::unexpectedEnd);
    CHECK (refusal ("   ") == words::json::unexpectedEnd);
    CHECK (refusal ("nul") == words::json::unexpected ((int64) 0));
    CHECK (refusal ("True") == words::json::unexpected ((int64) 0));
    CHECK (refusal ("[1,]") == words::json::unexpected ((int64) 3));
    CHECK (refusal ("[1 2]") == words::json::unexpected ((int64) 3));
    CHECK (refusal ("{\"a\" 1}") == words::json::unexpected ((int64) 5));
    CHECK (refusal ("{\"a\":1,}") == words::json::unexpected ((int64) 7));
    CHECK (refusal ("{1:2}") == words::json::unexpected ((int64) 1));
    CHECK (refusal ("[1") == words::json::unexpectedEnd);
    CHECK (refusal ("{\"a\":") == words::json::unexpectedEnd);
    CHECK (refusal ("\"abc") == words::json::unexpectedEnd);
    CHECK (refusal ("1 2") == words::json::afterValue ((int64) 2));
    CHECK (refusal ("{} x") == words::json::afterValue ((int64) 3));

    // Numbers JSON doesn't write.
    for (const auto* number : { "01", "-", "+1", "1.", ".5", "1e", "1e+", "NaN", "-Infinity", "0x10", "--1" })
    {
        const auto error = refusal (number);
        INFO (number);
        CHECK ((error == words::json::badNumber ((int64) 0) || error == words::json::unexpected ((int64) 0)
                || error == words::json::afterValue ((int64) 1)));
    }

    CHECK (refusal ("1e400") == words::json::numberTooLarge ((int64) 0));
    CHECK (refusal ("[0, -1" + std::string (400, '0') + "]") == words::json::numberTooLarge ((int64) 4));

    // Text with a raw control character, and escapes JSON doesn't have.
    CHECK (refusal ("\"a\nb\"") == words::json::controlInText ((int64) 2));
    CHECK (refusal (R"("\x41")") == words::json::badEscape ((int64) 1));
    CHECK (refusal (R"("\u12G4")") == words::json::badEscape ((int64) 1));
    CHECK (refusal (R"("\ud83c\uZZZZ")") == words::json::badEscape ((int64) 7));

    // A member named twice in one record (the same name in two records is fine).
    CHECK (refusal (R"({"a":1,"a":2})") == words::json::nameTwice (juce::String ("a"), (int64) 7));
    CHECK (read (R"([{"a":1},{"a":2}])").size() == 2);

    // Each limit, just within and just past.
    phazite::JsonLimits limits;
    limits.maxBytes = 4;
    CHECK (phazite::readJson ("1234", limits).value.has_value());
    CHECK (refusal ("12345", limits) == words::json::tooLong ((int64) 4));

    limits = {};
    limits.maxDepth = 2;
    CHECK (phazite::readJson ("[[1]]", limits).value.has_value());
    CHECK (refusal ("[[[1]]]", limits) == words::json::tooDeep (2, (int64) 2));
    CHECK (refusal (R"({"a":{"b":{}}})", limits) == words::json::tooDeep (2, (int64) 10));

    limits = {};
    limits.maxItems = 2;
    CHECK (phazite::readJson ("[1,2]", limits).value.has_value());
    CHECK (refusal ("[1,2,3]", limits) == words::json::tooMany (2, (int64) 5));
    CHECK (phazite::readJson (R"({"a":1,"b":2})", limits).value.has_value());
    CHECK (refusal (R"({"a":1,"b":2,"c":3})", limits) == words::json::tooMany (2, (int64) 13));

    // The limit counts the values of every list and record in the message, all told.
    limits = {};
    limits.maxItems = 3;
    CHECK (phazite::readJson ("[[1],[]]", limits).value.has_value());
    CHECK (refusal ("[[1],[2]]", limits) == words::json::tooMany (3, (int64) 6));

    // The default depth stops a message that nests without end.
    CHECK (refusal (std::string (100000, '[')) == words::json::tooDeep (64, (int64) 64));
}

namespace
{
// A record of so many members, "k0" to "k<count - 1>", each its number, without its closing brace.
std::string makeRecordText (int count)
{
    std::string json = "{";

    for (int i = 0; i < count; ++i)
        json += (i > 0 ? ",\"k" : "\"k") + std::to_string (i) + "\":" + std::to_string (i);

    return json;
}
} // namespace

TEST_CASE ("A record holds at most so many members, each name checked once, and a message of many full records reads")
{
    const phazite::JsonLimits limits;
    const auto json = makeRecordText (limits.maxMembers);
    const auto read = phazite::readJson (json + "}");
    REQUIRE (read.value.has_value());
    REQUIRE (read.value->size() == limits.maxMembers);
    CHECK (read.value->getName (limits.maxMembers - 1) == "k" + juce::String (limits.maxMembers - 1));
    CHECK (*read.value->find ("k1234") == CommandValue (1234));

    // One more member is refused, and so is the same name again.
    CHECK (refusal (json + ",\"more\":0}") == words::json::tooManyMembers (limits.maxMembers, (juce::int64) json.size() + 1));
    CHECK (refusal (makeRecordText (100) + ",\"k7\":0}")
           == words::json::nameTwice (juce::String ("k7"), (juce::int64) makeRecordText (100).size() + 1));

    // As many values as the message may hold, in full records: a reader that looked for each name among those before it
    // would take minutes over this.
    const auto records = limits.maxItems / (limits.maxMembers + 1);
    std::string many = "[";

    for (int i = 0; i < records; ++i)
        many += (i > 0 ? "," : "") + json + "}";

    phazite::JsonLimits roomy;
    roomy.maxBytes = 64 * 1024 * 1024;
    const auto all = phazite::readJson (many + "]", roomy);
    REQUIRE (all.value.has_value());
    CHECK (all.value->size() == records);
}

TEST_CASE ("JSON is written on one line, escaping only what it must, numbers as the shortest text that reads back")
{
    CHECK (phazite::writeJson ({}) == "null");
    CHECK (phazite::writeJson (true) == "true");
    CHECK (phazite::writeJson (-12) == "-12");
    CHECK (phazite::writeJson (std::numeric_limits<std::int64_t>::min()) == "-9223372036854775808");
    CHECK (phazite::writeJson (0.1) == "0.1");
    CHECK (phazite::writeJson (2.0) == "2.0"); // a number that is whole stays a number
    CHECK (phazite::writeJson (-0.0) == "-0.0");
    CHECK (phazite::writeJson (1.0e300) == "1e+300");
    CHECK (phazite::writeJson (juce::String ("a\"b\\c\n\r\t\b\f") + juce::String::charToString (1) + "/")
           == R"("a\"b\\c\n\r\t\b\f\u0001/")");
    CHECK (phazite::writeJson (juce::String (juce::CharPointer_UTF8 ("\xc3\xa9\xf0\x9f\x8e\xb5")))
           == "\"\xc3\xa9\xf0\x9f\x8e\xb5\""); // as UTF-8, unescaped

    CommandValue record;
    record.set ("list", CommandValue::makeList());
    record.set ("x", 1);
    auto inner = CommandValue::makeList();
    inner.add ("a");
    inner.add ({});
    record.set ("y", inner);
    CHECK (phazite::writeJson (record) == R"({"list":[],"x":1,"y":["a",null]})");
}

TEST_CASE ("Values written as JSON read back the same, every number to the bit")
{
    std::mt19937_64 random (20261223);

    for (int i = 0; i < 2000; ++i)
    {
        const auto value = makeRandomValue (random, 4);
        const auto json = phazite::writeJson (value);
        const auto back = phazite::readJson (json);
        INFO (json);
        INFO (back.error);
        REQUIRE (back.value.has_value());
        CHECK (sameBits (*back.value, value));
        CHECK (phazite::writeJson (*back.value) == json);
    }

    // Doubles at the edges.
    for (const auto number :
         { std::numeric_limits<double>::min(), std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max(),
           -std::numeric_limits<double>::max(), 0.1 + 0.2, 1.0 / 3.0, 9007199254740993.0, 123456789012345680.0 })
    {
        const auto back = phazite::readJson (phazite::writeJson (number));
        REQUIRE (back.value.has_value());
        CHECK (std::bit_cast<std::uint64_t> (*back.value->asNumber()) == std::bit_cast<std::uint64_t> (number));
    }
}
