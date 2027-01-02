// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's notes as a MIDI file (model/project/internal/MidiFileWriter.h): what Phazite's own import reads back of it, and
// the file itself, read byte by byte as the standard lays it out, with nothing of JUCE's reader nor Phazite's, so that what is
// checked is what any program finds in it.
#include "TestClips.h"
#include "TestHelpers.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/MidiFileWriter.h"
#include "model/project/internal/Project.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using phazite::BeatPosition;
using phazite::BeatRange;
using phazite::ClipID;
using phazite::ControlKind;
using phazite::TrackID;
using phazite::test::at;
using phazite::test::lasting;

namespace
{
// A track of a MIDI file: its name, the first thing in it; the rest, each with its tick ("960: on 60 v100 ch1"); and its end.
struct Track
{
    juce::String name {};
    std::vector<std::pair<std::int64_t, juce::String>> events {};
    std::int64_t end = -1;

    juce::String describe() const
    {
        juce::StringArray all;

        for (const auto& [tick, event] : events)
            all.add (juce::String (tick) + ": " + event);

        return all.joinIntoString ("; ");
    }
};

class FileReading
{
public:
    explicit FileReading (const juce::MemoryBlock& fileBytes)
        : bytes (fileBytes)
    {
    }

    std::vector<Track> read()
    {
        REQUIRE (takeText (4) == "MThd");
        REQUIRE (takeNumber (4) == 6);
        REQUIRE (takeNumber (2) == 1); // tracks that play together
        const auto numTracks = takeNumber (2);
        REQUIRE (takeNumber (2) == 960); // ticks to a quarter note

        std::vector<Track> tracks;

        for (int i = 0; i < numTracks; ++i)
            tracks.push_back (readTrack());

        REQUIRE (place == bytes.getSize()); // and nothing after them
        return tracks;
    }

private:
    const juce::MemoryBlock& bytes;
    size_t place = 0;

    int take()
    {
        REQUIRE (place < bytes.getSize());
        return (juce::uint8) bytes[place++];
    }

    // A byte of what an event says, which has no eighth bit.
    int takeValue()
    {
        const auto value = take();
        REQUIRE (value < 0x80);
        return value;
    }

    int takeNumber (int numBytes)
    {
        auto number = 0;

        for (int i = 0; i < numBytes; ++i)
            number = (number << 8) | take();

        return number;
    }

    // How long until an event, or how long a text is: seven bits a byte, four bytes at most.
    int takeLength()
    {
        auto number = 0;

        for (int i = 0; i < 4; ++i)
        {
            const auto byte = take();
            number = (number << 7) | (byte & 0x7f);

            if (byte < 0x80)
                return number;
        }

        FAIL ("A number of more than four bytes");
        return number;
    }

    juce::String takeText (int length)
    {
        std::string text;

        for (int i = 0; i < length; ++i)
            text += (char) take();

        return juce::String::fromUTF8 (text.data(), (int) text.size());
    }

    Track readTrack()
    {
        REQUIRE (takeText (4) == "MTrk");
        const auto length = (size_t) takeNumber (4);
        const auto end = place + length;
        Track track;
        std::int64_t tick = 0;
        auto status = 0;

        while (track.end < 0)
        {
            tick += takeLength();
            const auto byte = take();

            if (byte == 0xff)
            {
                readMeta (track, tick);
                status = 0; // the next says its own again
                continue;
            }

            REQUIRE (byte < 0xf0);

            if (byte >= 0x80)
                status = byte;
            else
                --place;

            REQUIRE (status >= 0x80);
            track.events.emplace_back (tick, readEvent (status) + " ch" + juce::String ((status & 15) + 1));
        }

        REQUIRE (place == end);
        return track;
    }

    void readMeta (Track& track, std::int64_t tick)
    {
        const auto type = take();
        const auto length = takeLength();
        juce::String event;

        switch (type)
        {
            case 0x2f:
                REQUIRE (length == 0);
                track.end = tick;
                return;
            case 0x51:
                REQUIRE (length == 3);
                event << "tempo " << takeNumber (3);
                break;
            case 0x58:
                REQUIRE (length == 4);
                event << take() << "/" << (1 << take()) << ", " << take() << " clocks, " << take() << " in a quarter";
                break;
            case 1:
                event << "text " << takeText (length);
                break;
            case 3:
                REQUIRE ((tick == 0 && track.events.empty() && track.name.isEmpty())); // once, and before anything else
                track.name = takeText (length);
                return;
            case 6:
                event << "marker " << takeText (length);
                break;
            default:
                FAIL ("An event of another kind: ", type);
        }

        track.events.emplace_back (tick, event);
    }

    juce::String readEvent (int status)
    {
        const auto first = takeValue();

        switch (status >> 4)
        {
            case 8:
                REQUIRE (takeValue() == 64);
                return "off " + juce::String (first);
            case 9:
                return "on " + juce::String (first) + " v" + juce::String (takeValue());
            case 10:
                return "pressure on " + juce::String (first) + " " + juce::String (takeValue());
            case 11:
                return "cc" + juce::String (first) + " " + juce::String (takeValue());
            case 12:
                return "program " + juce::String (first);
            case 13:
                return "pressure " + juce::String (first);
            case 14:
                return "bend " + juce::String (first + (takeValue() << 7));
            default:
                FAIL ("No event of a channel");
                return {};
        }
    }
};

// A song that nothing plays, at 120 BPM in 4/4, with one track, and what its MIDI file holds.
struct Fixture
{
    Fixture() { phazite::setTrackName (song(), lead, "Lead"); }

    phazite::Song& song() const { return *made; }
    BeatRange getWhole() const { return { BeatPosition(), phazite::getSongEnd (song()) }; }

    TrackID addTrack (const juce::String& name) const
    {
        const auto track = phazite::insertTrack (song(), phazite::getTrackIDs (song()).back(), nullptr);
        phazite::setTrackName (song(), track, name);
        return track;
    }

    // A clip with one note, a beat long, where it starts.
    ClipID addClipWithNote (TrackID track, double start, int pitch) const
    {
        const auto clip = phazite::test::addMidiClip (song(), track, { at (start), at (start + 4.0) });
        phazite::test::addMidiNote (song(), clip, pitch, at (0.0), lasting (1.0));
        return clip;
    }

    phazite::MidiFileMade make (BeatRange range) const
    {
        return phazite::makeMidiFile (song(), "House Groove", phazite::getMidiFileTracks (song(), range), range);
    }

    std::vector<Track> write (BeatRange range) const { return FileReading (make (range).bytes).read(); }
    std::vector<Track> write() const { return write (getWhole()); }

    // The names of the tracks that a file of a part of the song, or of the whole, has.
    juce::String getTracks (BeatRange range) const
    {
        juce::StringArray names;

        for (const auto& track : phazite::getMidiFileTracks (song(), range))
            names.add (track.name);

        return names.joinIntoString (", ");
    }

    juce::String getTracks() const { return getTracks (getWhole()); }

    phazite::test::TemporaryFolder folder;
    const phazite::Song::Ptr made = phazite::createSong();
    const TrackID lead = phazite::getTrackIDs (*made).front();
};

// A clip's notes and controllers, each with all it is but a note's ID, in no order of their own: sorted.
juce::String describeContent (const phazite::Song& song, ClipID clip)
{
    const auto content = phazite::getClipNotesValue (song, clip);
    juce::StringArray all;

    for (const auto& note : content.notes)
        all.add (juce::String (note.pitch) + " at " + phazite::test::describeBeats (note.start.inBeats()) + " for "
                 + phazite::test::describeBeats (note.length.inBeats()) + " v" + juce::String (note.velocity) + " ch"
                 + juce::String (note.channel) + (note.muted ? " muted" : "") + (note.slide ? " slide" : "")
                 + (note.portamento ? " portamento" : ""));

    for (const auto& control : content.controls)
        all.add ("kind " + juce::String ((int) control.kind) + " number " + juce::String (control.number) + " at "
                 + phazite::test::describeBeats (control.beat) + " is " + juce::String (control.value) + " ch"
                 + juce::String (control.channel));

    all.sort (false);
    return all.joinIntoString ("; ");
}

// Every note of a clip muted, or none of them if they all are.
void muteNotes (phazite::Song& song, ClipID clip)
{
    std::vector<phazite::NoteRef> notes;

    for (const auto& note : phazite::getClipNotesValue (song, clip).notes)
        notes.push_back ({ clip, note.id });

    phazite::toggleNotesMuted (song, notes);
}

// The song's second at each tick, by the tempos in the file's first track.
double findSeconds (const Track& first, std::int64_t tick)
{
    auto microseconds = 0.0, length = 0.0;
    std::int64_t from = 0;

    for (const auto& [place, event] : first.events)
    {
        if (place >= tick)
            break;

        if (event.startsWith ("tempo "))
        {
            microseconds += length * (double) (place - from);
            length = event.fromFirstOccurrenceOf ("tempo ", false, false).getDoubleValue() / 960.0;
            from = place;
        }
    }

    return (microseconds + length * (double) (tick - from)) * 1.0e-6;
}
} // namespace

TEST_CASE ("A song's MIDI file has its tempo, its time signature and its sections first, and then a track for each that has notes")
{
    const Fixture s;
    const auto bass = s.addTrack ("Bass");
    s.addTrack ("Nothing");
    phazite::setTempo (s.song(), 97.5);
    phazite::insertSection (s.song(), at (0.0), { .name = "Intro", .length = lasting (8.0) });
    phazite::insertSection (s.song(), at (8.0),
                            { .name = juce::String::fromUTF8 ("Stra\xc3\x9f"
                                                              "e"),
                              .length = lasting (8.0) });

    const auto first = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (8.0) });
    phazite::test::addMidiNote (s.song(), first, 60, at (0.0), lasting (1.0));
    phazite::test::addMidiNote (s.song(), first, 64, at (1.5), lasting (0.25), 80);
    const auto second = phazite::test::addMidiClip (s.song(), bass, { at (8.0), at (16.0) });
    phazite::test::addMidiNote (s.song(), second, 36, at (7.0), lasting (1.0), 127);

    const auto tracks = s.write();
    REQUIRE (tracks.size() == 3);
    CHECK (tracks[0].name == "House Groove");
    CHECK (tracks[0].describe()
           == juce::String::fromUTF8 ("0: 4/4, 24 clocks, 8 in a quarter; 0: tempo 615385; 0: marker Intro; 7680: marker Stra\xc3\x9f"
                                      "e"));
    CHECK (tracks[0].end == 16 * 960);
    CHECK (tracks[1].name == "Lead");
    CHECK (tracks[1].describe() == "0: on 60 v100 ch1; 960: off 60 ch1; 1440: on 64 v80 ch1; 1680: off 64 ch1");
    CHECK (tracks[1].end == 16 * 960);
    CHECK (tracks[2].name == "Bass");
    CHECK (tracks[2].describe() == "14400: on 36 v127 ch1; 15360: off 36 ch1");
    CHECK (tracks[2].end == 16 * 960);
    CHECK (s.make (s.getWhole()).numNotes == 3);
}

TEST_CASE ("A clip written as a MIDI file and imported again holds the same notes and controllers")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (8.0), at (16.0) }, "Hook");
    const auto third = 1.0 / 3.0;
    phazite::addNote (s.song(), clip, 60, at (8.0), lasting (1.0), 1);
    phazite::addNote (s.song(), clip, 64, at (8.0), lasting (4.0), 127);
    phazite::addNote (s.song(), clip, 64, at (9.0), lasting (1.0), 64, 10); // the same pitch meanwhile on another channel
    phazite::addNote (s.song(), clip, 67, at (9.0 + third), lasting (third), 99);
    phazite::addNote (s.song(), clip, 67, at (9.0 + 2.0 * third), lasting (third), 98); // right after it
    phazite::addNote (s.song(), clip, 0, at (12.0), lasting (0.015625), 33, 16);
    phazite::addNote (s.song(), clip, 127, at (15.0), lasting (1.0), 77, 2);
    phazite::addControl (s.song(), clip, at (8.0), ControlKind::controller, 0, 1);
    phazite::addControl (s.song(), clip, at (8.0), ControlKind::programChange, 0, 42);
    phazite::addControl (s.song(), clip, at (8.5), ControlKind::controller, 64, 127);
    phazite::addControl (s.song(), clip, at (11.25), ControlKind::controller, 64, 0);
    phazite::addControl (s.song(), clip, at (9.0), ControlKind::pitchWheel, 0, 0);
    phazite::addControl (s.song(), clip, at (10.0), ControlKind::pitchWheel, 0, 16383);
    phazite::addControl (s.song(), clip, at (11.0), ControlKind::pitchWheel, 0, 8192);
    phazite::addControl (s.song(), clip, at (9.5), ControlKind::channelPressure, 0, 77, 10);
    phazite::addControl (s.song(), clip, at (10.5), ControlKind::aftertouch, 64, 55);

    const auto range = phazite::getClipRange (s.song(), clip);
    const auto made = phazite::makeMidiFile (s.song(), "Hook", { { "Hook", { clip } } }, range);
    const auto file = s.folder.folder.getChildFile ("Hook.mid");
    REQUIRE (file.replaceWithData (made.bytes.getData(), made.bytes.getSize()));

    const auto imported = phazite::importFile (s.song(), s.addTrack ("Again"), file, at (32.0));
    REQUIRE (imported.isValid());
    CHECK (describeContent (s.song(), imported) == describeContent (s.song(), clip));
    CHECK (phazite::getClipRange (s.song(), imported) == range.movedBy (lasting (24.0)));
    CHECK (phazite::getClipName (s.song(), imported) == "Hook");
    CHECK (made.numNotes == 7);
    CHECK (phazite::describeDifferences (made).isEmpty());
}

TEST_CASE ("What a MIDI file brings into a song goes out of it again: every kind of event, of any value, on every channel")
{
    const Fixture s;
    juce::Random random (20270101);
    juce::MidiMessageSequence events;
    constexpr auto length = 64 * 960;

    // On each channel ten pitches, each with notes that don't meet, and changes of every kind.
    for (int channel = 1; channel <= 16; ++channel)
    {
        for (int pitch = random.nextInt (12); pitch < 120; pitch += 12)
        {
            for (auto tick = random.nextInt (2000); tick < length - 2000;)
            {
                const auto end = tick + 15 + random.nextInt (1900); // at least a 64th of a beat, as the import keeps a note
                events.addEvent (juce::MidiMessage::noteOn (channel, pitch, (juce::uint8) (1 + random.nextInt (127))), tick);
                events.addEvent (juce::MidiMessage::noteOff (channel, pitch), end);
                tick = end + random.nextInt (3000);
            }
        }

        for (int i = 0; i < 200; ++i)
        {
            const auto tick = (double) random.nextInt (length);
            const auto number = random.nextInt (128), value = random.nextInt (128);
            events.addEvent (juce::MidiMessage::controllerEvent (channel, number, value), tick);
            events.addEvent (juce::MidiMessage::pitchWheel (channel, random.nextInt (16384)), tick);
            events.addEvent (juce::MidiMessage::channelPressureChange (channel, value), tick);
            events.addEvent (juce::MidiMessage::aftertouchChange (channel, number, value), tick);
            events.addEvent (juce::MidiMessage::programChange (channel, number), tick);
        }

        // Its pedals up at the end, where a file that leaves one down lets go of it.
        for (const auto pedal : { 64, 66, 69 })
            events.addEvent (juce::MidiMessage::controllerEvent (channel, pedal, 0), length - 1);
    }

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (960);
    midi.addTrack (events);
    juce::MemoryOutputStream bytes;
    REQUIRE (midi.writeTo (bytes));
    const auto file = s.folder.folder.getChildFile ("Everything.mid");
    REQUIRE (file.replaceWithData (bytes.getData(), bytes.getDataSize()));

    const auto clip = phazite::importFile (s.song(), s.lead, file, at (0.0));
    REQUIRE (clip.isValid());
    REQUIRE (phazite::getClipNotesValue (s.song(), clip).notes.size() > 2000);
    REQUIRE (phazite::getClipNotesValue (s.song(), clip).controls.size() == 16 * 1003);

    const auto made =
        phazite::makeMidiFile (s.song(), "Everything", { { "Everything", { clip } } }, phazite::getClipRange (s.song(), clip));
    REQUIRE (file.replaceWithData (made.bytes.getData(), made.bytes.getSize()));
    const auto again = phazite::importFile (s.song(), s.addTrack ("Again"), file, at (0.0));
    REQUIRE (again.isValid());

    // What differs first, rather than a CHECK of the two long texts, which would print them whole.
    const auto before = juce::StringArray::fromTokens (describeContent (s.song(), clip), ";", {});
    const auto after = juce::StringArray::fromTokens (describeContent (s.song(), again), ";", {});
    CHECK (after.size() == before.size());

    for (int i = 0; i < std::min (before.size(), after.size()); ++i)
        REQUIRE (after[i] == before[i]);
}

TEST_CASE ("A MIDI file has the notes as the song plays them: cut to their clips, and each pitch of a channel once at a time")
{
    const Fixture s;

    // A clip cut at both ends: a note that is over before it, one that starts before it, one in it, and one that ends after it.
    const auto cut = phazite::test::addMidiClip (s.song(), s.lead, { at (2.0), at (8.0) });
    phazite::addNote (s.song(), cut, 55, at (2.0), lasting (1.0), 100);
    phazite::addNote (s.song(), cut, 48, at (3.0), lasting (2.0), 100);
    phazite::addNote (s.song(), cut, 59, at (5.0), lasting (1.0), 100);
    phazite::addNote (s.song(), cut, 52, at (7.0), lasting (1.0), 100);
    phazite::addControl (s.song(), cut, at (3.5), ControlKind::controller, 2, 20);
    phazite::addControl (s.song(), cut, at (5.0), ControlKind::controller, 1, 10);
    phazite::trimClipStart (s.song(), cut, at (4.0));
    phazite::trimClipEnd (s.song(), cut, at (7.5));
    CHECK (s.write()[1].describe()
           == "3840: on 48 v100 ch1; 4800: off 48 ch1; 4800: cc1 10 ch1; 4800: on 59 v100 ch1; 5760: off 59 ch1; 6720: on 52 v100 ch1; "
              "7200: off 52 ch1");

    // Two of one pitch: the second ends the first. On another channel it doesn't.
    const auto other = phazite::test::addMidiClip (s.song(), s.lead, { at (16.0), at (20.0) });
    phazite::addNote (s.song(), other, 60, at (16.0), lasting (4.0), 100);
    const auto second = phazite::addNote (s.song(), other, 60, at (17.0), lasting (1.0), 90);
    phazite::addNote (s.song(), other, 60, at (17.0), lasting (1.0), 80, 2);
    const auto part = s.write ({ at (16.0), at (20.0) });
    CHECK (part[1].describe()
           == "0: cc1 10 ch1; 0: on 60 v100 ch1; 960: off 60 ch1; 960: on 60 v90 ch1; 960: on 60 v80 ch2; 1920: off 60 ch1; 1920: off "
              "60 ch2");

    // A muted note isn't in it, nor ends another, and a clip's muted notes alone make no track of it.
    phazite::toggleNotesMuted (s.song(), { second });
    CHECK (s.write ({ at (16.0), at (20.0) })[1].describe()
           == "0: cc1 10 ch1; 0: on 60 v100 ch1; 960: on 60 v80 ch2; 1920: off 60 ch2; 3840: off 60 ch1");
    muteNotes (s.song(), other);
    CHECK (s.getTracks ({ at (16.0), at (20.0) }).isEmpty());
    CHECK (s.getTracks() == "Lead");
}

TEST_CASE ("A MIDI file of a part of the song starts with what sounds and is set there, and lets go of all of it at the part's end")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (16.0) });
    phazite::addNote (s.song(), clip, 48, at (0.0), lasting (6.0), 100);
    phazite::addNote (s.song(), clip, 60, at (2.0), lasting (2.0), 90); // over where the part starts
    phazite::addNote (s.song(), clip, 64, at (4.0), lasting (1.0), 80);
    phazite::addNote (s.song(), clip, 67, at (7.0), lasting (5.0), 70);
    phazite::addNote (s.song(), clip, 72, at (8.0), lasting (1.0), 60); // starts where it ends
    phazite::addControl (s.song(), clip, at (1.0), ControlKind::controller, 1, 10);
    phazite::addControl (s.song(), clip, at (3.0), ControlKind::controller, 1, 20);
    phazite::addControl (s.song(), clip, at (3.5), ControlKind::controller, 64, 127);
    phazite::addControl (s.song(), clip, at (2.0), ControlKind::pitchWheel, 0, 10000);
    phazite::addControl (s.song(), clip, at (1.0), ControlKind::controller, 7, 50);
    phazite::addControl (s.song(), clip, at (4.0), ControlKind::controller, 7, 99); // set anew right there
    phazite::addControl (s.song(), clip, at (9.0), ControlKind::controller, 11, 99);
    phazite::addControl (s.song(), clip, at (2.0), ControlKind::aftertouch, 48, 55);
    phazite::addControl (s.song(), clip, at (3.0), ControlKind::aftertouch, 60, 44); // of a key that is up by then

    const auto tracks = s.write ({ at (4.0), at (8.0) });
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[1].describe()
           == "0: bend 10000 ch1; 0: cc1 20 ch1; 0: cc64 127 ch1; 0: on 48 v100 ch1; 0: pressure on 48 55 ch1; 0: cc7 99 ch1; "
              "0: on 64 v80 ch1; 960: off 64 ch1; 1920: off 48 ch1; 2880: on 67 v70 ch1; 3840: off 67 ch1; 3840: cc64 0 ch1");
    CHECK (tracks[1].end == 4 * 960);
    CHECK (tracks[0].end == 4 * 960);
    CHECK (s.make ({ at (4.0), at (8.0) }).numNotes == 3);
}

TEST_CASE ("What was set before a part of the song is set again in the order it was, for the notes that sound there alone")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (16.0) });

    // A program chosen after its bank, whose number is higher; the modulation turned up after a reset of all controllers; a
    // parameter's value after its number, which has the higher controller.
    phazite::addControl (s.song(), clip, at (0.0), ControlKind::controller, 121, 0);
    phazite::addControl (s.song(), clip, at (0.25), ControlKind::controller, 32, 3);
    phazite::addControl (s.song(), clip, at (0.25), ControlKind::programChange, 0, 42);
    phazite::addControl (s.song(), clip, at (0.5), ControlKind::controller, 1, 64);
    phazite::addControl (s.song(), clip, at (0.75), ControlKind::controller, 101, 0);
    phazite::addControl (s.song(), clip, at (0.75), ControlKind::controller, 100, 0);
    phazite::addControl (s.song(), clip, at (0.75), ControlKind::controller, 6, 12);

    // A key pressed hard, let go, and played again without.
    phazite::addNote (s.song(), clip, 60, at (1.0), lasting (1.0), 100);
    phazite::addControl (s.song(), clip, at (1.5), ControlKind::aftertouch, 60, 99);
    phazite::addNote (s.song(), clip, 60, at (3.0), lasting (2.0), 90);

    CHECK (s.write ({ at (4.0), at (8.0) })[1].describe()
           == "0: cc121 0 ch1; 0: cc32 3 ch1; 0: program 42 ch1; 0: cc1 64 ch1; 0: cc101 0 ch1; 0: cc100 0 ch1; 0: cc6 12 ch1; "
              "0: on 60 v90 ch1; 960: off 60 ch1");
}

namespace
{
// A clip with a note, among controllers that set an instrument's parameters: one chosen by the two parts of its number, and
// then its value, or a step up or down.
struct Parameters
{
    Parameters() { phazite::addNote (s.song(), clip, 60, at (4.0), lasting (1.0), 100); }

    void set (double beat, std::initializer_list<std::pair<int, int>> controllers, int channel = 1)
    {
        for (const auto& [number, value] : controllers)
            phazite::addControl (s.song(), clip, at (beat), ControlKind::controller, number, value, channel);
    }

    // What a file of the song from where the note starts has of it.
    juce::String make() const
    {
        const auto tracks = s.write ({ at (4.0), at (8.0) });
        REQUIRE (tracks.size() == 2);
        return tracks[1].describe();
    }

    Fixture s;
    phazite::ClipID clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (16.0) });
};

// What an instrument holds of it all in the end: each parameter's value, on its channel, and what is chosen now.
juce::String playControllers (const juce::String& events)
{
    std::map<juce::String, int> values;
    std::map<juce::String, std::pair<juce::String, juce::String>> chosen;

    for (const auto& event : juce::StringArray::fromTokens (events, ";", {}))
    {
        const auto words = juce::StringArray::fromTokens (event.trim(), " ", {});

        if (words.size() != 4 || ! words[1].startsWith ("cc"))
            continue;

        const auto number = words[1].substring (2).getIntValue(), value = words[2].getIntValue();
        const auto& channel = words[3];
        auto& [high, low] = chosen[channel];
        const auto parameter = channel + " " + high + " " + low + " ";

        if (number == 101 || number == 99)
            high = words[1] + "=" + words[2];
        else if (number == 100 || number == 98)
            low = words[1] + "=" + words[2];
        else if (number == 96 || number == 97)
            values[parameter + "cc6"] += number == 96 ? 1 : -1;
        else if (number == 6 || number == 38)
            values[parameter + words[1]] = value;
        else
            values[channel + " " + words[1]] = value;
    }

    juce::StringArray held;

    for (const auto& [what, value] : values)
        held.add (what + ": " + juce::String (value));

    for (const auto& [channel, parameter] : chosen)
        held.add (channel + " on " + parameter.first + " " + parameter.second);

    return held.joinIntoString ("; ");
}
} // namespace

TEST_CASE ("A parameter's value set before a part of the song is set again on that parameter, though another or none was chosen since")
{
    // As programs write a bend's range: the parameter chosen, its value, and no parameter chosen after it, so that a stray
    // value changes nothing.
    Parameters p;
    p.set (0.0, { { 101, 0 }, { 100, 0 }, { 6, 2 }, { 38, 0 }, { 101, 127 }, { 100, 127 } });
    p.set (0.5, { { 7, 90 } });
    p.set (1.0, { { 101, 0 }, { 100, 1 }, { 6, 64 }, { 101, 127 }, { 100, 127 } }); // the fine tuning
    p.set (1.5, { { 99, 1 }, { 98, 8 }, { 6, 70 } }, 2);                            // another channel's, of its maker's own
    p.set (2.0, { { 101, 0 }, { 100, 0 }, { 6, 12 }, { 38, 0 }, { 101, 127 }, { 100, 127 } });
    p.set (3.0, { { 7, 99 } });
    const auto made = p.make();
    CHECK (playControllers (made)
           == "ch1 cc101=0 cc100=0 cc38: 0; ch1 cc101=0 cc100=0 cc6: 12; ch1 cc101=0 cc100=1 cc6: 64; ch1 cc7: 99; "
              "ch2 cc99=1 cc98=8 cc6: 70; ch1 on cc101=127 cc100=127; ch2 on cc99=1 cc98=8");
    CHECK (made.endsWith ("0: on 60 v100 ch1; 960: off 60 ch1"));
}

TEST_CASE ("A parameter chosen before a part of the song is the one that a value right at the part's start sets, and every step counts")
{
    // Chosen before the part, its value right where it starts, and none chosen after that.
    Parameters p;
    p.set (3.0, { { 101, 0 }, { 100, 0 } });
    p.set (4.0, { { 6, 12 }, { 101, 127 }, { 100, 127 } });
    CHECK (playControllers (p.make()) == "ch1 cc101=0 cc100=0 cc6: 12; ch1 on cc101=127 cc100=127");

    // A value, and then two steps up and one down.
    Parameters steps;
    steps.set (0.0, { { 101, 0 }, { 100, 0 }, { 6, 2 } });

    for (const auto& [beat, number] : { std::pair (1.0, 96), std::pair (2.0, 96), std::pair (3.0, 97) })
        steps.set (beat, { { number, 0 } });

    CHECK (playControllers (steps.make()) == "ch1 cc101=0 cc100=0 cc6: 3; ch1 on cc101=0 cc100=0");

    // Half of a number chosen, and a value without any.
    Parameters half;
    half.set (0.0, { { 6, 7 } });
    half.set (1.0, { { 101, 0 }, { 6, 5 } });
    half.set (1.0, { { 6, 9 } }, 2);
    CHECK (half.make() == juce::String ("0: cc6 7 ch1; 0: cc101 0 ch1; 0: cc6 5 ch1; 0: cc6 9 ch2; 0: on 60 v100 ch1; 960: off 60 ch1"));
}

TEST_CASE ("What was set before a part of the song is set again on each channel as it was there, and of several programs the last")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (16.0) });
    phazite::addControl (s.song(), clip, at (0.0), ControlKind::programChange, 0, 5);
    phazite::addControl (s.song(), clip, at (0.5), ControlKind::programChange, 0, 7, 2);
    phazite::addControl (s.song(), clip, at (1.0), ControlKind::controller, 1, 10);
    phazite::addControl (s.song(), clip, at (1.5), ControlKind::controller, 1, 20, 2);
    phazite::addControl (s.song(), clip, at (2.0), ControlKind::pitchWheel, 0, 9000, 2);
    phazite::addControl (s.song(), clip, at (2.5), ControlKind::programChange, 0, 6);
    phazite::addNote (s.song(), clip, 60, at (4.0), lasting (1.0), 100);
    CHECK (s.write ({ at (4.0), at (8.0) })[1].describe()
           == "0: program 7 ch2; 0: cc1 10 ch1; 0: cc1 20 ch2; 0: bend 9000 ch2; 0: program 6 ch1; 0: on 60 v100 ch1; 960: off 60 ch1");
}

TEST_CASE ("A MIDI file keeps the order of what happens at one tick: a pedal pressed just before a note ends holds it")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (4.0) });
    const auto less = 1.0 / 5000.0; // than half a tick
    phazite::addNote (s.song(), clip, 60, at (0.0), lasting (1.0), 100);
    phazite::addControl (s.song(), clip, at (1.0 - less), ControlKind::controller, 64, 127);
    phazite::addNote (s.song(), clip, 62, at (1.0 + less), lasting (1.0), 100);
    CHECK (s.write()[1].describe()
           == "0: on 60 v100 ch1; 960: cc64 127 ch1; 960: off 60 ch1; 960: on 62 v100 ch1; 1920: off 62 ch1; 3840: cc64 0 ch1");
}

TEST_CASE ("What a part of the song cuts of a note to less than half a tick isn't in its MIDI file")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (16.0) });
    const auto less = 1.0 / 5000.0;
    phazite::addNote (s.song(), clip, 60, at (0.0), lasting (4.0 + less), 100);
    phazite::addNote (s.song(), clip, 62, at (8.0 - less), lasting (4.0), 100);
    const BeatRange part (at (4.0), at (8.0));
    CHECK (s.getTracks (part).isEmpty());
    CHECK (s.write (part).size() == 1);

    phazite::addNote (s.song(), clip, 64, at (5.0), lasting (1.0), 100);
    CHECK (s.getTracks (part) == "Lead");
    CHECK (s.write (part)[1].describe() == "960: on 64 v100 ch1; 1920: off 64 ch1");
    CHECK (s.make (part).numNotes == 1);
}

TEST_CASE ("A MIDI file's tempos put every note where the song has it, through jumps and ramps")
{
    const Fixture s;
    s.addClipWithNote (s.lead, 0.0, 60);
    s.addClipWithNote (s.lead, 76.0, 60);
    phazite::setTempo (s.song(), 133.7);
    phazite::setTempoCurve (s.song(), phazite::addTempoChange (s.song(), at (4.0), 120.0), 0.0f);   // a straight ramp from here
    phazite::setTempoCurve (s.song(), phazite::addTempoChange (s.song(), at (12.1), 180.0), 1.0f);  // held, then a jump
    phazite::setTempoCurve (s.song(), phazite::addTempoChange (s.song(), at (16.0), 90.0), 0.5f);   // bent
    phazite::setTempoCurve (s.song(), phazite::addTempoChange (s.song(), at (24.0), 200.0), -1.0f); // a jump at once
    phazite::setTempoCurve (s.song(), phazite::addTempoChange (s.song(), at (32.0), 60.0), -0.7f);
    phazite::setTempoCurve (s.song(), phazite::addTempoChange (s.song(), at (64.0), 300.0), 1.0f);
    phazite::addTempoChange (s.song(), at (70.0), 20.0);

    const auto check = [&s] (double start, double end)
    {
        CAPTURE (start);
        const auto tracks = s.write ({ at (start), at (end) });
        const auto began = phazite::toSeconds (s.song(), at (start));
        auto furthest = 0.0;

        for (auto beat = start; beat <= end; beat += 0.0625)
        {
            const auto inFile = findSeconds (tracks[0], std::llround ((beat - start) * 960.0));
            furthest = std::max (furthest, std::abs (inFile - (phazite::toSeconds (s.song(), at (beat)) - began)));
        }

        CHECK (furthest < 0.0005);
        return tracks[0].describe();
    };

    const auto whole = check (0.0, 80.0);
    CHECK (whole.startsWith ("0: 4/4, 24 clocks, 8 in a quarter; 0: tempo 448766; 3840: tempo 49")); // the ramp's first step
    CHECK (whole.contains ("; 11616: tempo 333333; 15360: tempo "));                                 // at beat 12.1, held to 16
    CHECK (whole.contains ("; 23040: tempo 1000000; 30720: tempo "));                                // at once at 24, held to 32
    CHECK (whole.endsWith ("; 61440: tempo 200000; 67200: tempo 3000000"));
    check (6.0, 20.0);   // from within a ramp into another
    check (30.5, 64.0);  // from where a tempo holds
    check (12.1, 12.35); // a beat's quarter
}

TEST_CASE ("A tempo that ramps slowly through a long song is in its MIDI file in long steps, on time all the same")
{
    struct Ramp
    {
        double from, to;
        float curve;
        double within; // seconds
    };

    // The second one hardly moves: its steps' tempos are all rounded the same way for hundreds of beats, which would add up if
    // each step didn't start from where the ones before it ended.
    for (const auto& ramp : { Ramp { 60.0, 240.0, 0.0f, 0.0005 }, Ramp { 130.0, 130.01, 0.97f, 0.00005 } })
    {
        CAPTURE (ramp.from);
        const Fixture s;
        s.addClipWithNote (s.lead, 0.0, 60);
        s.addClipWithNote (s.lead, 7996.0, 60);
        phazite::setTempo (s.song(), ramp.from);
        phazite::setTempoCurve (s.song(), 0, ramp.curve);
        phazite::addTempoChange (s.song(), at (8000.0), ramp.to);

        const auto tracks = s.write();
        CHECK (tracks[0].events.size() < 4000); // two beats each or more
        auto furthest = 0.0;

        for (auto beat = 0.0; beat <= 8000.0; beat += 0.5)
            furthest = std::max (
                furthest, std::abs (findSeconds (tracks[0], std::llround (beat * 960.0)) - phazite::toSeconds (s.song(), at (beat))));

        CHECK (furthest < ramp.within);
    }
}

TEST_CASE ("A MIDI file of a part of the song has a marker for each section that starts in it and has a name")
{
    const Fixture s;
    s.addClipWithNote (s.lead, 0.0, 60);
    s.addClipWithNote (s.lead, 28.0, 60);
    auto start = 0.0;

    for (const auto* name : { "Intro", "Verse", "", "Outro" })
    {
        phazite::insertSection (s.song(), at (start), { .name = name, .length = lasting (8.0) });
        start += 8.0;
    }

    const auto getMarkers = [&s] (double from, double to)
    {
        juce::StringArray all;
        const auto tracks = s.write ({ at (from), at (to) });

        for (const auto& [tick, event] : tracks[0].events)
            if (event.startsWith ("marker"))
                all.add (juce::String (tick) + ": " + event);

        return all.joinIntoString ("; ");
    };

    CHECK (getMarkers (0.0, 32.0) == "0: marker Intro; 7680: marker Verse; 23040: marker Outro");
    CHECK (getMarkers (8.0, 24.0) == "0: marker Verse");      // not the one that starts where it ends
    CHECK (getMarkers (10.0, 28.0) == "13440: marker Outro"); // nor one it starts in the middle of
}

TEST_CASE ("A MIDI file says the time signatures as MIDI does, a part's first the one that holds where it starts")
{
    const Fixture s;
    s.addClipWithNote (s.lead, 0.0, 60);
    s.addClipWithNote (s.lead, 40.0, 60);
    phazite::setTimeSignatureAt (s.song(), at (0.0), { 3, 4 });
    phazite::addTimeSignatureChange (s.song(), at (12.0), { 7, 8 });
    phazite::addTimeSignatureChange (s.song(), at (19.0), { 5, 16 });
    phazite::addTimeSignatureChange (s.song(), at (24.0), { 2, 2 });

    const auto getSignatures = [&s] (double start, double end)
    {
        juce::StringArray all;
        const auto tracks = s.write ({ at (start), at (end) });

        for (const auto& [tick, event] : tracks[0].events)
            if (event.contains ("clocks"))
                all.add (juce::String (tick) + ": " + event.upToFirstOccurrenceOf (" clocks", false, false));

        return all.joinIntoString ("; ");
    };

    CHECK (getSignatures (0.0, 44.0) == "0: 3/4, 24; 11520: 7/8, 12; 18240: 5/16, 6; 23040: 2/2, 48");
    CHECK (getSignatures (13.0, 24.0) == "0: 7/8, 12; 5760: 5/16, 6");
    CHECK (getSignatures (24.0, 28.0) == "0: 2/2, 48");
    CHECK (getSignatures (19.0 - 1.0 / 5000.0, 20.0) == "0: 5/16, 6"); // one that is on the first tick
}

TEST_CASE ("A MIDI file has the tracks that are heard and have notes there, in the song's order")
{
    struct Case
    {
        const char* name;
        std::function<void (const Fixture&, const std::vector<TrackID>&)> change;
        const char* tracks;
    };

    const std::vector<Case> cases {
        { "as it is", [] (const Fixture&, const std::vector<TrackID>&) {}, "Lead, Bass, Keys" },
        { "one muted", [] (const Fixture& s, const auto& tracks) { phazite::setTrackMuted (s.song(), tracks[1], true); }, "Lead, Keys" },
        { "one in a muted folder", [] (const Fixture& s, const auto& tracks)
          { phazite::setTrackMuted (s.song(), phazite::groupIntoFolder (s.song(), { tracks[1], tracks[2] }, nullptr), true); }, "Lead" },
        { "one soloed", [] (const Fixture& s, const auto& tracks) { phazite::setTrackSoloed (s.song(), tracks[2], true); }, "Keys" },
        { "one that carries the sound of a soloed one",
          [] (const Fixture& s, const auto& tracks)
          {
              REQUIRE (phazite::addSend (s.song(), tracks[2], tracks[0], false).isValid());
              phazite::setTrackSoloed (s.song(), tracks[2], true);
          },
          "Keys" },
        { "a muted clip", [] (const Fixture& s, const auto& tracks)
          { phazite::toggleClipsMuted (s.song(), phazite::getClips (s.song(), tracks[0])); }, "Bass, Keys" },
        { "one moved to the top", [] (const Fixture& s, const auto& tracks)
          { phazite::moveTracksTo (s.song(), { tracks[2] }, tracks[0], phazite::TrackDrop::before); }, "Keys, Lead, Bass" },
    };

    for (const auto& each : cases)
    {
        const std::string name = each.name;
        CAPTURE (name);
        const Fixture s;
        const std::vector<TrackID> tracks { s.lead, s.addTrack ("Bass"), s.addTrack ("Keys") };

        for (size_t i = 0; i < tracks.size(); ++i)
            s.addClipWithNote (tracks[i], 4.0 * (double) i, 60);

        each.change (s, tracks);
        CHECK (s.getTracks() == each.tracks);
    }

    // A muted clip's notes aren't among those of another on its track.
    {
        const Fixture s;
        s.addClipWithNote (s.lead, 0.0, 60);
        phazite::toggleClipsMuted (s.song(), { s.addClipWithNote (s.lead, 4.0, 67) });
        CHECK (s.write ({ at (0.0), at (8.0) })[1].describe() == "0: on 60 v100 ch1; 960: off 60 ch1");
    }

    // And those whose notes are in the part alone; none of them, none.
    const Fixture s;
    s.addClipWithNote (s.lead, 0.0, 60);
    s.addClipWithNote (s.addTrack ("Bass"), 4.0, 60);
    CHECK (s.getTracks ({ at (0.0), at (4.0) }) == "Lead");
    CHECK (s.getTracks ({ at (0.5), at (4.5) }) == "Lead, Bass");
    CHECK (s.getTracks ({ at (1.0), at (4.0) }).isEmpty());
    CHECK (s.write ({ at (1.0), at (4.0) }).size() == 1); // the first track all the same
}

TEST_CASE ("A MIDI file's notes of clips named alone are there though their clips, their track or the rest of the song is silent")
{
    const Fixture s;
    const auto clip = s.addClipWithNote (s.lead, 8.0, 60);
    const auto other = s.addClipWithNote (s.lead, 12.0, 62);
    s.addClipWithNote (s.lead, 16.0, 64);
    phazite::toggleClipsMuted (s.song(), { clip });
    phazite::setTrackMuted (s.song(), s.lead, true);

    const BeatRange range (at (8.0), at (16.0));
    const auto made = phazite::makeMidiFile (s.song(), "Two", { { "Lead", { clip, other } } }, range);
    const auto tracks = FileReading (made.bytes).read();
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[1].describe() == "0: on 60 v100 ch1; 960: off 60 ch1; 3840: on 62 v100 ch1; 4800: off 62 ch1");

    // And a clip that is gone is none.
    CHECK (phazite::makeMidiFile (s.song(), "Gone", { { "Lead", { ClipID::fromRaw (999999) } } }, range).numNotes == 0);
}

TEST_CASE ("A MIDI file leaves out slide notes and has portamento notes as plain ones, and says so")
{
    const Fixture s;
    const auto clip = phazite::test::addMidiClip (s.song(), s.lead, { at (0.0), at (16.0) });
    const auto describe = [&s] (double start, double end)
    { return phazite::describeDifferences (s.make ({ at (start), at (end) })).joinIntoString (" "); };

    phazite::addNote (s.song(), clip, 60, at (0.0), lasting (4.0), 100);
    CHECK (describe (0.0, 16.0).isEmpty());

    phazite::toggleNotesSlide (s.song(), { phazite::addNote (s.song(), clip, 67, at (1.0), lasting (0.5), 100) });
    CHECK (describe (0.0, 16.0) == "A slide note was left out: MIDI files have no notes like it.");
    CHECK (s.write()[1].describe() == "0: on 60 v100 ch1; 3840: off 60 ch1");
    CHECK (describe (2.0, 16.0).isEmpty()); // it is over there

    phazite::toggleNotesPortamento (s.song(), { phazite::addNote (s.song(), clip, 64, at (4.0), lasting (1.0), 90) });
    CHECK (describe (2.0, 16.0) == "A portamento note was written as a plain note: MIDI files have no notes like it.");
    CHECK (s.write()[1].describe() == "0: on 60 v100 ch1; 3840: off 60 ch1; 3840: on 64 v90 ch1; 4800: off 64 ch1");
    CHECK (describe (4.5, 16.0) == describe (2.0, 16.0)); // it sounds on there

    // A track with nothing but slide notes has none to write, and is none of the file's.
    const auto slides = s.addTrack ("Slides");
    const auto alone = phazite::test::addMidiClip (s.song(), slides, { at (8.0), at (12.0) });
    phazite::toggleNotesSlide (s.song(), { phazite::addNote (s.song(), alone, 60, at (8.0), lasting (1.0), 100) });
    CHECK (s.getTracks() == "Lead");

    phazite::toggleNotesSlide (s.song(), { phazite::addNote (s.song(), clip, 72, at (4.25), lasting (0.5), 100) });
    phazite::toggleNotesPortamento (s.song(), { phazite::addNote (s.song(), clip, 65, at (5.0), lasting (1.0), 90) });
    CHECK (describe (0.0, 16.0)
           == "2 slide notes were left out: MIDI files have no notes like them. 2 portamento notes were written as plain notes: MIDI files "
              "have no notes like them.");

    // Muted ones would play nothing in the song either.
    muteNotes (s.song(), clip);
    CHECK (describe (0.0, 16.0).isEmpty());
}

TEST_CASE ("A MIDI file reaches a note that is days into the song")
{
    // 400,000 beats are 384,000,000 ticks, more than the number before an event can say (2^28 - 1): an empty text is halfway.
    const Fixture s;
    s.addClipWithNote (s.lead, 400000.0, 60);
    const auto tracks = s.write();
    CHECK (tracks[0].end == 400004LL * 960);
    CHECK (tracks[1].describe() == "268435455: text ; 384000000: on 60 v100 ch1; 384000960: off 60 ch1");
    CHECK (tracks[1].end == 400004LL * 960);

    const auto file = s.folder.folder.getChildFile ("Late.mid");
    const auto made = s.make (s.getWhole());
    REQUIRE (file.replaceWithData (made.bytes.getData(), made.bytes.getSize()));
    const auto clip = phazite::importFile (s.song(), s.addTrack ("Again"), file, at (0.0));
    REQUIRE (clip.isValid());
    CHECK (phazite::getClipNotes (s.song(), clip).front().start == at (400000.0));
}
