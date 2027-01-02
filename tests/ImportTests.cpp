// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "UndoCheck.h"
#include "song/arrangement/internal/AudioClips.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Import.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/WholeFile.h"
#include "song/base/internal/Schema.h"
#include "song/base/internal/WholeState.h"
#include "song/commands/internal/Undo.h"
#include "song/notes/internal/Notes.h"
#include "song/project/internal/Project.h"
#include "song/transport/internal/Tempo.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace
{
phazite::BeatPosition beats (double b)
{
    return phazite::BeatPosition::fromBeats (b);
}

// A folder in the temp directory that is deleted again at the end of the test.
struct TemporaryFolder
{
    TemporaryFolder() { folder.createDirectory(); }
    ~TemporaryFolder() { folder.deleteRecursively(); }

    const juce::File folder =
        juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("PhaziteImportTests", {}, false);
};

// A short WAV file of silence, some samples long.
void writeWav (const juce::File& file, int numSamples)
{
    juce::AudioBuffer<float> buffer (1, numSamples);
    buffer.clear();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

    if (auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (16)))
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
}

// A MIDI file with one middle C, a beat long.
void writeMidi (const juce::File& file)
{
    juce::MidiMessageSequence sequence;
    sequence.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0.0);
    sequence.addEvent (juce::MidiMessage::noteOff (1, 60), 960.0);

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (960);
    midi.addTrack (sequence);

    file.deleteFile();
    juce::FileOutputStream stream (file);
    REQUIRE (midi.writeTo (stream));
}

std::unique_ptr<phazite::Project> createProject (const juce::File& folder)
{
    juce::String error;
    auto project = phazite::Project::create (folder, "Import", error);
    INFO (error.toStdString());
    REQUIRE (project != nullptr);
    phazite::ensureTracks (project->getSong(), 1);
    return project;
}
} // namespace

TEST_CASE ("Files are imported by kind: audio, MIDI, or nothing; a capture is known, for the Amp, and is no clip")
{
    CHECK (phazite::getFileKind (juce::File::getCurrentWorkingDirectory().getChildFile ("Kick.wav")) == phazite::FileKind::audio);
    CHECK (phazite::getFileKind (juce::File::getCurrentWorkingDirectory().getChildFile ("Song.mid")) == phazite::FileKind::midi);
    CHECK (phazite::getFileKind (juce::File::getCurrentWorkingDirectory().getChildFile ("Plexi.nam")) == phazite::FileKind::capture);
    CHECK (phazite::getFileKind (juce::File::getCurrentWorkingDirectory().getChildFile ("Notes.txt")) == phazite::FileKind::other);
}

TEST_CASE ("Imported audio is copied into the project once, and keeps working after reopening")
{
    TemporaryFolder temp;
    const auto outside = temp.folder.getChildFile ("Samples");
    outside.createDirectory();
    const auto kick = outside.getChildFile ("Kick.wav");
    writeWav (kick, 22050); // half a second

    auto project = createProject (temp.folder);
    auto& song = project->getSong();
    const auto track = phazite::getTrackIDs (song).front();

    const auto clip = phazite::importFile (song, track, kick, beats (4.0));
    REQUIRE (clip.isValid());
    const auto value = phazite::getClipValue (song, clip);
    REQUIRE (value.has_value());
    REQUIRE (value->isAudio());
    CHECK (value->name == juce::String ("Kick"));
    CHECK (phazite::getClipRange (song, clip).getStart().inBeats() == doctest::Approx (4.0));
    const auto played = phazite::getPlayedPosition (song, clip);
    CHECK (played.end - played.start == doctest::Approx (0.5));
    CHECK (phazite::getClipFile (song, clip) == project->getAudioFolder().getChildFile ("Kick.wav"));

    // The project stores where the audio is relative to itself, so it can move.
    CHECK_FALSE (juce::File::isAbsolutePath (value->sound.file));

    // The same file again uses the same copy; another file of that name gets a name of its own.
    CHECK (phazite::copyIntoProject (song, kick) == project->getAudioFolder().getChildFile ("Kick.wav"));
    const auto otherKick = temp.folder.getChildFile ("Kick.wav");
    writeWav (otherKick, 1000);
    const auto otherCopy = phazite::copyIntoProject (song, otherKick);
    CHECK (otherCopy.isAChildOf (project->getAudioFolder()));
    CHECK (otherCopy.getFileName() != juce::String ("Kick.wav"));

    // A file in the project already isn't copied again.
    CHECK (phazite::copyIntoProject (song, otherCopy) == otherCopy);

    // One whose name begins with "~" goes into the project too, as does another of that name: on Linux and macOS such a name
    // is a user's home folder to juce::File (known bug 315).
    const auto tilde = phazite::getFileIn (outside, "~Snare.wav");
    writeWav (tilde, 2000);
    CHECK (phazite::copyIntoProject (song, tilde) == phazite::getFileIn (project->getAudioFolder(), "~Snare.wav"));
    const auto otherTilde = phazite::getFileIn (temp.folder, "~Snare.wav");
    writeWav (otherTilde, 1000);
    const auto tildeCopy = phazite::copyIntoProject (song, otherTilde);
    CHECK (tildeCopy.getParentDirectory() == project->getAudioFolder());
    CHECK (tildeCopy.getFileName() != juce::String ("~Snare.wav"));

    REQUIRE (project->save().wasOk());
    const auto file = project->getFile();
    project = nullptr;

    juce::String error;
    auto reopened = phazite::Project::open (file, false, error);
    REQUIRE (reopened != nullptr);
    const auto& reopenedSong = reopened->getSong();
    const auto clips = phazite::getClips (reopenedSong, phazite::getTrackIDs (reopenedSong).front());
    REQUIRE (clips.size() == 1);
    REQUIRE (phazite::isAudioClip (reopenedSong, clips.front()));
    CHECK (phazite::getClipFile (reopenedSong, clips.front()).existsAsFile());
}

#if JUCE_WINDOWS
TEST_CASE ("Audio imported into a project on a network path is read from there: its clip has the file's length")
{
    // A project's folder on a share ("\\server\share\Song") names its own audio from there; a path that starts with two
    // backslashes is one Windows reads as a network path. "\\?\" and a local folder is such a path that needs no share,
    // nor an administrator's rights (as "\\localhost\C$\..." does).
    TemporaryFolder temp;
    const auto local = temp.folder.getChildFile ("Song");
    REQUIRE (local.createDirectory().wasOk());
    const juce::File folder ("\\\\?\\" + local.getFullPathName());
    REQUIRE (folder.isDirectory());

    const auto kick = temp.folder.getChildFile ("Kick.wav");
    writeWav (kick, 22050); // half a second

    auto project = createProject (folder);
    auto& song = project->getSong();
    REQUIRE (project->getAudioFolder().getFullPathName().startsWith ("\\\\?\\"));

    const auto clip = phazite::importFile (song, phazite::getTrackIDs (song).front(), kick, beats (0.0));
    REQUIRE (clip.isValid());
    CHECK (phazite::getClipFile (song, clip) == project->getAudioFolder().getChildFile ("Kick.wav"));
    const auto played = phazite::getPlayedPosition (song, clip);
    CHECK (played.end - played.start == doctest::Approx (0.5));
}
#endif

TEST_CASE ("A MIDI file becomes a MIDI clip where it is dropped")
{
    TemporaryFolder temp;
    const auto midiFile = temp.folder.getChildFile ("Chords.mid");
    writeMidi (midiFile);

    auto project = createProject (temp.folder.getChildFile ("Projects"));
    auto& song = project->getSong();
    const auto track = phazite::getTrackIDs (song).front();

    const auto clip = phazite::importFile (song, track, midiFile, beats (8.0));
    REQUIRE (clip.isValid());
    REQUIRE (phazite::isMidiClip (song, clip));
    CHECK (phazite::getClipRange (song, clip).getStart().inBeats() == doctest::Approx (8.0));
    CHECK (phazite::getClipNotes (song, clip).size() == 1);

    CHECK_FALSE (phazite::importFile (song, track, temp.folder.getChildFile ("Notes.txt"), beats (0.0)).isValid());

    // The first track with notes, named as the file names it, with its controllers, to the end of the bar it ends in.
    {
        juce::MidiMessageSequence empty, notes;
        empty.addEvent (juce::MidiMessage::textMetaEvent (3, "Tempo track"), 0.0);
        notes.addEvent (juce::MidiMessage::textMetaEvent (3, "Bassline"), 0.0);
        notes.addEvent (juce::MidiMessage::controllerEvent (1, 74, 100), 480.0);
        notes.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 90), 960.0);
        notes.addEvent (juce::MidiMessage::noteOff (1, 40), 4800.0);
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (960);
        midi.addTrack (empty);
        midi.addTrack (notes);
        const auto file = temp.folder.getChildFile ("Bass.mid");
        juce::FileOutputStream stream (file);
        REQUIRE (midi.writeTo (stream));
    }

    const auto bass = phazite::importFile (song, track, temp.folder.getChildFile ("Bass.mid"), beats (16.0));
    REQUIRE (bass.isValid());
    const auto clipState = phazite::copyWholeClip (song, bass); // whole, as a save writes it
    CHECK (clipState[phazite::schema::clipName].toString() == juce::String ("Bassline"));
    CHECK ((double) clipState[phazite::schema::clipStart] == doctest::Approx (16.0));
    CHECK ((double) clipState[phazite::schema::clipLength] == doctest::Approx (8.0)); // the note ends in the second bar
    const auto note = clipState.getChildWithName (phazite::schema::NOTE);
    CHECK ((double) note[phazite::schema::noteStart] == doctest::Approx (1.0));
    CHECK ((double) note[phazite::schema::noteLength] == doctest::Approx (4.0));
    CHECK ((int) note[phazite::schema::noteVelocity] == 90);
    CHECK (note.hasProperty (phazite::schema::noteID));
    const auto control = clipState.getChildWithName (phazite::schema::CONTROL);
    CHECK ((int) control[phazite::schema::controlNumber] == 74);
    CHECK ((int) control[phazite::schema::controlValue] == 100);
    CHECK ((double) control[phazite::schema::controlBeat] == doctest::Approx (0.5));
}

TEST_CASE ("A MIDI file's notes and controllers on two channels keep their channels, a note on each of one pitch at once")
{
    // A track of two parts: middle C on channel 1 and on channel 10 at once, each ending where it does, the mod wheel on
    // channel 10 and a program change on channel 1. Channel 1 isn't written into the song (Schema.h).
    TemporaryFolder temp;
    juce::MidiMessageSequence events;
    events.addEvent (juce::MidiMessage::programChange (1, 12), 0.0);
    events.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0.0);
    events.addEvent (juce::MidiMessage::noteOn (10, 60, (juce::uint8) 80), 0.0);
    events.addEvent (juce::MidiMessage::controllerEvent (10, 1, 50), 480.0);
    events.addEvent (juce::MidiMessage::noteOff (10, 60), 960.0);
    events.addEvent (juce::MidiMessage::noteOff (1, 60), 2.0 * 960.0);
    events.updateMatchedPairs();
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (960);
    midi.addTrack (events);
    const auto file = temp.folder.getChildFile ("Two parts.mid");
    {
        juce::FileOutputStream stream (file);
        REQUIRE (midi.writeTo (stream));
    }

    auto project = createProject (temp.folder.getChildFile ("Projects"));
    auto& song = project->getSong();
    const auto clip = phazite::importFile (song, phazite::getTrackIDs (song).front(), file, beats (0.0));
    REQUIRE (clip.isValid());

    auto notes = phazite::getClipNotes (song, clip);
    REQUIRE (notes.size() == 2);
    std::sort (notes.begin(), notes.end(), [] (const auto& a, const auto& b) { return a.channel < b.channel; });
    CHECK (notes[0].channel == 1);
    CHECK (notes[0].length.inBeats() == doctest::Approx (2.0));
    CHECK (notes[1].channel == 10);
    CHECK (notes[1].velocity == 80);
    CHECK (notes[1].length.inBeats() == doctest::Approx (1.0));

    const auto clipState = phazite::copyWholeClip (song, clip); // whole, as a save writes it
    std::vector<std::pair<juce::String, int>> controls;         // kind and channel

    for (const auto& child : clipState)
        if (child.hasType (phazite::schema::CONTROL))
            controls.emplace_back (child[phazite::schema::controlKind].toString(),
                                   phazite::readChannel (child, phazite::schema::controlChannel));

    std::sort (controls.begin(), controls.end());
    CHECK (controls
           == std::vector<std::pair<juce::String, int>> { { phazite::schema::controlIsController, 10 },
                                                          { phazite::schema::controlIsProgramChange, 1 } });

    for (const auto& child : clipState)
        if (child.hasType (phazite::schema::NOTE) && phazite::readChannel (child, phazite::schema::noteChannel) == 1)
            CHECK_FALSE (child.hasProperty (phazite::schema::noteChannel));
}

TEST_CASE ("A MIDI file's quarter notes are a song's in 6/8: at 120 BPM, a note a quarter note in plays half a second in")
{
    TemporaryFolder temp;

    // A note a quarter note in and one three in, a quarter note each, at 120 BPM until the tempo halves two quarter notes in.
    juce::MidiMessageSequence events;
    events.addEvent (juce::MidiMessage::tempoMetaEvent (500000), 0.0);
    events.addEvent (juce::MidiMessage::tempoMetaEvent (1000000), 2.0 * 960.0);
    events.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 960.0);
    events.addEvent (juce::MidiMessage::noteOff (1, 60), 2.0 * 960.0);
    events.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 3.0 * 960.0);
    events.addEvent (juce::MidiMessage::noteOff (1, 64), 4.0 * 960.0);
    events.updateMatchedPairs();
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (960);
    midi.addTrack (events);
    const auto file = temp.folder.getChildFile ("Two notes.mid");
    {
        juce::FileOutputStream stream (file);
        REQUIRE (midi.writeTo (stream));
    }

    auto project = createProject (temp.folder.getChildFile ("Projects"));
    auto& song = project->getSong();
    phazite::setTimeSignature (song, { 6, 8 });
    const auto clip = phazite::importFile (song, phazite::getTrackIDs (song).front(), file, beats (0.0));
    REQUIRE (clip.isValid());

    // The notes on the song's quarter notes, where the file has them in time too: half a second in, and two seconds (a
    // second at 120, then one at 60). The second is in the second bar, three quarter notes in, and the clip lasts two bars.
    const auto notes = phazite::getClipNotes (song, clip);
    REQUIRE (notes.size() == 2);
    CHECK (notes[0].start.inBeats() == doctest::Approx (1.0));
    CHECK (notes[1].start.inBeats() == doctest::Approx (3.0));
    CHECK (phazite::toSeconds (song, notes[0].start) == doctest::Approx (0.5));
    CHECK (phazite::toSeconds (song, notes[0].start + notes[0].length) == doctest::Approx (1.0));
    CHECK (phazite::toSeconds (song, notes[1].start) == doctest::Approx (2.0));
    CHECK (phazite::getBars (song).getBarAt (notes[1].start) == 1);
    CHECK (phazite::getClipRange (song, clip).getLength().inBeats() == doctest::Approx (6.0));
    CHECK (phazite::toSeconds (song, phazite::getClipRange (song, clip).getEnd()) == doctest::Approx (5.0));
}

TEST_CASE ("Track colors follow the words in a file's name")
{
    using Key = phazite::TrackColourKey;
    CHECK (phazite::getColourForName ("Kick 01") == Key::vermilion);
    CHECK (phazite::getColourForName ("OpenHat_02") == Key::vermilion);
    CHECK (phazite::getColourForName ("808 Bass") == Key::blue); // bass before drums
    CHECK (phazite::getColourForName ("Lead Synth") == Key::skyBlue);
    CHECK (phazite::getColourForName ("Vox Chop") == Key::reddishPurple);
    CHECK_FALSE (phazite::getColourForName ("Recording 3").has_value());
}

TEST_CASE ("Dropped files go on the track that suits them, or on new tracks below it, as one undo step")
{
    TemporaryFolder temp;
    const auto kick = temp.folder.getChildFile ("Kick.wav");
    const auto chords = temp.folder.getChildFile ("Chords.mid");
    writeWav (kick, 22050);
    writeMidi (chords);

    auto project = createProject (temp.folder.getChildFile ("Project"));
    auto& song = project->getSong();
    const auto target = phazite::getTrackIDs (song).front();
    song.getHistory().clear();

    // The audio suits the empty track; the MIDI file gets a new track below it, named after the file. A file that is
    // neither is left out.
    const auto added = phazite::importFiles (
        song, { kick.getFullPathName(), chords.getFullPathName(), temp.folder.getChildFile ("Notes.txt").getFullPathName() }, target,
        beats (4.0));
    REQUIRE (added.size() == 2);
    CHECK (phazite::getClipTrack (song, added[0]) == target);
    CHECK (phazite::isMidiClip (song, added[1]));
    CHECK (phazite::getClipRange (song, added[1]).getStart().inBeats() == doctest::Approx (4.0));

    const auto midiTrack = phazite::getClipTrack (song, added[1]);
    const auto tracks = phazite::getTrackIDs (song);
    const auto indexOf = [&tracks] (phazite::TrackID track) { return std::find (tracks.begin(), tracks.end(), track) - tracks.begin(); };
    CHECK (phazite::getTrackName (song, midiTrack) == juce::String ("Chords"));
    CHECK (indexOf (midiTrack) == indexOf (target) + 1);
    CHECK (song.getHistory().getUndoName() == juce::String ("Add Files"));

    // MIDI doesn't go on a track with audio on it.
    const auto more = phazite::importFiles (song, { chords.getFullPathName() }, target, beats (0.0));
    REQUIRE (more.size() == 1);
    CHECK (phazite::getClipTrack (song, more[0]) != target);
    CHECK (song.getHistory().getUndoName() == juce::String ("Add File"));

    phazite::undo (song);
    CHECK (phazite::getTrackIDs (song).size() == 2);
}

TEST_CASE ("An import of a MIDI file with notes and a controller and of an audio file is one exact undo step")
{
    TemporaryFolder temp;
    const auto kick = temp.folder.getChildFile ("Kick.wav");
    writeWav (kick, 22050);
    const auto bass = temp.folder.getChildFile ("Bass.mid");
    {
        juce::MidiMessageSequence notes;
        notes.addEvent (juce::MidiMessage::controllerEvent (1, 74, 100), 480.0);
        notes.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 90), 960.0);
        notes.addEvent (juce::MidiMessage::noteOff (1, 40), 1920.0);
        notes.addEvent (juce::MidiMessage::noteOn (2, 43, (juce::uint8) 70), 1920.0);
        notes.addEvent (juce::MidiMessage::noteOff (2, 43), 2400.0);
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (960);
        midi.addTrack (notes);
        juce::FileOutputStream stream (bass);
        REQUIRE (midi.writeTo (stream));
    }

    auto project = createProject (temp.folder.getChildFile ("Project"));
    auto& song = project->getSong();
    const auto target = phazite::getTrackIDs (song).front();
    phazite::test::UndoCheck undo (song);
    std::vector<phazite::ClipID> added;
    undo.check ("Add Files",
                [&] { added = phazite::importFiles (song, { kick.getFullPathName(), bass.getFullPathName() }, target, beats (4.0)); });
    REQUIRE (added.size() == 2);
    CHECK (phazite::isAudioClip (song, added[0]));
    CHECK (phazite::getClipNotes (song, added[1]).size() == 2);
    CHECK (phazite::getClipControls (song, added[1]).size() == 1);

    undo.check ("Add File", [&] { phazite::importFiles (song, { bass.getFullPathName() }, target, beats (0.0)); });
    undo.walkBackAndForth();
}
