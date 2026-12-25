// SPDX-License-Identifier: AGPL-3.0-or-later
// The script's commands that change what is there already (src/model/scripting/ScriptCommands.h): clips moved, copied, split
// and trimmed, notes changed and deleted, sections, devices and containers, tracks in folders, presets, playing and the
// loop. Each by the IDs its reads give, one undo step, or a refusal that changes nothing. And the long lists read in parts.
#include "ScriptTestHelpers.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UndoCheck.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/filter/FilterEffect.h"
#include "devices/reverb/Reverb.h"
#include "devices/synth/Synth.h"
#include "engine/nodes/Channel.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/automation/internal/Automation.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/scripting/internal/ScriptValues.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/internal/Playback.h"
#include "services/AiTools.h"

#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace
{
namespace errors = ::phazite::text::model::scripting::errors;
using namespace phazite::test::script;
using phazite::ClipID;
using phazite::CommandValue;
using phazite::DeviceID;
using phazite::SectionID;
using phazite::TrackID;
using phazite::test::TestSong;
using phazite::test::UndoCheck;

template <typename ID>
std::int64_t raw (ID id)
{
    return (std::int64_t) id.getRaw();
}

CommandValue clipsOf (std::initializer_list<ClipID> clips, std::initializer_list<std::pair<const char*, CommandValue>> more = {})
{
    auto ids = CommandValue::makeList();

    for (const auto clip : clips)
        ids.add (idOf (clip));

    auto made = record (more);
    made.set ("clips", ids);
    return made;
}

double startOf (TestSong& s, ClipID clip)
{
    return phazite::getClipRange (songOf (s), clip).getStart().inBeats();
}

double endOf (TestSong& s, ClipID clip)
{
    return phazite::getClipRange (songOf (s), clip).getEnd().inBeats();
}

juce::String overlapping (double start, double end, TrackID track)
{
    return errors::clipOverlaps (phazite::script::describeNumber (start), phazite::script::describeNumber (end), raw (track));
}

// What a change through its command gives, its step checked, and its Undo and Redo.
struct ChangingSong : TestSong
{
    UndoCheck undo { context };

    CommandValue change (const char* id, const CommandValue& arguments)
    {
        return phazite::test::script::change (*this, undo, id, arguments);
    }

    // The same for a command that waits for the plug-ins' states.
    CommandValue finish (const char* id, const CommandValue& arguments)
    {
        const auto result = runAndWait (*this, id, arguments);
        INFO (id);
        INFO (result.error);
        REQUIRE (result.ok);
        return result.value;
    }
};
} // namespace

TEST_CASE ("clip.move moves clips together in time with the automation under them, and to another track, by their first one's start")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto track = s.firstTrack, other = s.addTrack ("Other");
    const auto a = s.addMidiClip (track, 0, 4), b = s.addMidiClip (track, 4, 4), blocker = s.addMidiClip (track, 16, 4);
    s.addAutomation (s.getVolumeParameter (track),
                     { { phazite::BeatPosition::fromBeats (1), 0.5f }, { phazite::BeatPosition::fromBeats (5), 0.7f } });

    CHECK (field (s.change ("clip.move", clipsOf ({ b, a }, { { "start", 8 } })), "clips") == listOf ({ idOf (b), idOf (a) }));
    CHECK (startOf (s, a) == 8.0);
    CHECK (startOf (s, b) == 12.0);

    s.change ("clip.move", clipsOf ({ a }, { { "track", idOf (other) } }));
    CHECK (phazite::getClipTrack (song, a) == other);
    CHECK (startOf (s, a) == 8.0);
    s.change ("clip.move", clipsOf ({ b }, { { "track", idOf (other) }, { "start", 0 } }));
    CHECK (phazite::getClipTrack (song, b) == other);
    CHECK (startOf (s, b) == 0.0);

    // Onto another clip, or two onto each other: nothing moves.
    CHECK (refusal (s, "clip.move", clipsOf ({ b }, { { "start", 6 } })) == overlapping (6, 10, other));
    CHECK (refusal (s, "clip.move", clipsOf ({ a }, { { "track", idOf (track) }, { "start", 14 } })) == overlapping (14, 18, track));
    s.change ("clip.move", clipsOf ({ blocker }, { { "start", 1 } }));
    CHECK (refusal (s, "clip.move", clipsOf ({ b, blocker }, { { "track", idOf (other) } })) == overlapping (1, 5, other));

    CHECK (refusal (s, "clip.move", clipsOf ({ a })) == juce::String (errors::startOrTrack));
    CHECK (refusal (s, "clip.move", clipsOf ({}, { { "start", 0 } })) == juce::String (errors::noneGiven));
    CHECK (refusal (s, "clip.move", clipsOf ({ a, ClipID::fromRaw (999999) }, { { "start", 0 } }))
           == juce::String (errors::noClip ((std::int64_t) 999999)));
    CHECK (refusal (s, "clip.move", clipsOf ({ a }, { { "track", 999999 } })) == juce::String (errors::noTrack ((std::int64_t) 999999)));
    CHECK (refusal (s, "clip.move", clipsOf ({ a }, { { "start", 1000000000 } })).isNotEmpty());
    s.undo.walkBackAndForth();
}

TEST_CASE ("clip.move onto a track where one of the clips is already: that one takes the automation under it along")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto track = s.firstTrack, other = s.addTrack ("Other");
    const auto stays = s.addMidiClip (track, 0, 4), comes = s.addMidiClip (other, 4, 4);
    const auto volume = s.getVolumeParameter (track);
    s.addAutomation (volume, { { phazite::BeatPosition::fromBeats (1), 0.5f }, { phazite::BeatPosition::fromBeats (3), 0.7f } });

    s.change ("clip.move", clipsOf ({ stays, comes }, { { "track", idOf (track) }, { "start", 16 } }));
    CHECK (phazite::getClipTrack (song, comes) == track);
    CHECK (startOf (s, stays) == 16.0);
    CHECK (startOf (s, comes) == 20.0);

    const auto points = phazite::getAutomationPoints (s.context, volume);
    CHECK (std::any_of (points.begin(), points.end(),
                        [] (const phazite::AutomationPoint& point) { return juce::exactlyEqual (point.beat.inBeats(), 17.0); }));
    s.undo.walkBackAndForth();
}

TEST_CASE ("Audio and MIDI clips don't come to share a track by clip.move, nor do clips go to a folder or the master")
{
    TestSong s;
    auto& song = songOf (s);
    const auto sounds = s.addTrack ("Sounds"), empty = s.addTrack ("Empty");
    const auto midi = s.addMidiClip (s.firstTrack, 0, 4);
    const auto audio = s.addAudioClip (sounds, phazite::test::writeSound (s.getSoundsFolder().getChildFile ("tone.wav"), 1.0), 8);
    const auto folder = phazite::insertFolder (song, {}, nullptr);

    CHECK (refusal (s, "clip.move", clipsOf ({ midi }, { { "track", idOf (sounds) } }))
           == juce::String (errors::cantHoldClip (raw (sounds), raw (midi))));
    CHECK (refusal (s, "clip.move", clipsOf ({ audio }, { { "track", idOf (s.firstTrack) } }))
           == juce::String (errors::cantHoldClip (raw (s.firstTrack), raw (audio))));
    CHECK (refusal (s, "clip.move", clipsOf ({ midi, audio }, { { "track", idOf (empty) } }))
           == juce::String (errors::cantHoldClip (raw (empty), raw (audio))));

    for (const auto track : { folder, phazite::getMasterTrack (s.context) })
        CHECK (refusal (s, "clip.move", clipsOf ({ midi }, { { "track", idOf (track) } }))
               == juce::String (errors::cantHoldClip (raw (track), raw (midi))));
}

TEST_CASE ("clip.duplicate copies clips after themselves, so many times, elsewhere, or as aliases that share their notes")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto clip = s.addMidiClip (s.firstTrack, 0, 4);
    s.addNote (clip, 60, 0, 1);

    const auto copies = field (s.change ("clip.duplicate", clipsOf ({ clip }, { { "times", 3 } })), "clips");
    REQUIRE (copies.size() == 3);

    for (int i = 0; i < 3; ++i)
    {
        const auto copy = idFrom<ClipID> (copies[i]);
        CHECK (startOf (s, copy) == 4.0 * (i + 1));
        CHECK (phazite::getClipNotesPlayed (song, copy).size() == 1);
    }

    const auto asAlias = s.change ("clip.duplicate", clipsOf ({ clip }, { { "start", 32 }, { "aliases", true } }));
    const auto alias = idFrom<ClipID> (field (asAlias, "clips")[0]);
    CHECK (startOf (s, alias) == 32.0);
    const auto note = record ({ { "pitch", 64 }, { "start", 2 }, { "length", 1 } });
    s.change ("note.write", record ({ { "clip", idOf (clip) }, { "notes", listOf ({ note }) } }));
    CHECK (phazite::getClipNotesPlayed (song, alias).size() == 2);
    CHECK (phazite::getClipNotesPlayed (song, idFrom<ClipID> (copies[0])).size() == 1);

    // Made its own, it plays what it played, and follows no more.
    s.change ("clip.unlink", clipsOf ({ alias }));
    s.change ("note.write", record ({ { "clip", idOf (clip) }, { "replace", true }, { "notes", listOf ({}) } }));
    CHECK (phazite::getClipNotesPlayed (song, alias).size() == 2);
    CHECK (phazite::getClipNotesPlayed (song, clip).empty());

    // The third copy would lie on the alias: none is made.
    CHECK (refusal (s, "clip.duplicate", clipsOf ({ clip }, { { "start", 24 }, { "times", 3 } })) == overlapping (32, 36, s.firstTrack));
    s.undo.walkBackAndForth();
}

TEST_CASE ("Clips are split, trimmed, renamed, muted and deleted by their IDs")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto clip = s.addMidiClip (s.firstTrack, 0, 8), after = s.addMidiClip (s.firstTrack, 12, 4);

    const auto made = field (s.change ("clip.split", clipsOf ({ clip, after }, { { "at", 4 } })), "clips");
    REQUIRE (made.size() == 1);
    const auto second = idFrom<ClipID> (made[0]);
    CHECK (endOf (s, clip) == 4.0);
    CHECK (startOf (s, second) == 4.0);
    CHECK (refusal (s, "clip.split", clipsOf ({ clip }, { { "at", 10 } })) == juce::String (errors::nothingToSplit (juce::String ("10"))));

    const auto trimmed = s.change ("clip.trim", record ({ { "clip", idOf (second) }, { "start", 5 }, { "end", 10 } }));
    CHECK (trimmed == record ({ { "clip", idOf (second) }, { "start", 5.0 }, { "length", 5.0 } }));
    CHECK (startOf (s, second) == 5.0);
    CHECK (endOf (s, second) == 10.0);

    // Past where it was altogether: neither edge passes the other on the way.
    s.change ("clip.trim", record ({ { "clip", idOf (second) }, { "start", 10 }, { "end", 12 } }));
    CHECK (startOf (s, second) == 10.0);
    CHECK (endOf (s, second) == 12.0);

    const auto trim = [&second] (std::initializer_list<std::pair<const char*, CommandValue>> edges)
    {
        auto arguments = record (edges);
        arguments.set ("clip", idOf (second));
        return arguments;
    };
    CHECK (refusal (s, "clip.trim", trim ({})) == juce::String (errors::startOrEnd));
    CHECK (refusal (s, "clip.trim", trim ({ { "start", 12 } })) == juce::String (errors::endBeforeStart));
    CHECK (refusal (s, "clip.trim", trim ({ { "end", 14 } })) == overlapping (10, 14, s.firstTrack));

    s.change ("clip.rename", clipsOf ({ clip, second }, { { "name", "Verse" } }));
    CHECK (phazite::getClipValue (song, clip)->name == "Verse");
    CHECK (refusal (s, "clip.rename", clipsOf ({ clip }, { { "name", juce::String::repeatedString ("a", 2000) } })).isNotEmpty());

    s.change ("clip.setMute", clipsOf ({ clip }, { { "muted", true } }));
    s.change ("clip.setMute", clipsOf ({ clip, second }, { { "muted", true } })); // only the one that isn't yet
    CHECK (phazite::getClipValue (song, clip)->muted);
    CHECK (phazite::getClipValue (song, second)->muted);

    s.change ("clip.delete", clipsOf ({ clip, after }));
    CHECK (phazite::getClips (song, s.firstTrack) == std::vector<ClipID> { second });
    s.undo.walkBackAndForth();
}

TEST_CASE ("clip.setAudio sets an audio clip's gain, pitch, fades and direction, and refuses a MIDI clip")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto sounds = s.addTrack ("Sounds");
    const auto midi = s.addMidiClip (s.firstTrack, 0, 4);
    const auto audio = s.addAudioClip (sounds, phazite::test::writeSound (s.getSoundsFolder().getChildFile ("tone.wav"), 1.0), 0);

    const auto set = s.change ("clip.setAudio", record ({ { "clip", idOf (audio) },
                                                          { "gain", -6 },
                                                          { "pitch", 3 },
                                                          { "reversed", true },
                                                          { "fadeIn", 0.25 },
                                                          { "fadeOut", 0.5 },
                                                          { "fadeShape", "concave" } }));
    CHECK (set == record ({ { "clip", idOf (audio) }, { "gain", -6.0 }, { "pitch", 3.0 }, { "reversed", true } }));
    CHECK (phazite::getClipGain (song, audio) == -6.0f);
    CHECK (phazite::getClipPitch (song, audio) == 3.0f);
    CHECK (phazite::isClipReversed (song, audio));
    CHECK (refusal (s, "clip.setAudio", record ({ { "clip", idOf (midi) }, { "gain", 0 } }))
           == juce::String (errors::midiClip (raw (midi))));
    CHECK (refusal (s, "clip.setAudio", record ({ { "clip", idOf (audio) } })) == juce::String (errors::nothingToSet));
}

TEST_CASE ("note.change and note.delete act on the notes note.list names, on what they give of each alone")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto clip = s.addMidiClip (s.firstTrack, 8, 4);
    s.addMidiClip (s.firstTrack, 16, 4); // which the clip can't grow over
    s.addChord (clip, { 60, 64, 67 }, 8, 1);

    const auto listed = field (run (s, "note.list", record ({ { "clip", idOf (clip) } })), "notes");
    REQUIRE (listed.size() == 3);
    const auto root = field (listed[0], "note"), third = field (listed[1], "note"), fifth = field (listed[2], "note");
    const auto with = [&clip] (std::initializer_list<CommandValue> notes)
    { return record ({ { "clip", idOf (clip) }, { "notes", listOf (notes) } }); };

    const auto changed = s.change ("note.change", with ({ record ({ { "note", third }, { "pitch", 63 }, { "velocity", 40 } }),
                                                          record ({ { "note", fifth }, { "start", 2 }, { "length", 0.5 } }) }));
    CHECK (field (changed, "notes") == CommandValue (2));
    CHECK (field (changed, "didNotFit") == CommandValue (0));

    const auto now = field (run (s, "note.list", record ({ { "clip", idOf (clip) } })), "notes");
    CHECK (itemWith (now, "note", root) == listed[0]);
    CHECK (itemWith (now, "note", third)
           == record ({ { "note", third }, { "pitch", 63 }, { "start", 0.0 }, { "length", 1.0 }, { "velocity", 40 } }));
    CHECK (itemWith (now, "note", fifth)
           == record ({ { "note", fifth }, { "pitch", 67 }, { "start", 2.0 }, { "length", 0.5 }, { "velocity", 100 } }));

    // One given twice is one note, the later change of it on top; one asked to start where the clip after it is stays before
    // it, and says so.
    const auto twice = s.change ("note.change", with ({ record ({ { "note", third }, { "velocity", 90 }, { "pitch", 62 } }),
                                                        record ({ { "note", third }, { "velocity", 50 } }) }));
    CHECK (field (twice, "notes") == CommandValue (1));
    const auto after = field (run (s, "note.list", record ({ { "clip", idOf (clip) } })), "notes");
    CHECK (field (itemWith (after, "note", third), "velocity") == CommandValue (50));
    CHECK (field (itemWith (after, "note", third), "pitch") == CommandValue (62));

    const auto past = s.change ("note.change", with ({ record ({ { "note", fifth }, { "start", 100 } }) }));
    CHECK (field (past, "didNotFit") == CommandValue (1));
    const auto kept = field (run (s, "note.list", record ({ { "clip", idOf (clip) } })), "notes");
    CHECK (field (itemWith (kept, "note", fifth), "start").asNumber().value_or (100.0) < 8.0);

    CHECK (field (s.change ("note.delete", with ({ root, fifth, root })), "notes") == CommandValue (2));
    CHECK (phazite::getClipNotesPlayed (song, clip).size() == 1);

    const auto gone = juce::String (errors::noNote (*root.asInteger(), raw (clip)));
    CHECK (refusal (s, "note.delete", with ({ third, root })) == gone);
    CHECK (
        refusal (s, "note.change", with ({ record ({ { "note", third }, { "pitch", 1 } }), record ({ { "note", root }, { "pitch", 1 } }) }))
        == gone);
    CHECK (refusal (s, "note.change", with ({ record ({ { "note", third }, { "length", 0 } }) })).contains ("notes[0].length"));
    CHECK (refusal (s, "note.delete", with ({})) == juce::String (errors::noneGiven));
    s.undo.walkBackAndForth();
}

TEST_CASE ("A long list of notes is read a part at a time, each part saying where the next starts")
{
    TestSong s;
    const auto clip = s.addMidiClip (s.firstTrack, 0, 1200);

    for (int i = 0; i < 1100; ++i)
        s.addNote (clip, 40 + i % 40, i, 0.5);

    int read = 0;
    auto from = CommandValue (0);
    std::vector<int> pages;

    while (! from.isNone())
    {
        const auto page = run (s, "note.list", record ({ { "clip", idOf (clip) }, { "from", from } }));
        CHECK (field (page, "total") == CommandValue (1100));
        REQUIRE (field (page, "notes").size() > 0);
        CHECK (field (field (page, "notes")[0], "start") == CommandValue ((double) read));
        pages.push_back (field (page, "notes").size());
        read += pages.back();
        from = field (page, "next");
    }

    CHECK (pages == std::vector<int> { 500, 500, 100 });

    // From past the last, nothing, and no next.
    const auto past = run (s, "note.list", record ({ { "clip", idOf (clip) }, { "from", 5000 } }));
    CHECK (field (past, "notes").size() == 0);
    CHECK (field (past, "next").isNone());

    // As far as a number goes: the same.
    const auto furthest =
        run (s, "note.list", record ({ { "clip", idOf (clip) }, { "from", CommandValue (std::numeric_limits<std::int64_t>::max()) } }));
    CHECK (field (furthest, "notes").size() == 0);
    CHECK (field (furthest, "next").isNone());
}

TEST_CASE ("device.getParameters finds a device's parameters by the words of their names")
{
    TestSong s;
    const auto synth = s.setInstrument (s.firstTrack, phazite::devices::Synth::typeID);
    const auto all = run (s, "device.getParameters", record ({ { "device", idOf (synth) } }));
    CHECK (field (all, "parameters").size() == 50);
    CHECK (field (all, "next") == CommandValue (50));

    const auto found = run (s, "device.getParameters", record ({ { "device", idOf (synth) }, { "search", "CUTOFF" } }));
    CHECK (field (found, "total").asInteger().value_or (0) > 0);
    CHECK (field (found, "total").asInteger().value_or (0) < field (all, "total").asInteger().value_or (0));

    for (int i = 0; i < field (found, "parameters").size(); ++i)
    {
        const auto& parameter = field (found, "parameters")[i];
        CHECK ((field (parameter, "name").asText().value_or ("") + field (parameter, "parameter").asText().value_or (""))
                   .containsIgnoreCase ("cutoff"));
    }

    CHECK (field (run (s, "device.getParameters", record ({ { "device", idOf (synth) }, { "search", "nothing like it" } })), "total")
           == CommandValue (0));
}

TEST_CASE ("Sections are renamed, moved with what is under them, copied, deleted and laid out by an outline")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto clip = s.addMidiClip (s.firstTrack, 16, 4);
    const auto insert = [&s] (const char* name, double start)
    { return field (s.change ("section.insert", record ({ { "name", name }, { "start", start }, { "length", 16 } })), "section"); };
    const auto intro = insert ("Intro", 0), verse = insert ("Verse", 16);

    CHECK (field (s.change ("section.rename", record ({ { "section", intro }, { "name", "Opening" } })), "name")
           == CommandValue ("Opening"));

    CHECK (field (s.change ("section.move", record ({ { "section", verse }, { "before", intro } })), "start") == CommandValue (0.0));
    CHECK (startOf (s, clip) == 0.0);
    s.change ("section.move", record ({ { "section", verse } })); // to the end
    CHECK (startOf (s, clip) == 16.0);

    const auto copy = field (s.change ("section.duplicate", record ({ { "section", verse } })), "section");
    CHECK (phazite::getSection (song, idFrom<SectionID> (copy))->range.getStart().inBeats() == 32.0);
    CHECK (phazite::getClips (song, s.firstTrack).size() == 2);

    s.change ("section.delete", record ({ { "sections", listOf ({ intro, copy }) } }));
    CHECK (phazite::getSections (song).size() == 1);

    const auto gone = juce::String (errors::noSection (*intro.asInteger()));
    CHECK (refusal (s, "section.rename", record ({ { "section", intro }, { "name", "No" } })) == gone);
    CHECK (refusal (s, "section.delete", record ({ { "sections", listOf ({ verse, intro }) } })) == gone);
    CHECK (refusal (s, "section.move", record ({ { "section", verse }, { "before", intro } })) == gone);

    const auto outlines = s.commands.find ("section.lay")->parameters.front().choices;
    REQUIRE_FALSE (outlines.isEmpty());
    const auto laid = field (s.change ("section.lay", record ({ { "outline", outlines[0] } })), "sections");
    CHECK (laid.size() == (int) phazite::getSections (song).size());
    CHECK (laid.size() > 1);
    s.undo.walkBackAndForth();
}

TEST_CASE ("Devices are switched off, moved, removed, and put in a container and out of it")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto track = s.firstTrack;
    const auto synth = s.setInstrument (track, phazite::devices::Synth::typeID);
    const auto filter = s.addEffect (track, phazite::devices::FilterEffect::typeID);
    const auto delay = s.addEffect (track, phazite::devices::Delay::typeID);
    const auto reverb = s.addEffect (track, phazite::devices::Reverb::typeID);
    const auto failure = [&s] (const char* id, const CommandValue& arguments)
    {
        const auto result = runAndWait (s, id, arguments);
        CHECK_FALSE (result.ok);
        return result.error;
    };

    CHECK (s.change ("device.setOn", record ({ { "device", idOf (delay) }, { "on", false } }))
           == record ({ { "device", idOf (delay) }, { "on", false } }));
    CHECK_FALSE (phazite::isDeviceOn (song, delay));

    CHECK (field (s.change ("device.move", record ({ { "device", idOf (reverb) }, { "index", 1 } })), "index") == CommandValue (1));
    CHECK (phazite::getDevices (song, track) == std::vector<DeviceID> { synth, reverb, filter, delay });

    const auto made =
        s.finish ("device.makeContainer", record ({ { "devices", listOf ({ idOf (filter), idOf (delay) }) }, { "name", "Space" } }));
    const auto container = idFrom<DeviceID> (field (made, "device"));
    CHECK (phazite::isContainer (song, container));
    CHECK (phazite::getDevices (song, track) == std::vector<DeviceID> { synth, reverb, container });

    const auto listed = field (run (s, "device.list", record ({ { "track", idOf (track) } })), "devices");
    const auto chain = field (itemWith (listed, "kind", "chain"), "device");
    CHECK (field (itemWith (listed, "device", idOf (delay)), "chain") == chain);

    CHECK (refusal (s, "device.setOn", record ({ { "device", chain }, { "on", false } }))
           == juce::String (errors::chainNoSwitch (*chain.asInteger())));
    CHECK (failure ("device.remove", record ({ { "device", chain } })) == juce::String (errors::lastChain (*chain.asInteger())));
    CHECK (failure ("device.makeContainer", record ({ { "devices", listOf ({ idOf (delay) }) } })) == juce::String (errors::cantGroup));

    // In its chain, a device moves among the chain's.
    CHECK (field (s.change ("device.move", record ({ { "device", idOf (delay) }, { "index", 0 } })), "index") == CommandValue (0));
    CHECK (phazite::getChainDevices (song, idFrom<DeviceID> (chain)) == std::vector<DeviceID> { delay, filter });

    CHECK (field (s.finish ("device.dissolveContainer", record ({ { "container", idOf (container) } })), "devices")
           == listOf ({ idOf (delay), idOf (filter) }));
    CHECK (phazite::getDevices (song, track) == std::vector<DeviceID> { synth, reverb, delay, filter });
    CHECK (failure ("device.dissolveContainer", record ({ { "container", idOf (delay) } }))
           == juce::String (errors::cantDissolve (raw (delay))));

    s.finish ("device.remove", record ({ { "device", idOf (delay) } }));
    CHECK (phazite::getDevices (song, track) == std::vector<DeviceID> { synth, reverb, filter });
    CHECK (failure ("device.remove", record ({ { "device", idOf (delay) } })) == juce::String (errors::noDevice (raw (delay))));
    s.undo.walkBackAndForth();
}

TEST_CASE ("Tracks are grouped into a named folder, moved in and out of it, copied and ungrouped")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto a = s.firstTrack, b = s.addTrack ("B"), c = s.addTrack ("C");
    const auto master = idOf (phazite::getMasterTrack (s.context));

    const auto folder =
        field (s.change ("track.group", record ({ { "tracks", listOf ({ idOf (b), idOf (a) }) }, { "name", "Drums" } })), "track");
    const auto folderID = idFrom<TrackID> (folder);
    CHECK (phazite::getTrackName (song, folderID) == "Drums");
    CHECK (phazite::getTracksInFolder (song, folderID) == std::vector<TrackID> { a, b });

    const auto move = [] (const CommandValue& track, const CommandValue& target, const char* place)
    { return record ({ { "tracks", listOf ({ track }) }, { "target", target }, { "place", place } }); };
    s.change ("track.move", move (idOf (c), folder, "into"));
    CHECK (phazite::getParentFolder (song, c) == folderID);
    s.change ("track.move", move (idOf (c), folder, "before"));
    CHECK_FALSE (phazite::getParentFolder (song, c).isValid());

    CHECK (refusal (s, "track.move", move (folder, idOf (a), "after")) == juce::String (errors::cantMoveTracks));
    CHECK (refusal (s, "track.move", move (idOf (a), master, "after")) == juce::String (errors::cantMoveTracks));
    CHECK (refusal (s, "track.group", record ({ { "tracks", listOf ({ idOf (a), master }) } })) == juce::String (errors::masterNotCopied));
    CHECK (refusal (s, "track.setSolo", record ({ { "tracks", listOf ({ master }) }, { "soloed", true } }))
           == juce::String (errors::masterNotSoloed));

    const auto copies = field (s.finish ("track.duplicate", record ({ { "tracks", listOf ({ idOf (c) }) } })), "tracks");
    REQUIRE (copies.size() == 1);
    CHECK (idFrom<TrackID> (copies[0]) != c);

    // A folder and a track in it: the track goes with its folder, once.
    const auto count = phazite::getTrackIDs (song).size();
    const auto whole = field (s.finish ("track.duplicate", record ({ { "tracks", listOf ({ folder, idOf (b) }) } })), "tracks");
    REQUIRE (whole.size() == 1);
    CHECK (phazite::getTrackIDs (song).size() == count + 3); // the folder, and the two in it
    CHECK (phazite::getTracksInFolder (song, folderID) == std::vector<TrackID> { a, b });

    CHECK (runAndWait (s, "track.ungroupFolder", record ({ { "folder", idOf (c) } })).error == juce::String (errors::notFolder (raw (c))));
    CHECK (field (s.finish ("track.ungroupFolder", record ({ { "folder", folder } })), "tracks") == listOf ({ idOf (a), idOf (b) }));
    CHECK_FALSE (phazite::getParentFolder (song, a).isValid());
    s.undo.walkBackAndForth();
}

TEST_CASE ("Presets are listed by their folders and names, found by a word, and loaded as one step named after the preset")
{
    TestSong s;
    const auto synth = s.setInstrument (s.firstTrack, phazite::devices::Synth::typeID);
    const auto listed = run (s, "preset.list", record ({ { "device", idOf (synth) } }));
    REQUIRE (field (listed, "presets").size() > 0);
    CHECK (field (listed, "total").asInteger().value_or (0) >= field (listed, "presets").size());

    const auto basses = field (run (s, "preset.list", record ({ { "device", idOf (synth) }, { "search", "bass" } })), "presets");
    REQUIRE (basses.size() > 1);

    for (int i = 0; i < basses.size(); ++i)
        CHECK (basses[i].asText().value_or ("").containsIgnoreCase ("bass"));

    const auto writeUndoable = [&s] { return phazite::test::writeSong (songOf (s), phazite::test::SongPart::undoable); };
    const auto load = [&s, synth] (const juce::String& preset)
    { return runAndWait (s, "preset.load", record ({ { "device", idOf (synth) }, { "preset", preset } })); };

    const auto name = basses[0].asText().value_or ("");
    const auto before = writeUndoable();
    const auto steps = countSteps (s);
    const auto loaded = load (name.toUpperCase());
    INFO (loaded.error);
    REQUIRE (loaded.ok);
    CHECK (countSteps (s) == steps + 1);
    const auto history = phazite::getHistorySteps (songOf (s));
    CHECK (history.done[history.done.size() - 1].contains (name.fromLastOccurrenceOf ("/", false, false)));
    CHECK (writeUndoable() != before);
    phazite::undo (songOf (s));
    CHECK (writeUndoable() == before);

    // A name that leads out of the presets' folders is none of theirs.
    for (const juce::String& wrong : { juce::String ("No Such Preset"), "../Delay/" + name, juce::String() })
        CHECK (load (wrong).error == juce::String (errors::noPreset (raw (synth), wrong)));

    CHECK (countSteps (s) == steps);
}

TEST_CASE ("A drum kit's preset loads, and device.listPads says which note plays which sound")
{
    TestSong s;
    const auto drums = s.setInstrument (s.firstTrack, phazite::devices::DrumSampler::typeID);
    CHECK (field (run (s, "device.listPads", record ({ { "device", idOf (drums) } })), "pads").size()
           == (int) phazite::getSoundingPads (songOf (s), drums).size());

    const auto kits = field (run (s, "preset.list", record ({ { "device", idOf (drums) } })), "presets");
    REQUIRE (kits.size() > 0);
    const auto loaded = runAndWait (s, "preset.load", record ({ { "device", idOf (drums) }, { "preset", kits[0] } }));
    INFO (loaded.error);
    REQUIRE (loaded.ok);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&s, drums] { return ! phazite::getAudioWork (s.context).isBusy() && ! phazite::getSoundingPads (songOf (s), drums).empty(); }));

    const auto pads = field (run (s, "device.listPads", record ({ { "device", idOf (drums) } })), "pads");
    REQUIRE (pads.size() > 0);

    for (int i = 0; i < pads.size(); ++i)
    {
        CHECK (field (pads[i], "pitch").asInteger().value_or (-1) >= 0);
        CHECK (field (pads[i], "sound").asText().value_or ("").isNotEmpty());
    }

    const auto synth = s.setInstrument (s.addTrack ("Synth"), phazite::devices::Synth::typeID);
    CHECK (s.commands.invokeNow ("device.listPads", record ({ { "device", idOf (synth) } })).error
           == juce::String (errors::notDrumSampler (raw (synth))));
}

TEST_CASE ("Playing, stopping and the loop change how the song plays, with no undo step")
{
    TestSong s;
    auto& song = songOf (s);
    s.addMidiClip (s.firstTrack, 0, 16);
    const auto steps = countSteps (s);

    CHECK (run (s, "transport.setLoop", record ({ { "on", true }, { "start", 4 }, { "end", 12 } }))
           == record ({ { "on", true }, { "start", 4.0 }, { "end", 12.0 } }));
    CHECK (phazite::isLoopOn (song));

    // The song, stopped, plays from the start of a loop given its beats, as from that of one made by hand.
    CHECK (field (run (s, "transport.play"), "start") == CommandValue (4.0));
    run (s, "transport.stop");

    // Not from that of one switched on or off alone, nor of one that is off.
    phazite::movePlayhead (song, phazite::BeatPosition::fromBeats (2.0));
    run (s, "transport.setLoop", record ({ { "on", false } }));
    CHECK_FALSE (phazite::isLoopOn (song));
    CHECK (phazite::getLoopBeats (song).getStart().inBeats() == 4.0);
    run (s, "transport.setLoop", record ({ { "on", true } }));
    run (s, "transport.setLoop", record ({ { "on", false }, { "start", 4 }, { "end", 12 } }));
    CHECK_FALSE (phazite::isLoopOn (song));
    CHECK (phazite::getPlayStartBeat (song).inBeats() == 2.0);
    CHECK (refusal (s, "transport.setLoop", record ({ { "on", true }, { "start", 4 } })) == juce::String (errors::startAndEnd));
    CHECK (refusal (s, "transport.setLoop", record ({ { "on", true }, { "start", 4 }, { "end", 4 } }))
           == juce::String (errors::endBeforeStart));

    CHECK (field (run (s, "transport.play", record ({ { "start", 8 } })), "start") == CommandValue (8.0));
    CHECK (phazite::isSongPlaying (song));
    CHECK (field (run (s, "song.describe"), "playing") == CommandValue (true));
    CHECK (field (run (s, "transport.stop"), "playhead") == CommandValue (8.0));
    CHECK_FALSE (phazite::isSongPlaying (song));
    run (s, "transport.stop"); // stopped already: it stays so
    CHECK_FALSE (phazite::isSongPlaying (song));
    CHECK (countSteps (s) == steps);
}

TEST_CASE ("The song isn't played or stopped for a script where that would write the user's automation")
{
    TestSong s;
    auto& song = songOf (s);
    s.addMidiClip (s.firstTrack, 0, 16);
    s.addAutomation (s.getVolumeParameter (s.firstTrack), { { phazite::BeatPosition::fromBeats (1), 0.5f } });
    phazite::setAutomationMode (s.context, s.firstTrack, phazite::AutomationMode::write);
    const auto name = phazite::getTrackName (song, s.firstTrack);

    CHECK (refusal (s, "transport.play", record ({ { "start", 4 } })) == juce::String (errors::writesAutomation (name)));
    CHECK_FALSE (phazite::isSongPlaying (song));

    // The user's own take, which a script neither ends nor moves.
    phazite::playOrStop (song);
    REQUIRE (phazite::isSongPlaying (song));
    CHECK (s.commands.invokeNow ("transport.stop", record ({})).error == juce::String (errors::userWritesAutomation));
    CHECK (phazite::isSongPlaying (song));
    phazite::stopAndReturn (song);

    phazite::setAutomationMode (s.context, s.firstTrack, phazite::AutomationMode::read);
    run (s, "transport.play");
    CHECK (phazite::isSongPlaying (song));
    run (s, "transport.stop");
}

TEST_CASE ("What a script sets while the song plays is no move of the user's for a track in Latch to write as automation")
{
    TestSong s;
    auto& song = songOf (s);
    s.addMidiClip (s.firstTrack, 0, 16);
    const auto filter = s.addEffect (s.firstTrack, phazite::devices::FilterEffect::typeID);
    const auto cutoff = phazite::ParameterRef { filter, "cutoff" };
    phazite::setAutomationMode (s.context, s.firstTrack, phazite::AutomationMode::latch);
    phazite::playOrStop (song);
    REQUIRE (phazite::isSongPlaying (song));
    const auto& writer = phazite::getSession (s.context)->getWriter();

    run (s, "device.setParameters",
         record ({ { "device", idOf (filter) }, { "parameters", listOf ({ record ({ { "parameter", "cutoff" }, { "value", 900 } }) }) } }));
    run (s, "track.setVolume", record ({ { "track", idOf (s.firstTrack) }, { "volume", -12 }, { "pan", 0.5 } }));
    CHECK_FALSE (writer.isPassUnderWay());

    // As the same knob turned by hand would be.
    {
        const phazite::UndoStep step (song, "Change Cutoff");
        phazite::setValueSetByHand (song, cutoff, 500.0f);
    }
    CHECK (writer.isPassUnderWay());
    phazite::stopAndReturn (song);
}

TEST_CASE ("A volume and a pan a script sets take the one point of their automation along, as the fader and the pan do")
{
    ChangingSong s;
    auto& song = songOf (s);
    const auto volume = s.getVolumeParameter (s.firstTrack), pan = s.getPanParameter (s.firstTrack);
    s.addAutomation (volume, { { phazite::BeatPosition::fromBeats (1), 0.5f } });
    s.addAutomation (pan, { { phazite::BeatPosition::fromBeats (1), 0.5f } });
    s.change ("track.setVolume", record ({ { "track", idOf (s.firstTrack) }, { "volume", -12 }, { "pan", 1 } }));

    const auto* volumeCurve = phazite::findCurve (song, volume);
    const auto* panCurve = phazite::findCurve (song, pan);
    REQUIRE (volumeCurve != nullptr);
    REQUIRE (panCurve != nullptr);
    CHECK (volumeCurve->points[0].position == doctest::Approx (phazite::engine::decibelsToFaderPosition (-12.0f)));
    CHECK (panCurve->points[0].position == doctest::Approx (1.0f)); // all the way right
}

TEST_CASE ("Each tool that a tool's or a parameter's description names is in the same set")
{
    TestSong s;

    for (const auto set : { phazite::AiToolSet::small, phazite::AiToolSet::full })
    {
        const auto tools = phazite::makeAiTools (s.commands, set);
        INFO ((set == phazite::AiToolSet::small ? "small" : "full"));

        for (const auto& tool : tools)
        {
            INFO (tool.name);

            // Whatever is written as a tool's name is: words of small letters joined with '_'.
            for (const auto& word : juce::StringArray::fromTokens (phazite::writeJson (tool.toJson()), " \"\\.,;:()[]{}", ""))
                if (word.containsChar ('_'))
                {
                    INFO (word);
                    CHECK (phazite::findAiTool (tools, word) != nullptr);
                }
        }
    }
}
