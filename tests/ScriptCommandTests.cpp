// SPDX-License-Identifier: AGPL-3.0-or-later
// The commands that take arguments and give back results (src/model/commands/CommandRegistry.h: invoke() with arguments)
// and the script's reads and changes (src/model/scripting/): what each read gives, field by field; what each change does,
// in one undo step named after it, which Undo takes back exactly; and what each refuses, leaving the song and its history
// as they were.
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/delay/Delay.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/chords/ChordValues.h"
#include "model/chords/internal/Chords.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/CommandValue.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/NoteValues.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/internal/ScriptValues.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-scripting.h>

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
namespace commandWords = ::phazite::text::model::commands;
namespace scriptWords = ::phazite::text::model::scripting;
using phazite::CommandResult;
using phazite::CommandValue;
using phazite::test::TestSong;
using phazite::test::UndoCheck;

template <typename Kind>
CommandValue idOf (phazite::ItemID<Kind> id)
{
    return CommandValue ((std::int64_t) id.getRaw());
}

template <typename ID>
ID idFrom (const CommandValue& value)
{
    REQUIRE (value.asInteger().has_value());
    return ID::fromRaw ((std::uint64_t) *value.asInteger());
}

CommandValue record (std::initializer_list<std::pair<const char*, CommandValue>> members)
{
    auto made = CommandValue::makeRecord();

    for (const auto& [name, value] : members)
        made.set (name, value);

    return made;
}

CommandValue listOf (std::initializer_list<CommandValue> items)
{
    auto made = CommandValue::makeList();

    for (const auto& item : items)
        made.add (item);

    return made;
}

CommandValue json (std::string_view text)
{
    const auto read = phazite::readJson (text);
    INFO (read.error);
    REQUIRE (read.value.has_value());
    return *read.value;
}

phazite::Song& songOf (TestSong& s)
{
    auto* song = phazite::findSong (s.context);
    REQUIRE (song != nullptr);
    return *song;
}

const CommandValue& field (const CommandValue& value, const char* name)
{
    const auto* found = value.find (name);
    INFO (name);
    REQUIRE (found != nullptr);
    return *found;
}

// The item of a list whose member (named so) holds a value.
const CommandValue& itemWith (const CommandValue& list, const char* name, const CommandValue& value)
{
    for (int i = 0; i < list.size(); ++i)
        if (const auto* member = list[i].find (name); member != nullptr && *member == value)
            return list[i];

    INFO (phazite::writeJson (list));
    INFO (name);
    FAIL ("no such item");
    return list;
}

CommandValue run (TestSong& s, const char* id, const CommandValue& arguments = CommandValue::makeRecord())
{
    const auto result = s.commands.invokeNow (id, arguments);
    INFO (id);
    INFO (result.error);
    REQUIRE (result.ok);
    return result.value;
}

int countSteps (TestSong& s)
{
    return phazite::getHistorySteps (songOf (s)).done.size();
}

// A change through its command, checked as UndoCheck checks a change: one undo step, named after the command.
CommandValue change (TestSong& s, UndoCheck& undo, const char* id, const CommandValue& arguments)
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
juce::String refusal (TestSong& s, const char* id, const CommandValue& arguments)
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

phazite::BeatRange beats (double start, double length)
{
    return { phazite::BeatPosition::fromBeats (start), phazite::BeatDuration::fromBeats (length) };
}
} // namespace

TEST_CASE ("The script's reads give the song, its tracks, devices, clips, notes, sections and chords, field by field")
{
    TestSong s;
    auto& song = songOf (s);
    s.setTempo (128.0);
    const auto lead = s.addTrack ("Lead");
    const auto synth = s.setInstrument (lead, phazite::devices::Synth::typeID);
    const auto delay = s.addEffect (lead, phazite::devices::Delay::typeID);
    s.setVolume (lead, -6.0f);
    s.setPan (lead, 0.5f);
    const auto clip = s.addMidiClip (lead, 4.0, 8.0);
    s.addNote (clip, 60, 5.0, 1.0, 90);
    s.addNote (clip, 64, 6.5, 0.5);

    {
        const phazite::UndoStep step (song, "Chords");
        phazite::putLaneChord (song, beats (0.0, 4.0), phazite::Numeral {});
    }

    const auto steps = countSteps (s);

    SUBCASE ("song.describe")
    {
        const auto described = run (s, "song.describe");
        CHECK (field (described, "tempo") == CommandValue (128.0));
        CHECK (field (described, "tempoChanges") == CommandValue (0));
        CHECK (field (field (described, "timeSignature"), "beats") == CommandValue (4));
        CHECK (field (field (described, "timeSignature"), "noteValue") == CommandValue (4));
        CHECK (field (described, "end") == CommandValue (phazite::getSongEnd (song).inBeats()));
        CHECK (field (described, "tracks") == CommandValue ((int) phazite::getTrackIDs (song).size()));
        CHECK (field (described, "keys").isList());
        CHECK (field (described, "playing") == CommandValue (false));
        CHECK (field (described, "playhead").asNumber().has_value());
    }

    SUBCASE ("track.list, the master last")
    {
        const auto tracks = field (run (s, "track.list"), "tracks");
        REQUIRE (tracks.size() == (int) phazite::getTrackIDs (song).size() + 1);
        CHECK (field (tracks[tracks.size() - 1], "kind") == CommandValue ("master"));
        CHECK (field (tracks[tracks.size() - 1], "track") == idOf (phazite::getMasterID (song)));

        const auto& track = itemWith (tracks, "track", idOf (lead));
        CHECK (field (track, "name") == CommandValue ("Lead"));
        CHECK (field (track, "kind") == CommandValue ("track"));
        CHECK (field (track, "folder").isNone());
        CHECK (field (track, "muted") == CommandValue (false));
        CHECK (field (track, "soloed") == CommandValue (false));
        CHECK (field (track, "volume") == CommandValue (-6.0));
        CHECK (field (track, "pan") == CommandValue (0.5));
        CHECK (field (field (track, "instrument"), "device") == idOf (synth));
        CHECK (field (field (track, "instrument"), "name") == CommandValue (phazite::getDeviceName (song, synth)));
        CHECK (field (track, "clips") == CommandValue (1));
    }

    SUBCASE ("device.list and device.getParameters")
    {
        const auto devices = field (run (s, "device.list", record ({ { "track", idOf (lead) } })), "devices");
        const auto& instrument = itemWith (devices, "device", idOf (synth));
        CHECK (field (instrument, "type") == CommandValue (phazite::devices::Synth::typeID));
        CHECK (field (instrument, "kind") == CommandValue ("instrument"));
        CHECK (field (instrument, "name") == CommandValue (phazite::getDeviceName (song, synth)));
        CHECK (field (instrument, "on") == CommandValue (true));
        const auto& effect = itemWith (devices, "device", idOf (delay));
        CHECK (field (effect, "type") == CommandValue (phazite::devices::Delay::typeID));
        CHECK (field (effect, "kind") == CommandValue ("effect"));

        const auto parameters = run (s, "device.getParameters", record ({ { "device", idOf (delay) } }));
        CHECK (field (parameters, "device") == idOf (delay));
        CHECK (field (parameters, "more") == CommandValue (false));
        const auto& feedback = itemWith (field (parameters, "parameters"), "parameter", CommandValue ("feedback"));
        CHECK (field (feedback, "name").asText().value_or (juce::String()).isNotEmpty());
        CHECK (field (feedback, "value") == CommandValue (0.35));
        CHECK (field (feedback, "default") == CommandValue (0.35));
        CHECK (field (feedback, "minimum") == CommandValue (0.0));
        CHECK (field (feedback, "maximum") == CommandValue (1.1));
        CHECK (field (feedback, "text").asText().value_or (juce::String()).isNotEmpty());
        const auto& character = itemWith (field (parameters, "parameters"), "parameter", CommandValue ("character"));
        CHECK (field (character, "choices").size() > 1);
    }

    SUBCASE ("clip.list and note.list, notes from their clip's start")
    {
        const auto clips = field (run (s, "clip.list", record ({ { "track", idOf (lead) } })), "clips");
        REQUIRE (clips.size() == 1);
        CHECK (field (clips[0], "clip") == idOf (clip));
        CHECK (field (clips[0], "track") == idOf (lead));
        CHECK (field (clips[0], "kind") == CommandValue ("midi"));
        CHECK (field (clips[0], "start") == CommandValue (4.0));
        CHECK (field (clips[0], "length") == CommandValue (8.0));
        CHECK (field (clips[0], "muted") == CommandValue (false));
        CHECK (field (run (s, "clip.list"), "clips").size() == 1); // every track's

        const auto notes = run (s, "note.list", record ({ { "clip", idOf (clip) } }));
        CHECK (field (notes, "start") == CommandValue (4.0));
        CHECK (field (notes, "length") == CommandValue (8.0));
        const auto& list = field (notes, "notes");
        REQUIRE (list.size() == 2);
        CHECK (list[0] == record ({ { "pitch", 60 }, { "start", 1.0 }, { "length", 1.0 }, { "velocity", 90 } }));
        CHECK (list[1] == record ({ { "pitch", 64 }, { "start", 2.5 }, { "length", 0.5 }, { "velocity", 100 } }));
    }

    SUBCASE ("chord.list")
    {
        const auto chords = field (run (s, "chord.list"), "chords");
        REQUIRE (chords.size() == 1);
        const auto key = phazite::getLaneKeyAt (song, phazite::BeatPosition());
        CHECK (field (chords[0], "start") == CommandValue (0.0));
        CHECK (field (chords[0], "length") == CommandValue (4.0));
        CHECK (field (chords[0], "chord") == CommandValue (phazite::getChordNameIn (phazite::Numeral {}, key)));
        CHECK (field (chords[0], "numeral") == CommandValue (phazite::describeNumeral (phazite::Numeral {})));
        CHECK (field (chords[0], "key") == CommandValue (phazite::describeKey (key)));
    }

    SUBCASE ("selection.get")
    {
        s.select (clip);
        const auto selected = run (s, "selection.get");
        CHECK (field (selected, "clips") == listOf ({ idOf (clip) }));
        CHECK (field (selected, "tracks").size() == 0);
        CHECK (field (selected, "devices").size() == 0);
        CHECK (field (selected, "sections").size() == 0);
    }

    SUBCASE ("device.listTypes, of a kind or all")
    {
        const auto all = field (run (s, "device.listTypes"), "types");
        const auto& delayType = itemWith (all, "type", CommandValue (phazite::devices::Delay::typeID));
        CHECK (field (delayType, "kind") == CommandValue ("effect"));
        CHECK (field (delayType, "plugin") == CommandValue (false));
        CHECK (field (delayType, "name").asText().value_or (juce::String()).isNotEmpty());

        const auto instruments = field (run (s, "device.listTypes", record ({ { "kind", "instrument" } })), "types");
        CHECK (field (itemWith (instruments, "type", CommandValue (phazite::devices::Synth::typeID)), "kind")
               == CommandValue ("instrument"));

        for (int i = 0; i < instruments.size(); ++i)
            CHECK (field (instruments[i], "kind") == CommandValue ("instrument"));
    }

    SUBCASE ("An ID that names nothing is refused by name")
    {
        CHECK (refusal (s, "device.list", record ({ { "track", 999999 } }))
               == juce::String (scriptWords::errors::noTrack ((std::int64_t) 999999)));
        CHECK (refusal (s, "device.getParameters", record ({ { "device", 999999 } }))
               == juce::String (scriptWords::errors::noDevice ((std::int64_t) 999999)));
        CHECK (refusal (s, "note.list", record ({ { "clip", 999999 } }))
               == juce::String (scriptWords::errors::noClip ((std::int64_t) 999999)));
        CHECK (refusal (s, "clip.list", record ({ { "track", 999999 } }))
               == juce::String (scriptWords::errors::noTrack ((std::int64_t) 999999)));
    }

    // Reads make no undo step.
    CHECK (countSteps (s) == steps);
}

TEST_CASE ("The script's changes each make one undo step named after their command, which Undo takes back exactly")
{
    TestSong s;
    auto& song = songOf (s);
    UndoCheck undo (s.context);

    // track.insert: a track after another, named; a folder; a return.
    const auto bass = idFrom<phazite::TrackID> (
        field (change (s, undo, "track.insert", record ({ { "name", "Bass" }, { "after", idOf (s.firstTrack) } })), "track"));
    CHECK (phazite::getTrackName (song, bass) == "Bass");
    REQUIRE (phazite::getTrackIDs (song).size() >= 2);
    CHECK (phazite::getTrackIDs (song)[1] == bass);

    const auto folder = idFrom<phazite::TrackID> (field (change (s, undo, "track.insert", record ({ { "kind", "folder" } })), "track"));
    CHECK (phazite::getTrackKind (song, folder) == phazite::TrackValue::Kind::folder);

    const auto returnTrack =
        idFrom<phazite::TrackID> (field (change (s, undo, "track.insert", record ({ { "kind", "return" }, { "name", "Verb" } })), "track"));
    CHECK (phazite::getTrackKind (song, returnTrack) == phazite::TrackValue::Kind::returnTrack);
    CHECK (phazite::getTrackName (song, returnTrack) == "Verb");

    // track.rename
    CHECK (change (s, undo, "track.rename", record ({ { "track", idOf (bass) }, { "name", "Sub" } }))
           == record ({ { "track", idOf (bass) }, { "name", "Sub" } }));
    CHECK (phazite::getTrackName (song, bass) == "Sub");

    // track.setVolume: either or both.
    const auto mixed = change (s, undo, "track.setVolume", record ({ { "track", idOf (bass) }, { "volume", -12 }, { "pan", -0.25 } }));
    CHECK (mixed == record ({ { "track", idOf (bass) }, { "volume", -12.0 }, { "pan", -0.25 } }));
    CHECK (phazite::getChannelVolume (song, bass) == doctest::Approx (-12.0f));
    change (s, undo, "track.setVolume", record ({ { "track", idOf (bass) }, { "pan", 0.0 } }));
    CHECK (phazite::getChannelVolume (song, bass) == doctest::Approx (-12.0f));
    CHECK (phazite::getChannelPan (song, bass) == doctest::Approx (0.0f));

    // device.insert, then device.setParameter by value and by text.
    const auto inserted =
        change (s, undo, "device.insert", record ({ { "track", idOf (bass) }, { "type", phazite::devices::Delay::typeID } }));
    const auto delay = idFrom<phazite::DeviceID> (field (inserted, "device"));
    CHECK (field (inserted, "track") == idOf (bass));
    itemWith (field (run (s, "device.list", record ({ { "track", idOf (bass) } })), "devices"), "device", idOf (delay));

    const auto set =
        change (s, undo, "device.setParameter", record ({ { "device", idOf (delay) }, { "parameter", "feedback" }, { "value", 0.5 } }));
    CHECK (field (set, "value") == CommandValue (0.5));
    CHECK (field (set, "text").asText().value_or (juce::String()).isNotEmpty());

    // A choice by its name, as its control shows it.
    const auto parameters = field (run (s, "device.getParameters", record ({ { "device", idOf (delay) } })), "parameters");
    const auto choices = field (itemWith (parameters, "parameter", CommandValue ("character")), "choices");
    REQUIRE (choices.size() > 1);
    const auto typed = change (s, undo, "device.setParameter",
                               record ({ { "device", idOf (delay) }, { "parameter", "character" }, { "text", choices[1] } }));
    CHECK (field (typed, "value") == CommandValue (1.0));
    CHECK (field (typed, "text") == choices[1]);

    // note.write: into a new clip on a track, in whole bars from the beat given; then into that clip, replacing its notes.
    const auto written = change (s, undo, "note.write",
                                 json (R"({"track": )" + std::to_string (bass.getRaw())
                                       + R"(, "start": 8, "notes": [{"pitch": 48, "start": 0, "length": 1, "velocity": 80},
                                                                {"pitch": 50, "start": 4.5, "length": 0.5}]})"));
    const auto clip = idFrom<phazite::ClipID> (field (written, "clip"));
    CHECK (field (written, "notes") == CommandValue (2));
    const auto clips = field (run (s, "clip.list", record ({ { "track", idOf (bass) } })), "clips");
    REQUIRE (clips.size() == 1);
    CHECK (field (clips[0], "start") == CommandValue (8.0));
    CHECK (field (clips[0], "length") == CommandValue (8.0)); // two bars of 4/4 hold a note that ends at 5
    auto notes = field (run (s, "note.list", record ({ { "clip", idOf (clip) } })), "notes");
    REQUIRE (notes.size() == 2);
    CHECK (notes[1] == record ({ { "pitch", 50 }, { "start", 4.5 }, { "length", 0.5 }, { "velocity", 100 } }));

    change (s, undo, "note.write",
            json (R"({"clip": )" + std::to_string (clip.getRaw())
                  + R"(, "replace": true, "notes": [{"pitch": 55, "start": 2, "length": 2}]})"));
    notes = field (run (s, "note.list", record ({ { "clip", idOf (clip) } })), "notes");
    REQUIRE (notes.size() == 1);
    CHECK (notes[0] == record ({ { "pitch", 55 }, { "start", 2.0 }, { "length", 2.0 }, { "velocity", 100 } }));

    // transport.setTempo
    CHECK (change (s, undo, "transport.setTempo", record ({ { "bpm", 90 } })) == record ({ { "bpm", 90.0 } }));
    CHECK (phazite::getTempo (song) == doctest::Approx (90.0));

    // key.set: the song's key from a beat, and some tracks' keys.
    const auto minor = phazite::getSavedScaleName (phazite::Scale::minor);
    const auto key = change (s, undo, "key.set", record ({ { "root", "Eb" }, { "scale", minor } }));
    CHECK (field (key, "root") == CommandValue ("Eb"));
    CHECK (field (key, "scale") == CommandValue (minor));
    CHECK (phazite::getLaneKeyAt (song, phazite::BeatPosition()).root == 3);
    CHECK (phazite::getLaneKeyAt (song, phazite::BeatPosition()).scale == phazite::Scale::minor);

    change (
        s, undo, "key.set",
        record (
            { { "root", "A" }, { "scale", phazite::getSavedScaleName (phazite::Scale::major) }, { "tracks", listOf ({ idOf (bass) }) } }));
    const auto bassListed = itemWith (field (run (s, "track.list"), "tracks"), "track", idOf (bass));
    CHECK (field (bassListed, "key") == CommandValue (phazite::describeKey (phazite::Key { 9, phazite::Scale::major })));

    // section.insert
    const auto verse = idFrom<phazite::SectionID> (
        field (change (s, undo, "section.insert", record ({ { "name", "Verse" }, { "start", 0 }, { "length", 16 }, { "role", "verse" } })),
               "section"));
    const auto sections = phazite::getSections (song);
    REQUIRE (sections.size() == 1);
    CHECK (sections[0].id == verse);
    CHECK (sections[0].name == "Verse");
    CHECK (sections[0].role == "verse");
    CHECK (sections[0].range == beats (0.0, 16.0));
    const auto listed = field (run (s, "section.list"), "sections");
    REQUIRE (listed.size() == 1);
    CHECK (listed[0]
           == record ({ { "section", idOf (verse) }, { "name", "Verse" }, { "role", "verse" }, { "start", 0.0 }, { "length", 16.0 } }));

    undo.walkBackAndForth();
}

TEST_CASE ("Mute and the selection change with no undo step, as by hand")
{
    TestSong s;
    auto& song = songOf (s);
    const auto lead = s.addTrack ("Lead");
    const auto delay = s.addEffect (lead, phazite::devices::Delay::typeID);
    const auto clip = s.addMidiClip (lead, 0.0, 4.0);
    const auto steps = countSteps (s);

    CHECK (run (s, "track.setMute", record ({ { "tracks", listOf ({ idOf (lead), idOf (s.firstTrack) }) }, { "muted", true } }))
           == record ({ { "tracks", listOf ({ idOf (lead), idOf (s.firstTrack) }) }, { "muted", true } }));
    CHECK (phazite::isTrackMuted (song, lead, false));
    CHECK (phazite::isTrackMuted (song, s.firstTrack, false));
    run (s, "track.setMute", record ({ { "tracks", listOf ({ idOf (lead) }) }, { "muted", false } }));
    CHECK_FALSE (phazite::isTrackMuted (song, lead, false));

    run (s, "section.insert", record ({ { "name", "Intro" }, { "start", 0 }, { "length", 4 } }));
    const auto section = phazite::getSections (song).at (0).id;
    const auto stepsWithSection = countSteps (s);
    CHECK (stepsWithSection == steps + 1);

    const auto selected = run (s, "selection.set",
                               record ({ { "tracks", listOf ({ idOf (lead) }) },
                                         { "clips", listOf ({ idOf (clip) }) },
                                         { "sections", listOf ({ idOf (section) }) } }));
    const auto& selection = phazite::getSelection (s.context);
    CHECK (selection.getTracks() == std::vector { lead });
    CHECK (selection.getClips() == std::vector { clip });
    CHECK (selection.isSelected (section));
    CHECK (field (selected, "tracks") == listOf ({ idOf (lead) }));
    CHECK (field (selected, "sections") == listOf ({ idOf (section) }));

    // Devices are selected alone: with anything else the selection is refused and stays as it was.
    CHECK (refusal (s, "selection.set", record ({ { "devices", listOf ({ idOf (delay) }) }, { "tracks", listOf ({ idOf (lead) }) } }))
           == juce::String (scriptWords::errors::devicesAlone));
    CHECK (refusal (s, "selection.set", record ({ { "clips", listOf ({ 999999 }) } }))
           == juce::String (scriptWords::errors::noClip ((std::int64_t) 999999)));
    CHECK (selection.getClips() == std::vector { clip });

    run (s, "selection.set", record ({ { "devices", listOf ({ idOf (delay) }) } }));
    CHECK (selection.getDevices() == std::vector { delay });
    CHECK (selection.getClips().empty());
    CHECK (selection.getTracks().empty());

    run (s, "selection.set");
    CHECK (selection.getDevices().empty());
    CHECK (countSteps (s) == stepsWithSection);
}

TEST_CASE ("The script's changes refuse what they can't do, leaving the song and its history as they were")
{
    TestSong s;
    auto& song = songOf (s);
    const auto lead = s.addTrack ("Lead");
    const auto delay = s.addEffect (lead, phazite::devices::Delay::typeID);
    const auto clip = s.addMidiClip (lead, 0.0, 4.0);
    const auto master = idOf (phazite::getMasterID (song));
    const auto unknown = (std::int64_t) 999999;
    run (s, "section.insert", record ({ { "name", "Intro" }, { "start", 0 }, { "length", 8 } }));

    CHECK (refusal (s, "track.rename", record ({ { "track", unknown }, { "name", "X" } }))
           == juce::String (scriptWords::errors::noTrack (unknown)));
    CHECK (refusal (s, "track.insert", record ({ { "after", unknown } })) == juce::String (scriptWords::errors::noTrack (unknown)));
    CHECK (refusal (s, "track.setMute", record ({ { "tracks", listOf ({ master }) }, { "muted", true } }))
           == juce::String (scriptWords::errors::masterNotMuted));
    CHECK (refusal (s, "track.setMute", record ({ { "tracks", listOf ({ idOf (lead), unknown }) }, { "muted", true } }))
           == juce::String (scriptWords::errors::noTrack (unknown)));
    CHECK (refusal (s, "track.setVolume", record ({ { "track", idOf (lead) } })) == juce::String (scriptWords::errors::volumeOrPan));
    CHECK (refusal (s, "device.insert", record ({ { "track", idOf (lead) }, { "type", "noSuchDevice" } }))
           == juce::String (scriptWords::errors::noDeviceType (juce::String ("noSuchDevice"), s.commands.find ("device.listTypes")->name)));

    const auto parameterOf = [&] (std::initializer_list<std::pair<const char*, CommandValue>> more)
    {
        auto arguments = record ({ { "device", idOf (delay) }, { "parameter", "feedback" } });

        for (const auto& [name, value] : more)
            arguments.set (name, value);

        return arguments;
    };

    CHECK (refusal (s, "device.setParameter", parameterOf ({})) == juce::String (scriptWords::errors::valueOrText));
    CHECK (refusal (s, "device.setParameter", parameterOf ({ { "value", 0.5 }, { "text", "50" } }))
           == juce::String (scriptWords::errors::valueOrText));
    CHECK (refusal (s, "device.setParameter", parameterOf ({ { "value", 5 } })).contains ("1.1"));
    CHECK (refusal (s, "device.setParameter", record ({ { "device", idOf (delay) }, { "parameter", "nothing" }, { "value", 0 } }))
               .isNotEmpty());

    // note.write
    const auto note = json (R"([{"pitch": 60, "start": 0, "length": 1}])");
    CHECK (refusal (s, "note.write", record ({ { "notes", note } })) == juce::String (scriptWords::errors::clipOrTrack));
    CHECK (refusal (s, "note.write", record ({ { "notes", note }, { "clip", idOf (clip) }, { "track", idOf (lead) } }))
           == juce::String (scriptWords::errors::clipOrTrack));
    CHECK (refusal (s, "note.write",
                    record ({ { "notes", json (R"([{"pitch": 60, "start": 0, "length": 1}, {"pitch": 60, "start": 0, "length": 0}])") },
                              { "clip", idOf (clip) } }))
           == juce::String (scriptWords::errors::notPositive (juce::String ("notes[1].length"))));
    CHECK (refusal (s, "note.write", record ({ { "notes", note }, { "track", idOf (lead) }, { "start", 2 } }))
               .isNotEmpty()); // over the clip there
    CHECK (refusal (s, "note.write", record ({ { "notes", note }, { "track", master } })).isNotEmpty());
    CHECK (
        refusal (s, "note.write", record ({ { "notes", json (R"([{"pitch": 200, "start": 0, "length": 1}])") }, { "clip", idOf (clip) } }))
        == juce::String (commandWords::arguments::aboveGreatest (juce::String ("notes[0].pitch"), juce::String ("127"))));
    CHECK (refusal (s, "note.write", record ({ { "notes", note }, { "clip", unknown } }))
           == juce::String (scriptWords::errors::noClip (unknown)));

    // The tempo, the key and sections.
    CHECK (refusal (s, "transport.setTempo", record ({ { "bpm", 10 } })).isNotEmpty());
    CHECK (
        refusal (s, "key.set", record ({ { "root", "H" }, { "scale", phazite::getSavedScaleName (phazite::Scale::major) } })).isNotEmpty());
    CHECK (refusal (s, "section.insert", record ({ { "name", "Verse" }, { "start", 4 }, { "length", 8 } })).contains ("Intro"));
    CHECK (refusal (s, "section.insert", record ({ { "name", "Verse" }, { "start", 8 }, { "length", 0 } }))
           == juce::String (scriptWords::errors::notPositive (juce::String ("length"))));
    CHECK (
        refusal (s, "section.insert", record ({ { "name", "Verse" }, { "start", 8 }, { "length", 8 }, { "role", "nope" } })).isNotEmpty());

    // Arguments that aren't the command's, or of the wrong kind.
    CHECK (refusal (s, "track.rename", record ({ { "track", idOf (lead) }, { "name", "X" }, { "colour", "red" } })).isNotEmpty());
    CHECK (refusal (s, "track.rename", record ({ { "track", "one" }, { "name", "X" } })).isNotEmpty());
    CHECK (refusal (s, "track.rename", CommandValue (3)) == juce::String (commandWords::arguments::notRecord));
}

TEST_CASE ("Deleting tracks waits for the plug-ins' states, as by hand, and gives its result once they are in")
{
    TestSong s;
    auto& song = songOf (s);
    const auto lead = s.addTrack ("Lead");
    const auto bass = s.addTrack ("Bass");
    UndoCheck undo (s.context);

    // A result at once can't wait.
    const auto now = s.commands.invokeNow ("track.delete", record ({ { "tracks", listOf ({ idOf (lead) }) } }));
    CHECK_FALSE (now.ok);
    CHECK (now.error == juce::String (commandWords::invoke::wouldWait (s.commands.find ("track.delete")->name)));

    std::optional<CommandResult> result;
    undo.check ("track.delete",
                [&]
                {
                    s.commands.invoke ("track.delete", record ({ { "tracks", listOf ({ idOf (lead), idOf (bass) }) } }),
                                       [&result] (CommandResult given)
                                       {
                                           CHECK_FALSE (result.has_value()); // once
                                           result = std::move (given);
                                       });
                    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return result.has_value(); }));
                });

    REQUIRE (result.has_value());
    INFO (result->error);
    CHECK (result->ok);
    CHECK (field (result->value, "tracks") == listOf ({ idOf (lead), idOf (bass) }));
    CHECK_FALSE (phazite::findTrack (song, lead).has_value());
    const auto steps = phazite::getHistorySteps (song).done;
    CHECK (steps[steps.size() - 1] == s.commands.find ("track.delete")->name);

    // The master isn't deleted; nor is anything else asked with it.
    result.reset();
    s.commands.invoke ("track.delete", record ({ { "tracks", listOf ({ idOf (s.firstTrack), idOf (phazite::getMasterID (song)) }) } }),
                       [&result] (CommandResult given) { result = std::move (given); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return result.has_value(); }));
    CHECK (result->error == juce::String (scriptWords::errors::masterNotDeleted));
    CHECK (phazite::getTrackIDs (song) == std::vector { s.firstTrack });
}

TEST_CASE ("A command with arguments, waiting for the plug-ins' states, refuses others that change the song, and is told if it won't run")
{
    TestSong s;
    const auto lead = s.addTrack ("Lead");
    std::function<void (bool)> held;
    s.commands.setPluginStatesGate ([&held] (std::function<void (bool)> run) { held = std::move (run); });

    std::optional<CommandResult> result;
    int told = 0;
    s.commands.invoke ("track.delete", record ({ { "tracks", listOf ({ idOf (lead) }) } }),
                       [&] (CommandResult given)
                       {
                           ++told;
                           result = std::move (given);
                       });
    REQUIRE (held != nullptr);
    CHECK (s.commands.isWaitingForPluginStates());
    CHECK_FALSE (result.has_value());

    // Meanwhile a change is refused, as busy; a read, and mute, which is no undo step, run.
    const auto busy = s.commands.invokeNow ("track.rename", record ({ { "track", idOf (lead) }, { "name", "X" } }));
    CHECK (busy.error == juce::String (commandWords::invoke::busy (s.commands.find ("track.rename")->name)));
    CHECK (busy.busy);
    CHECK (s.commands.invokeNow ("track.list", CommandValue()).ok);
    CHECK (s.commands.invokeNow ("track.setMute", record ({ { "tracks", listOf ({ idOf (lead) }) }, { "muted", true } })).ok);

    // Another project opened meanwhile: it doesn't run, and says so.
    std::exchange (held, nullptr) (false);
    REQUIRE (told == 1);
    CHECK_FALSE (result->ok);
    CHECK (result->error == juce::String (commandWords::invoke::cancelled (s.commands.find ("track.delete")->name)));
    CHECK (phazite::findTrack (songOf (s), lead).has_value());
    CHECK_FALSE (s.commands.isWaitingForPluginStates());

    // Arguments are checked before any wait.
    result.reset();
    s.commands.invoke ("track.delete", record ({ { "tracks", "all" } }), [&] (CommandResult given) { result = std::move (given); });
    CHECK (held == nullptr);
    REQUIRE (result.has_value());
    CHECK_FALSE (result->ok);
}

TEST_CASE ("Arguments are checked against a command's parameters, a failure naming the argument's path")
{
    using Kind = CommandValue::Kind;
    phazite::Command command;
    command.id = "test.write";
    command.name = "Write";
    command.category = "Test";
    command.performWith = [] (const CommandValue&) { return CommandResult::success(); };
    command.parameters = {
        { .name = "notes",
          .kind = Kind::list,
          .required = true,
          .parts = { { .name = "note",
                       .kind = Kind::record,
                       .parts = { { .name = "pitch", .kind = Kind::integer, .required = true, .minimum = 0.0, .maximum = 127.0 },
                                  { .name = "start", .kind = Kind::number, .minimum = 0.0 } } } } },
        { .name = "mode", .kind = Kind::text, .choices = { "add", "replace" } },
        { .name = "loud", .kind = Kind::boolean },
    };

    const auto check = [&command] (std::string_view arguments)
    { return phazite::CommandRegistry::checkArguments (command, json (arguments)); };
    const auto refusedAs = [&check] (std::string_view arguments)
    {
        const auto result = check (arguments);
        INFO (arguments);
        CHECK_FALSE (result.ok);
        return result.error;
    };

    CHECK (check (R"({"notes": [{"pitch": 60}, {"pitch": 2.0, "start": 1}], "mode": "add", "loud": null})").ok);
    CHECK (check (R"({"notes": [{"pitch": 60, "start": 3}]})").ok); // a whole number is a number

    CHECK (refusedAs ("[]") == juce::String (commandWords::arguments::notRecord));
    CHECK (refusedAs ("{}") == juce::String (commandWords::arguments::missing (juce::String ("notes"))));
    CHECK (refusedAs (R"({"notes": [{"start": 1}]})") == juce::String (commandWords::arguments::missing (juce::String ("notes[0].pitch"))));
    CHECK (refusedAs (R"({"notes": [{"pitch": 60}, {"pitch": 60.5}]})")
           == juce::String (commandWords::arguments::wrongKind (juce::String ("notes[1].pitch"), commandWords::kinds::integer)));
    CHECK (refusedAs (R"({"notes": [{"pitch": -1}]})")
           == juce::String (commandWords::arguments::belowLeast (juce::String ("notes[0].pitch"), juce::String ("0"))));
    CHECK (refusedAs (R"({"notes": [{"pitch": 128}]})")
           == juce::String (commandWords::arguments::aboveGreatest (juce::String ("notes[0].pitch"), juce::String ("127"))));
    CHECK (refusedAs (R"({"notes": [3]})")
           == juce::String (commandWords::arguments::wrongKind (juce::String ("notes[0]"), commandWords::kinds::record)));
    CHECK (refusedAs (R"({"notes": {}})")
           == juce::String (commandWords::arguments::wrongKind (juce::String ("notes"), commandWords::kinds::list)));
    CHECK (refusedAs (R"({"notes": [{"pitch": 1, "velocity": 3}]})").contains ("notes[0].velocity"));
    CHECK (refusedAs (R"({"notes": [], "mode": "Add"})").contains ("replace")); // exact, and naming the choices
    CHECK (refusedAs (R"({"notes": [], "loud": 1})")
           == juce::String (commandWords::arguments::wrongKind (juce::String ("loud"), commandWords::kinds::boolean)));
    CHECK (refusedAs (R"({"notes": [], "colour": "red"})").contains ("colour"));

    phazite::Command none;
    none.id = "test.none";
    none.name = "None";
    none.performWith = command.performWith;
    CHECK (phazite::CommandRegistry::checkArguments (none, CommandValue()).ok);
    CHECK (phazite::CommandRegistry::checkArguments (none, json (R"({"x": 1})")).error
           == juce::String (commandWords::arguments::takesNone (juce::String ("x"))));
}

TEST_CASE ("A command run with arguments runs as invoke() runs it: told to listeners, refused when greyed out, its result given back")
{
    phazite::CommandRegistry registry;
    bool enabled = true;
    int performed = 0;

    phazite::Command plain;
    plain.id = "test.plain";
    plain.name = "Plain";
    plain.category = "Test";
    plain.perform = [&performed] { ++performed; };
    plain.isEnabled = [&enabled] { return enabled; };
    REQUIRE (registry.add (std::move (plain)));

    phazite::Command echo;
    echo.id = "test.echo";
    echo.name = "Echo";
    echo.category = "Test";
    echo.parameters = { { .name = "text", .kind = CommandValue::Kind::text, .required = true } };
    echo.performWith = [] (const CommandValue& arguments)
    {
        const auto text = arguments.find ("text")->asText().value_or (juce::String());
        return text == "fail" ? CommandResult::failure ("failed") : CommandResult::success (text + "!");
    };
    echo.readsOnly = true;
    REQUIRE (registry.add (std::move (echo)));

    struct Counter : phazite::CommandRegistry::Listener
    {
        juce::StringArray heard;
        void commandAdded (const phazite::Command&) override {}
        void commandInvoked (const phazite::Command& command) override { heard.add (command.id); }
    } counter;
    registry.addListener (&counter);

    // A command with a perform alone gives back nothing; one with a performWith alone isn't for people, nor run without arguments.
    const auto plainResult = registry.invokeNow ("test.plain");
    CHECK (plainResult.ok);
    CHECK (plainResult.value.isNone());
    CHECK (performed == 1);
    CHECK_FALSE (registry.invoke ("test.echo"));
    CHECK (phazite::CommandRegistry::isForPeople (*registry.find ("test.plain")));
    CHECK_FALSE (phazite::CommandRegistry::isForPeople (*registry.find ("test.echo")));
    CHECK (registry.search ("echo").isEmpty());
    CHECK_FALSE (registry.search ("plain").isEmpty());

    CHECK (registry.invokeNow ("test.echo", record ({ { "text", "hi" } })).value == CommandValue ("hi!"));
    CHECK (registry.invokeNow ("test.echo", record ({ { "text", "fail" } })).error == "failed");
    CHECK (registry.invokeNow ("test.echo", record ({})).error == juce::String (commandWords::arguments::missing (juce::String ("text"))));
    CHECK (counter.heard == juce::StringArray { "test.plain", "test.echo" }); // not where it refused

    enabled = false;
    CHECK (registry.invokeNow ("test.plain").error == juce::String (commandWords::invoke::notNow (juce::String ("Plain"))));
    CHECK (registry.invokeNow ("test.nothing").error == juce::String (commandWords::invoke::unknown (juce::String ("test.nothing"))));

    int told = 0;
    registry.invoke ("test.nothing", {}, [&told] (CommandResult) { ++told; });
    CHECK (told == 1);
    registry.removeListener (&counter);
}

TEST_CASE ("The script's commands are not for people's menus, keys and palette, and say how an assistant may use them")
{
    TestSong s;

    for (const auto* id : { "song.describe", "track.list", "track.insert", "note.write", "selection.set", "device.setParameter" })
    {
        const auto* command = s.commands.find (id);
        INFO (id);
        REQUIRE (command != nullptr);
        CHECK_FALSE (phazite::CommandRegistry::isForPeople (*command));
        CHECK (command->perform == nullptr);
        CHECK (command->assistant != phazite::AssistantTools::none);
    }

    for (const auto* query : { "track", "note", "tempo", "selection", "list", "write" })
        for (const auto* found : s.commands.search (query, 100))
            CHECK (phazite::CommandRegistry::isForPeople (*found));

    CHECK (s.commands.find ("track.list")->readsOnly);
    CHECK (s.commands.find ("track.list")->undoTarget == nullptr);
    CHECK (s.commands.find ("track.list")->assistant == phazite::AssistantTools::small);
    CHECK (s.commands.find ("selection.set")->assistant == phazite::AssistantTools::full);
    CHECK (s.commands.find ("track.setMute")->undoTarget == nullptr);
    CHECK (s.commands.find ("track.insert")->undoTarget != nullptr);
    CHECK (s.commands.find ("track.delete")->needsPluginStates);
    CHECK (s.commands.find ("edit.duplicate")->assistant == phazite::AssistantTools::full);
}

TEST_CASE ("Each section role is one the sections know, with its own colour")
{
    const auto& roles = phazite::getSectionRoles();
    REQUIRE (roles.size() > 4);
    CHECK (roles.contains ("verse"));
    CHECK (roles.contains ("chorus"));
    auto once = roles;
    once.removeDuplicates (false);
    CHECK (once.size() == roles.size());

    TestSong s;
    auto& song = songOf (s);
    double start = 0.0;

    for (const auto& role : roles)
    {
        INFO (role);
        run (s, "section.insert", record ({ { "name", role }, { "start", start }, { "length", 4 }, { "role", role } }));
        start += 4.0;
    }

    const auto sections = phazite::getSections (song);
    REQUIRE (sections.size() == (size_t) roles.size());

    for (const auto& section : sections)
        CHECK (section.colour == phazite::getRoleColour (section.role));
}

namespace
{
// Runs a command that waits for the plug-ins' states, as the app does, and gives its result once it is in.
CommandResult runAndWait (TestSong& s, const char* id, const CommandValue& arguments)
{
    std::optional<CommandResult> result;
    s.commands.invoke (id, arguments, [&result] (CommandResult given) { result = std::move (given); });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return result.has_value(); }));
    return *result;
}

juce::String longName()
{
    return juce::String::repeatedString ("a", 1001);
}
} // namespace

TEST_CASE ("Beats past the most a song holds are refused, however large, and nothing waits on them")
{
    TestSong s;
    auto& song = songOf (s);
    const auto lead = s.addTrack ("Lead");
    const auto clip = s.addMidiClip (lead, 0.0, 4.0);
    const auto notesOf = [] (double start, double length)
    { return listOf ({ record ({ { "pitch", 60 }, { "start", start }, { "length", length } }) }); };

    // Past the parameters' greatest: refused before anything runs.
    CHECK (
        refusal (s, "note.write", record ({ { "track", idOf (lead) }, { "notes", notesOf (0.0, 1.0e15) } })).contains ("notes[0].length"));
    CHECK (refusal (s, "note.write", record ({ { "track", idOf (lead) }, { "start", 1.0e17 }, { "notes", notesOf (0.0, 1.0) } }))
               .contains ("start"));
    CHECK (
        refusal (s, "note.write", record ({ { "clip", idOf (clip) }, { "notes", notesOf (1.0e300, 1.0) } })).contains ("notes[0].start"));
    CHECK (refusal (s, "section.insert", record ({ { "name", "Far" }, { "start", 1.0e300 }, { "length", 4 } })).contains ("start"));
    CHECK (refusal (s, "section.insert", record ({ { "name", "Long" }, { "start", 0 }, { "length", 1.0e300 } })).contains ("length"));
    CHECK (refusal (s, "key.set",
                    record ({ { "root", "C" }, { "scale", phazite::getSavedScaleName (phazite::Scale::major) }, { "start", 2.0e6 } }))
               .contains ("start"));

    // Within them, but ending past the song's most beats.
    const auto most = phazite::schema::maxBeats;
    CHECK (refusal (s, "note.write", record ({ { "clip", idOf (clip) }, { "notes", notesOf (most - 1.0, 2.0) } }))
           == juce::String (scriptWords::errors::pastSongEnd (juce::String ("notes[0]"), phazite::script::describeNumber (most))));
    CHECK (refusal (s, "note.write", record ({ { "track", idOf (lead) }, { "start", most - 1.0 }, { "notes", notesOf (0.0, 0.5) } }))
           == juce::String (scriptWords::errors::pastSongEnd (juce::String ("start"), phazite::script::describeNumber (most))));
    CHECK (refusal (s, "section.insert", record ({ { "name", "End" }, { "start", most - 10.0 }, { "length", 20 } }))
           == juce::String (scriptWords::errors::pastSongEnd (juce::String ("length"), phazite::script::describeNumber (most))));

    // At the end exactly, they fit.
    run (s, "section.insert", record ({ { "name", "Last" }, { "start", most - 8.0 }, { "length", 8 } }));
    CHECK (phazite::getSections (song).back().range.getEnd().inBeats() == most);
}

TEST_CASE ("A change asked for with arguments while a drag or a trial is under way is refused as busy, and runs once it ends")
{
    TestSong s;
    auto& song = songOf (s);
    const auto lead = s.addTrack ("Lead");
    const auto rename = record ({ { "track", idOf (lead) }, { "name", "Renamed" } });

    phazite::Command ownStep;
    ownStep.id = "test.stepOfItsOwn";
    ownStep.name = "Step of Its Own";
    ownStep.category = "Test";
    ownStep.performWith = [&song, lead] (const CommandValue&)
    {
        const phazite::UndoStep step (song, "Own Step");
        phazite::renameTrack (song, lead, "Own");
        return CommandResult::success();
    };
    REQUIRE (s.commands.add (std::move (ownStep)));

    SUBCASE ("a gesture")
    {
        const auto steps = countSteps (s);
        const auto before = phazite::test::writeSong (song, phazite::test::SongPart::whole);
        {
            phazite::Gesture gesture (song, "Drag");
            const auto refused = s.commands.invokeNow ("track.rename", rename);
            CHECK_FALSE (refused.ok);
            CHECK (refused.busy);
            CHECK (refused.error == juce::String (commandWords::invoke::inEdit));
            CHECK (s.commands.invokeNow ("track.list").ok); // a read runs

            // A command without an undo target whose run begins a step of its own would join the gesture too.
            CHECK (s.commands.invokeNow ("test.stepOfItsOwn", CommandValue()).busy);
            CHECK (phazite::getTrackName (song, lead) == "Lead");

            std::optional<CommandResult> waited;
            s.commands.invoke ("track.rename", rename, [&waited] (CommandResult given) { waited = std::move (given); });
            REQUIRE (waited.has_value()); // at once, without waiting
            CHECK (waited->busy);
            gesture.commit();
        }
        CHECK (countSteps (s) == steps);
        CHECK (phazite::test::writeSong (song, phazite::test::SongPart::whole) == before);

        run (s, "track.rename", rename);
        CHECK (countSteps (s) == steps + 1);
        CHECK (phazite::getTrackName (song, lead) == "Renamed");
        run (s, "test.stepOfItsOwn", CommandValue());
        CHECK (countSteps (s) == steps + 2);
        CHECK (phazite::getTrackName (song, lead) == "Own");
    }

    SUBCASE ("a trial with changes")
    {
        phazite::Trial trial (song, "Try", {});
        trial.apply ([&] { phazite::renameTrack (song, s.firstTrack, "Tried"); });
        const auto refused = s.commands.invokeNow ("track.rename", rename);
        CHECK (refused.busy);
        CHECK (phazite::getTrackName (song, lead) == "Lead");
        trial.putBack();

        run (s, "track.rename", rename);
        CHECK (phazite::getTrackName (song, lead) == "Renamed");
    }

    SUBCASE ("the project busy with work of its own")
    {
        s.commands.setBusyCheck ([] { return true; });
        CHECK (s.commands.invokeNow ("track.rename", rename).busy);
        s.commands.setBusyCheck ({});
    }

    SUBCASE ("refusals that wouldn't pass later aren't busy")
    {
        CHECK_FALSE (s.commands.invokeNow ("track.nothing", rename).busy);
        CHECK_FALSE (s.commands.invokeNow ("track.rename", record ({ { "track", "one" } })).busy);
        CHECK_FALSE (s.commands.invokeNow ("track.rename", record ({ { "track", 999999 }, { "name", "X" } })).busy);
        CHECK_FALSE (s.commands.invokeNow ("track.delete", record ({ { "tracks", listOf ({ idOf (lead) }) } })).busy); // would wait
    }
}

TEST_CASE ("The script's changes refuse the master, the wrong kinds of track and names that are too long")
{
    TestSong s;
    auto& song = songOf (s);
    const auto master = idOf (phazite::getMasterID (song));
    const auto returnTrack = idFrom<phazite::TrackID> (field (run (s, "track.insert", record ({ { "kind", "return" } })), "track"));

    CHECK (refusal (s, "track.rename", record ({ { "track", master }, { "name", "X" } }))
           == juce::String (scriptWords::errors::masterNotRenamed));
    CHECK (refusal (
               s, "key.set",
               record (
                   { { "root", "C" }, { "scale", phazite::getSavedScaleName (phazite::Scale::major) }, { "tracks", listOf ({ master }) } }))
           == juce::String (scriptWords::errors::masterHasNoKey));
    CHECK (refusal (s, "track.insert", record ({ { "after", master } }))
           == juce::String (scriptWords::errors::notAfter ((std::int64_t) *master.asInteger())));
    CHECK (refusal (s, "track.insert", record ({ { "after", idOf (returnTrack) } }))
           == juce::String (scriptWords::errors::notAfter ((std::int64_t) returnTrack.getRaw())));

    const auto tooLong = juce::String (scriptWords::errors::nameTooLong (phazite::script::maxNameLength));
    CHECK (refusal (s, "track.insert", record ({ { "name", longName() } })) == tooLong);
    CHECK (refusal (s, "track.rename", record ({ { "track", idOf (s.firstTrack) }, { "name", longName() } })) == tooLong);
    CHECK (refusal (s, "section.insert", record ({ { "name", longName() }, { "start", 0 }, { "length", 4 } })) == tooLong);

    // A name is trimmed, as a rename trims it.
    const auto bass = idFrom<phazite::TrackID> (field (run (s, "track.insert", record ({ { "name", "  Bass  " } })), "track"));
    CHECK (phazite::getTrackName (song, bass) == "Bass");

    // At most so many notes a call.
    auto many = CommandValue::makeList();

    for (int i = 0; i <= phazite::script::maxNotesWritten; ++i)
        many.add (record ({ { "pitch", 60 }, { "start", 0 }, { "length", 1 } }));

    CHECK (refusal (s, "note.write", record ({ { "track", idOf (bass) }, { "notes", many } }))
           == juce::String (scriptWords::errors::tooManyNotes (phazite::script::maxNotesWritten)));
}

TEST_CASE ("Notes written past a clip grow it where there is room, and are counted where there isn't")
{
    TestSong s;
    auto& song = songOf (s);
    const auto lead = s.addTrack ("Lead");
    const auto first = s.addMidiClip (lead, 0.0, 4.0);
    UndoCheck undo (s.context);
    const auto note = [] (double start, double length) { return record ({ { "pitch", 60 }, { "start", start }, { "length", length } }); };

    // With room after it, the clip grows to the end of the bar the note ends in.
    auto written = change (s, undo, "note.write", record ({ { "clip", idOf (first) }, { "notes", listOf ({ note (3.0, 2.0) }) } }));
    CHECK (field (written, "notes") == CommandValue (1));
    CHECK (field (written, "didNotFit") == CommandValue (0));
    CHECK (phazite::getClipRange (song, first).getEnd().inBeats() == 8.0);

    // With a clip right after it, the clip stays and the note is counted as not fitting.
    s.addMidiClip (lead, 8.0, 4.0);
    written =
        change (s, undo, "note.write", record ({ { "clip", idOf (first) }, { "notes", listOf ({ note (1.0, 1.0), note (7.0, 2.0) }) } }));
    CHECK (field (written, "notes") == CommandValue (2));
    CHECK (field (written, "didNotFit") == CommandValue (1));
    CHECK (phazite::getClipRange (song, first).getEnd().inBeats() == 8.0);
}

TEST_CASE ("Parameters are set at their ranges' ends as getParameters gives them, and a choice by its number")
{
    TestSong s;
    const auto lead = s.addTrack ("Lead");
    const auto synth = s.setInstrument (lead, phazite::devices::Synth::typeID);
    const auto delay = s.addEffect (lead, phazite::devices::Delay::typeID);

    for (const auto device : { synth, delay })
    {
        const auto parameters = field (run (s, "device.getParameters", record ({ { "device", idOf (device) } })), "parameters");
        REQUIRE (parameters.size() > 0);

        for (int i = 0; i < parameters.size(); ++i)
        {
            const auto& parameter = parameters[i];
            INFO (phazite::writeJson (parameter));

            for (const auto* end : { "minimum", "maximum" })
            {
                const auto set = s.commands.invokeNow ("device.setParameter", record ({ { "device", idOf (device) },
                                                                                        { "parameter", field (parameter, "parameter") },
                                                                                        { "value", field (parameter, end) } }));
                INFO (set.error);
                REQUIRE (set.ok);
                CHECK (field (set.value, "value") == field (parameter, end));
            }
        }
    }

    const auto parameters = field (run (s, "device.getParameters", record ({ { "device", idOf (delay) } })), "parameters");
    const auto choices = field (itemWith (parameters, "parameter", CommandValue ("character")), "choices");
    REQUIRE (choices.size() > 1);
    const auto set = run (s, "device.setParameter", record ({ { "device", idOf (delay) }, { "parameter", "character" }, { "value", 1 } }));
    CHECK (field (set, "text") == choices[1]);
}

TEST_CASE (
    "An instrument inserted on a folder, a return or the master goes on a new track, and a folder deleted with its tracks listed goes once")
{
    TestSong s;
    auto& song = songOf (s);
    const auto a = s.addTrack ("A");
    const auto b = s.addTrack ("B");
    const auto bus = s.addBus ("Bus", { a, b });
    const auto returnTrack = idFrom<phazite::TrackID> (field (run (s, "track.insert", record ({ { "kind", "return" } })), "track"));
    UndoCheck undo (s.context);

    for (const auto owner : { bus, returnTrack, phazite::getMasterID (song) })
    {
        const auto tracksBefore = phazite::getTrackIDs (song).size();
        const auto inserted =
            change (s, undo, "device.insert", record ({ { "track", idOf (owner) }, { "type", phazite::devices::Synth::typeID } }));
        const auto track = idFrom<phazite::TrackID> (field (inserted, "track"));
        CHECK (track != owner);
        CHECK (phazite::getTrackKind (song, track) == phazite::TrackValue::Kind::track);
        CHECK (phazite::getTrackIDs (song).size() == tracksBefore + 1);
    }

    std::optional<CommandResult> result;
    undo.check ("track.delete",
                [&] { result = runAndWait (s, "track.delete", record ({ { "tracks", listOf ({ idOf (bus), idOf (a) }) } })); });
    INFO (result->error);
    REQUIRE (result->ok);
    CHECK_FALSE (phazite::findTrack (song, bus).has_value());
    CHECK_FALSE (phazite::findTrack (song, a).has_value());
    CHECK_FALSE (phazite::findTrack (song, b).has_value());
    undo.walkBackAndForth();
}
