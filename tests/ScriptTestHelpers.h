// SPDX-License-Identifier: AGPL-3.0-or-later
// What the tests of the script's commands (src/model/scripting/ScriptCommands.h) share: arguments and results made and read as
// values (CommandValue.h), and a command run as a read, as a change checked with UndoCheck (UndoCheck.h: one undo step named
// after it), or as a refusal, which leaves the song and its history as they were.
#pragma once

#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/CommandValue.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/ProjectContext.h"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <utility>

namespace phazite::test::script
{
template <typename Kind>
inline CommandValue idOf (phazite::ItemID<Kind> id)
{
    return CommandValue ((std::int64_t) id.getRaw());
}

template <typename ID>
ID idFrom (const CommandValue& value)
{
    REQUIRE (value.asInteger().has_value());
    return ID::fromRaw ((std::uint64_t) *value.asInteger());
}

inline CommandValue record (std::initializer_list<std::pair<const char*, CommandValue>> members)
{
    auto made = CommandValue::makeRecord();

    for (const auto& [name, value] : members)
        made.set (name, value);

    return made;
}

inline CommandValue listOf (std::initializer_list<CommandValue> items)
{
    auto made = CommandValue::makeList();

    for (const auto& item : items)
        made.add (item);

    return made;
}

inline CommandValue json (std::string_view text)
{
    const auto read = phazite::readJson (text);
    INFO (read.error);
    REQUIRE (read.value.has_value());
    return *read.value;
}

inline phazite::Song& songOf (TestSong& s)
{
    auto* song = phazite::findSong (s.context);
    REQUIRE (song != nullptr);
    return *song;
}

inline const CommandValue& field (const CommandValue& value, const char* name)
{
    const auto* found = value.find (name);
    INFO (name);
    REQUIRE (found != nullptr);
    return *found;
}

// The item of a list whose member (named so) holds a value.
inline const CommandValue& itemWith (const CommandValue& list, const char* name, const CommandValue& value)
{
    for (int i = 0; i < list.size(); ++i)
        if (const auto* member = list[i].find (name); member != nullptr && *member == value)
            return list[i];

    INFO (phazite::writeJson (list));
    INFO (name);
    FAIL ("no such item");
    return list;
}

inline CommandValue run (TestSong& s, const char* id, const CommandValue& arguments = CommandValue::makeRecord())
{
    const auto result = s.commands.invokeNow (id, arguments);
    INFO (id);
    INFO (result.error);
    REQUIRE (result.ok);
    return result.value;
}

inline int countSteps (TestSong& s)
{
    return phazite::getHistorySteps (songOf (s)).done.size();
}

// A change through its command, checked as UndoCheck checks a change: one undo step, named after the command.
inline CommandValue change (TestSong& s, UndoCheck& undo, const char* id, const CommandValue& arguments)
{
    const auto before = countSteps (s);
    CommandResult result;
    undo.check (id, [&] { result = s.commands.invokeNow (id, arguments); });
    INFO (id);
    INFO (result.error);
    REQUIRE (result.ok);
    const auto steps = phazite::getHistorySteps (songOf (s));
    CHECK (steps.done.size() == before + 1);
    CHECK (steps.done[steps.done.size() - 1] == s.commands.find (id)->name);
    return result.value;
}

// A refusal: why, with the song whole and its history as they were.
inline juce::String refusal (TestSong& s, const char* id, const CommandValue& arguments)
{
    const auto before = phazite::test::writeSong (songOf (s), phazite::test::SongPart::whole);
    const auto steps = countSteps (s);
    const auto result = s.commands.invokeNow (id, arguments);
    INFO (id);
    CHECK_FALSE (result.ok);
    CHECK (result.value.isNone());
    CHECK (result.error.isNotEmpty());
    CHECK (countSteps (s) == steps);
    CHECK (phazite::test::writeSong (songOf (s), phazite::test::SongPart::whole) == before);
    return result.error;
}

inline phazite::BeatRange beats (double start, double length)
{
    return { phazite::BeatPosition::fromBeats (start), phazite::BeatDuration::fromBeats (length) };
}

// Runs a command that waits for the plug-ins' states, as the app does, and gives its result once it is in.
inline CommandResult runAndWait (TestSong& s, const char* id, const CommandValue& arguments)
{
    std::optional<CommandResult> result;
    s.commands.invoke (id, arguments, [&result] (CommandResult given) { result = std::move (given); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return result.has_value(); }));
    return *result;
}
} // namespace phazite::test::script
