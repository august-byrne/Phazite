// SPDX-License-Identifier: AGPL-3.0-or-later
// A value a command takes as an argument or gives back as its result, for scripts and an assistant
// (docs/design/commands-keys-help.md: Commands with parameters): nothing, a switch, a whole number, a number, text, a list
// or a record of named values, as JSON has them. And JSON itself: read from what comes from outside (an assistant's
// message), within limits, and written. The model's own, not juce::var and juce::JSON, so that what a command takes and
// gives is the model's to define and a message that comes from anyone is read by a reader that bounds what it does.
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite
{
class JsonReader;

class CommandValue
{
public:
    enum class Kind
    {
        none,
        boolean,
        integer,
        number,
        text,
        list,
        record
    };

    CommandValue() = default; // none
    CommandValue (bool);
    CommandValue (int);
    CommandValue (std::int64_t);
    CommandValue (std::uint64_t); // an ID's raw value; one past std::int64_t's greatest is written as that greatest
    CommandValue (double);        // one that isn't finite is none: JSON has no such number
    CommandValue (const juce::String&);
    CommandValue (const char* utf8); // not taken as a bool

    static CommandValue makeList();   // an empty list
    static CommandValue makeRecord(); // an empty record

    Kind getKind() const noexcept { return kind; }
    bool isNone() const noexcept { return kind == Kind::none; }
    bool isList() const noexcept { return kind == Kind::list; }
    bool isRecord() const noexcept { return kind == Kind::record; }

    // Its value as that kind, or none. A whole number is a number too; a number is a whole number only where it is whole and
    // within std::int64_t's range (2.0 is 2, 2.5 none), as JSON doesn't tell 2 from 2.0.
    std::optional<bool> asBoolean() const;
    std::optional<std::int64_t> asInteger() const;
    std::optional<double> asNumber() const;
    std::optional<juce::String> asText() const;

    // A list's items, or a record's members in the order they were set: how many, each one's value, and a member's name. Past
    // the end, and for any other kind, a value that is none and an empty name.
    int size() const noexcept { return (int) items.size(); }
    const CommandValue& operator[] (int index) const;
    juce::String getName (int index) const;

    // A record's member by its name, or nullptr (also for any other kind).
    const CommandValue* find (const juce::String& name) const;

    // Adds an item to a list (a value that is none becomes a list first), or sets a record's member, replacing the value of
    // one it has (a value that is none becomes a record first). Each asserts for any other kind, which it leaves as it is.
    void add (CommandValue item);
    void set (const juce::String& name, CommandValue value);

    // Of the same kind and the same value, a record's members in the same order.
    bool operator== (const CommandValue&) const;

private:
    friend class JsonReader; // CommandValue.cpp: adds a record's members without looking for each name again

    Kind kind = Kind::none;
    bool boolean = false;
    std::int64_t integer = 0;
    double number = 0.0;
    juce::String text;
    std::vector<CommandValue> items; // a list's, or a record's members' values
    juce::StringArray names;         // a record's members' names, beside items
};

//==============================================================================
// JSON (RFC 8259), read from UTF-8 that may come from anyone: any value at its top, with white space around it. Refused,
// with why, for anything else: more than maxBytes, nesting deeper than maxDepth, more than maxItems values in lists and records, a record of more than maxMembers, a
// member named twice in one record, text with a raw control character in it, a number JSON doesn't write (a leading 0, a
// lone sign, NaN), anything after the value. A number with no fraction and no exponent that fits std::int64_t is a whole
// number, any other a number (one too large for a double is refused). Text is made valid: a byte that starts no
// character of UTF-8, or one cut short, and an escaped surrogate without its pair or an escaped NUL, each read as U+FFFD.
struct JsonLimits
{
    std::size_t maxBytes = 8 * 1024 * 1024;
    int maxDepth = 64;
    int maxMembers = 4096;  // of one record: no message needs more
    int maxItems = 1 << 20; // the items of every list and the members of every record in the message, all told
};

struct JsonRead
{
    std::optional<CommandValue> value {}; // none where it was refused
    juce::String error {};                // why it was refused, with where (the byte); empty where it was read
};

JsonRead readJson (std::string_view utf8, const JsonLimits& = {});

// JSON written as one line of UTF-8, with no white space between its parts: a record's members in their order, a number
// as the shortest text that reads back as the same double, text with only what JSON must escape escaped.
std::string writeJson (const CommandValue&);
} // namespace phazite
