// SPDX-License-Identifier: AGPL-3.0-or-later
// A take that a crash or a power cut cuts off comes back as its project opens again (player/transport/internal/
// TakeJournal.h, TakeRecovery.h). A crash here is a copy of the project's folder made in the middle of the take, which is
// what one leaves on the drive; what is put back into the copy is compared with what Stop makes of the same take at the
// same moment.
#include "EnginePlayback.h"
#include "HeldFile.h"
#include "SessionIdle.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "app/ProjectSession.h"
#include "devices/synth/Synth.h"
#include "engine/core/Recording.h"
#include "engine/core/TempoMap.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "player/transport/internal/TakeJournal.h"
#include "player/transport/internal/TakeRecovery.h"
#include "services/RecentProjects.h"
#include "services/Settings.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/TimelineModel.h"
#include "song/arrangement/internal/AudioClips.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/WholeFile.h"
#include "song/commands/internal/Undo.h"
#include "song/notes/NotesModel.h"
#include "song/notes/internal/Notes.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/project/internal/UnsavedProjects.h"
#include "song/transport/TransportModel.h"
#include "song/transport/internal/Loop.h"
#include "song/transport/internal/Playhead.h"
#include "song/versions/VersionsModel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
using phazite::test::at;
using phazite::test::EnginePlayback;
using phazite::test::TestSong;

// The bytes before the sound in a file a take writes (24-bit; JUCE's writer leaves room for a longer header), and those of a
// frame of one channel.
constexpr juce::int64 headerBytes = 104, frameBytes = 3;

// Beats in samples, at 120 BPM and the test device's rate.
constexpr double samplesPerBeat = EnginePlayback::sampleRate / 2.0;

juce::MemoryBlock readBytes (const juce::File& file)
{
    juce::MemoryBlock bytes;
    REQUIRE (file.loadFileAsData (bytes));
    return bytes;
}

// A WAV file as a take writes one, with so many frames of a tone.
juce::MemoryBlock writeTakeFile (const juce::File& file, int channels, int frames, int bits = 24)
{
    {
        REQUIRE (file.deleteFile());
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        const auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                                .withSampleRate (EnginePlayback::sampleRate)
                                                                                .withNumChannels (channels)
                                                                                .withBitsPerSample (bits));
        REQUIRE (writer != nullptr);
        juce::AudioBuffer<float> audio (channels, frames);

        for (int channel = 0; channel < channels; ++channel)
            for (int i = 0; i < frames; ++i)
                audio.setSample (channel, i, 0.5f * std::sin ((float) i * 0.05f + (float) channel));

        if (frames > 0)
            REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, frames));
    }

    return readBytes (file);
}

void setNumber (juce::MemoryBlock& bytes, std::size_t at, juce::uint32 number)
{
    const auto littleEndian = juce::ByteOrder::swapIfBigEndian (number);
    bytes.copyFrom (&littleEndian, (int) at, 4);
}

// The one sound file in a project's folder, which there must be.
juce::File findSound (const juce::File& project)
{
    const auto sounds = project.getSiblingFile ("Audio").findChildFiles (juce::File::findFiles, false);
    REQUIRE (sounds.size() == 1);
    return sounds.getFirst();
}

// The silence a take's sound files start with, round a looped range it started within (Take::getLead()), at 120 BPM.
std::int64_t getLead (const phazite::TakeJournal& take)
{
    if (! take.loop.has_value() || ! take.start.has_value())
        return 0;

    const auto from = std::llround (take.loop->getStart().inBeats() * samplesPerBeat);
    return std::max<std::int64_t> (0, take.start->sample - take.audioShift - from);
}

// The project's folder as a crash leaves it at this moment, copied into another: once the take in progress has written down
// what it recorded so far, and its sound (and the versions what they read as the project opened, whose files come and go
// meanwhile). Returns the project's file there.
juce::File crash (phazite::ProjectContext& context, const phazite::Project& project, const juce::File& to)
{
    REQUIRE (phazite::test::waitForVersionHistory (context));
    phazite::getSession (context)->writeJournalNow();
    const auto* recording = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getRecording();

    for (const auto& file : phazite::Project::findTakeJournals (project.getFile()))
    {
        const auto take = phazite::readTakeJournal (file);
        REQUIRE (take.has_value());

        // The files of one that has ended are whole.
        if (recording == nullptr || ! take->start.has_value() || take->placed.has_value())
            continue;

        for (const auto& input : take->inputs)
        {
            const auto sound = project.getAudioFolder().getChildFile (input.file);
            const auto whole = headerBytes + frameBytes * (getLead (*take) + recording->getLength());
            REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! sound.existsAsFile() || sound.getSize() >= whole; }));
        }
    }

    const auto failed = phazite::test::copyProjectFolder (context, project, project.getFolder(), to);
    INFO (failed);
    REQUIRE (failed.isEmpty());
    return to.getChildFile (project.getFile().getFileName());
}

// A song at 120 BPM (a beat is half a second) that records: what the device plays comes back into its inputs, so that an
// armed track records the metronome's clicks, and live MIDI plays the first track's synth, once it has one.
struct Studio
{
    Studio()
    {
        song.setTempo (120.0);
        song.setSwitch ("transport.metronome", true);
        song.setSwitch ("transport.countIn", false);
    }

    ~Studio()
    {
        auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
        audio.setCountInOn (false); // the app's settings
        audio.setPreRollOn (false);
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }
    phazite::SongHistory& getHistory() const { return getSong().getHistory(); }
    const juce::File& getFile() const { return song.getProject().getFile(); }
    juce::File getAudioFolder() const { return song.getProject().getAudioFolder(); }

    // Live MIDI plays a track, which gets a synth.
    void playWithKeys (phazite::TrackID track)
    {
        song.setInstrument (track, phazite::devices::Synth::typeID);
        phazite::setArmed (song.context, track, true);
        phazite::routeLiveMidiInput (getSong());
        playback.play (0.01);
        REQUIRE (phazite::getLiveMidiTrack (song.context) == track);
    }

    // A track that records the device's first input.
    phazite::TrackID arm (phazite::TrackID track)
    {
        phazite::setTrackInput (song.context, track, "1");
        phazite::setInputMonitoring (song.context, track, phazite::InputMonitoring::never);
        phazite::setArmed (song.context, track, true);
        REQUIRE (phazite::isArmed (song.context, track));
        return track;
    }

    void save() { REQUIRE (song.getProject().save().wasOk()); }

    void record()
    {
        song.run ("transport.record");
        REQUIRE (phazite::isRecording (song.context));
    }

    void stop()
    {
        song.run ("transport.record");
        REQUIRE_FALSE (phazite::isRecording (song.context));
    }

    // What a MIDI keyboard sends, its notes, pedals and wheels, as its driver plays them into the engine (AudioIO.h).
    static void sendLive (const juce::MidiMessage& message)
    {
        auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
        const auto* session = host.getPlayingSession();
        const auto event = phazite::engine::toNoteEvent (message, 0);
        REQUIRE (session != nullptr);
        REQUIRE (event.has_value());
        host.getEngine().playLive ((std::int64_t) session->getLiveTrack().getRaw(), *event);
    }

    // A note played live: so long after what was played last, for so long.
    void playNote (int pitch, double after, double seconds)
    {
        playback.play (after);
        sendLive (juce::MidiMessage::noteOn (1, pitch, 0.8f));
        playback.play (seconds);
        sendLive (juce::MidiMessage::noteOff (1, pitch));
    }

    // The project's folder as a crash leaves it now.
    juce::File crash() { return ::crash (song.context, song.getProject(), copies.folder.getChildFile (juce::String (++numCopies))); }

    // Closes the project, and opens another file in its place as the app opens one: with what a crash cut off put back.
    phazite::RecoveredTakes open (const juce::File& file)
    {
        song.reopenFrom (file);
        return phazite::recoverTakes (*phazite::getSession (song.context), song.getProject().getIDCountAsOpened());
    }

    // The whole song, with its playhead at its start (where Play starts is saved too, and a jump moves it).
    juce::String describeSong()
    {
        phazite::movePlayhead (song.context, at (0.0));
        return phazite::test::copyWholeSong (getSong()).toXmlString();
    }

    // The sound files in the project's folder, by their names.
    std::map<juce::String, juce::MemoryBlock> readSounds() const
    {
        std::map<juce::String, juce::MemoryBlock> sounds;

        for (const auto& file : getAudioFolder().findChildFiles (juce::File::findFiles, false))
            REQUIRE (file.loadFileAsData (sounds[file.getFileName()]));

        return sounds;
    }

    // What its takes have written down for a crash, once all of it is written.
    std::vector<juce::File> findJournals()
    {
        phazite::getSession (song.context)->writeJournalNow();
        return phazite::Project::findTakeJournals (getFile());
    }

    // The one journal there, which there must be.
    juce::File getJournal()
    {
        const auto journals = findJournals();
        REQUIRE (journals.size() == 1);
        return journals.front();
    }

    phazite::test::TemporaryFolder copies;
    int numCopies = 0;
    TestSong song;
    EnginePlayback playback { EnginePlayback::Input::loopback };
};

// Whether nothing is to be said of the takes that a crash left but which came back.
bool saysNoMore (const phazite::RecoveredTakes& back)
{
    return back.lostSound.isEmpty() && back.setAside.isEmpty() && back.notesSetAside.isEmpty() && ! back.isOneWaiting;
}

// What a crash at this moment brings back is what Stop makes of the take: the whole song the same, the same sound files to
// the byte, the tracks named, and one undo step that takes all of it out again. But where Stop keeps nothing of it, and
// deletes the files: after a crash they stay, as only what else is in the project's folder says that they are a take's.
void checkComesBackAsStopped (Studio& studio, const juce::StringArray& tracks)
{
    const auto crashed = studio.crash();
    studio.stop();
    const auto song = studio.describeSong();
    const auto sounds = studio.readSounds();
    const auto steps = studio.getHistory().canUndo();

    const auto back = studio.open (crashed);
    CHECK (back.tracks == tracks);
    CHECK (saysNoMore (back));
    CHECK (studio.describeSong() == song);
    CHECK ((studio.readSounds() == sounds) == ! tracks.isEmpty()); // not printed
    CHECK (studio.getHistory().canUndo() == (steps && ! tracks.isEmpty()));

    if (tracks.isEmpty())
        return;

    CHECK (studio.song.context.getSongHistory()->getUndoName() == juce::String ("Record"));
    CHECK (studio.song.getProject().hasUnsavedChanges());
    phazite::undo (studio.getSong());
    CHECK_FALSE (studio.getHistory().canUndo());

    for (const auto track : phazite::getAllPlaylistTracks (studio.song.context))
        CHECK (phazite::getClips (studio.song.context, track).empty());
}
} // namespace

TEST_CASE ("A take cut off by a crash comes back as its project opens again, as Stop would have made it: its notes and its sound")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.getHistory().clear();

    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.sendLive (juce::MidiMessage::controllerEvent (1, 64, 127));
    studio.playNote (67, 0.6, 0.25);
    studio.playback.play (0.3); // the pedal still down

    // Its journal says where it is, on which tracks, and what was played.
    const auto journal = phazite::readTakeJournal (studio.getJournal());
    REQUIRE (journal.has_value());
    REQUIRE (journal->start.has_value());
    CHECK (journal->start->sample == 0);
    REQUIRE (journal->midi.has_value());
    CHECK (journal->midi->id == studio.song.firstTrack);
    REQUIRE (journal->inputs.size() == 1);
    CHECK (journal->inputs[0].track.name == "Voice");
    CHECK (journal->played.size() == 5);

    checkComesBackAsStopped (studio, { phazite::getTrackName (studio.getSong(), studio.song.firstTrack), "Voice" });
}

TEST_CASE ("What was played before a take, or on another track meanwhile, is neither written down for it nor comes back")
{
    Studio studio;
    const auto other = studio.song.addTrack ("Other");
    studio.song.setInstrument (other, phazite::devices::Synth::typeID);
    studio.playWithKeys (studio.song.firstTrack);
    studio.save();
    studio.getHistory().clear();
    studio.playNote (50, 0.1, 0.1);
    studio.playback.play (0.5);

    auto* session = phazite::getSession (studio.song.context);
    studio.record();
    studio.playNote (60, 0.25, 0.1);
    studio.playback.play (0.1);
    session->setLiveTrack (other); // as another track is selected
    studio.playNote (62, 0.1, 0.1);
    studio.playback.play (0.1);
    session->setLiveTrack (studio.song.firstTrack);
    studio.playNote (64, 0.1, 0.1);
    studio.playback.play (0.1);

    const auto journal = phazite::readTakeJournal (studio.getJournal());
    REQUIRE (journal.has_value());
    std::vector<int> pitches;

    for (const auto& played : journal->played)
        if (played.event.type == phazite::devices::NoteEvent::Type::noteOn)
            pitches.push_back (played.event.number);

    CHECK (pitches == std::vector<int> { 60, 64 });
    checkComesBackAsStopped (studio, { phazite::getTrackName (studio.getSong(), studio.song.firstTrack) });
}

TEST_CASE ("All the parts of a recording come back after a crash that comes after a jump of the playhead, the pedal held through")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.getHistory().clear();

    studio.record();
    studio.playback.play (0.25);
    studio.sendLive (juce::MidiMessage::controllerEvent (1, 64, 127));
    studio.playNote (60, 0.25, 0.25);
    studio.playback.play (0.25);

    // Where the part that records now ends in the song.
    const auto getEnd = [&studio]
    {
        const auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
        const auto* recording = engine.getRecording();
        REQUIRE (recording != nullptr);
        const auto end = recording->getStartSample() + recording->getLength()
                         - phazite::getSession (studio.song.context)->getOutputLatency()
                         - phazite::engine::Engine::getOutputLatency (*engine.getPlan());
        return at ((double) end / samplesPerBeat);
    };

    SUBCASE ("To where the part before ended, where nothing lets go of the pedal")
    {
        phazite::movePlayhead (studio.song.context, getEnd());
        studio.playNote (62, 0.1, 0.25);
        studio.playback.play (0.25);
    }

    SUBCASE ("Stopped, and recorded on from there: a recording of its own, before which the pedal is let go of")
    {
        const auto end = getEnd();
        studio.stop();
        phazite::movePlayhead (studio.song.context, end);
        studio.record();
        studio.playNote (62, 0.1, 0.25);
        studio.playback.play (0.25);
    }

    SUBCASE ("Twice, further on")
    {
        phazite::movePlayhead (studio.song.context, at (8.5));
        studio.playNote (62, 0.1, 0.25);
        studio.playback.play (0.25);
        phazite::movePlayhead (studio.song.context, at (20.0));
        studio.playNote (64, 0.3, 0.25);
        studio.playback.play (0.75);
    }

    CHECK (studio.findJournals().size() >= 2);
    checkComesBackAsStopped (studio, { phazite::getTrackName (studio.getSong(), studio.song.firstTrack), "Voice" });
}

TEST_CASE ("After a crash the take being recorded by then comes back, and nothing of one that Record Again dropped")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.getHistory().clear();
    studio.record();

    auto jumps = false;

    SUBCASE ("Recorded again from where recording began")
    {
    }

    SUBCASE ("Recorded again from where the playhead was moved to, with what was recorded before that")
    {
        jumps = true;
        studio.playNote (57, 0.25, 0.25);
        studio.playback.play (0.25);
        phazite::movePlayhead (studio.song.context, at (8.5));
    }

    studio.playNote (60, 0.25, 0.25);
    studio.sendLive (juce::MidiMessage::controllerEvent (1, 64, 127));
    studio.playback.play (0.6);
    CHECK (studio.findJournals().size() == (jumps ? 2 : 1));
    studio.song.run ("transport.recordAgain");
    CHECK (studio.findJournals().size() == (jumps ? 2 : 1)); // the one dropped took its own along
    studio.playNote (67, 0.6, 0.25);
    studio.playback.play (0.3); // the pedal still down

    checkComesBackAsStopped (studio, { phazite::getTrackName (studio.getSong(), studio.song.firstTrack), "Voice" });
}

TEST_CASE ("A take round a looped range, and one punched in, come back after a crash as Stop would have made them")
{
    struct Case
    {
        const char* what;
        double loopStart, loopEnd, start, seconds;
        bool punch, isKept;
        bool hasPreRoll = false; // two bars, four seconds
    };

    const Case cases[] = {
        { "from the range's start, round it twice and on", 0.0, 2.0, 0.0, 2.6, false, true },
        { "from within the range, round it once", 4.0, 8.0, 5.0, 2.2, false, true },
        { "from within the range, not round it yet", 4.0, 8.0, 5.0, 0.8, false, true },
        { "from before the range, round it once", 4.0, 8.0, 0.0, 4.6, false, true },
        { "punched in, within the range", 4.0, 8.0, 2.0, 2.4, true, true },
        { "punched in, after the range", 4.0, 6.0, 2.0, 2.8, true, true },
        { "punched in, before the range", 4.0, 8.0, 2.0, 0.6, true, false },
        { "with a pre-roll into the range's start, round it once", 8.0, 12.0, 8.0, 7.2, false, true, true },
        { "with a pre-roll into the range's start, not round it yet", 8.0, 12.0, 8.0, 5.0, false, true, true },
        { "with a pre-roll into the range's start, not over yet", 8.0, 12.0, 8.0, 3.0, false, false, true },
        { "with a pre-roll from within the range", 4.0, 16.0, 14.0, 6.2, false, true, true },
        { "punched in with a pre-roll", 8.0, 12.0, 20.0, 5.2, true, true, true },
        { "punched in with a pre-roll, before the range", 8.0, 12.0, 8.0, 3.0, true, false, true },
    };

    for (const auto& test : cases)
    {
        INFO (test.what);
        Studio studio;
        studio.playWithKeys (studio.song.firstTrack);
        studio.arm (studio.song.addTrack ("Voice"));
        phazite::loopBeatRange (studio.getSong(), test.loopStart, test.loopEnd);
        phazite::setPunchOn (studio.song.context, test.punch);
        phazite::movePlayhead (studio.song.context, at (test.start));
        studio.song.setSwitch ("transport.preRoll", test.hasPreRoll);
        studio.save();
        studio.getHistory().clear();

        studio.record();

        for (auto left = test.seconds; left > 0.1; left -= 0.4)
            studio.playNote (60 + (int) (left * 4.0), 0.2, 0.2);

        checkComesBackAsStopped (
            studio, test.isKept ? juce::StringArray { phazite::getTrackName (studio.getSong(), studio.song.firstTrack), "Voice" }
                                : juce::StringArray());
    }
}

TEST_CASE ("A take with a pre-roll comes back after a crash from where recording was asked for; one cut off in it, not at all")
{
    // Cut off in the middle of it, too, or a moment before its end, just after a note that would have started the take.
    enum class CutOff
    {
        after,
        during,
        justBefore
    };

    for (const auto cutOff : { CutOff::after, CutOff::during, CutOff::justBefore })
    {
        const auto isOver = cutOff == CutOff::after;
        CAPTURE ((int) cutOff);
        Studio studio;
        studio.playWithKeys (studio.song.firstTrack);
        studio.arm (studio.song.addTrack ("Voice"));
        phazite::movePlayhead (studio.song.context, at (12.0));
        studio.song.setSwitch ("transport.preRoll", true);
        studio.save();
        studio.getHistory().clear();

        studio.record();
        studio.playNote (57, 1.0, 0.25);
        studio.sendLive (juce::MidiMessage::controllerEvent (1, 64, 127)); // the pedal, down from here on
        studio.playback.play (1.0);

        if (isOver)
        {
            studio.playNote (60, 1.72, 0.25); // 30 ms before it is over
            studio.playNote (62, 0.3, 0.25);
            studio.playback.play (0.5);
        }
        else if (cutOff == CutOff::justBefore)
        {
            studio.playNote (60, 1.72, 0.02);
        }

        const auto journal = phazite::readTakeJournal (studio.getJournal());
        REQUIRE (journal.has_value());
        REQUIRE (journal->keepsFrom.has_value());
        CHECK (journal->keepsFrom->inBeats() == doctest::Approx (12.0));
        checkComesBackAsStopped (studio,
                                 isOver ? juce::StringArray { phazite::getTrackName (studio.getSong(), studio.song.firstTrack), "Voice" }
                                        : juce::StringArray());
    }
}

TEST_CASE ("What was recorded on a track that the project's file hasn't comes back on a new track of its name, all of it on one")
{
    Studio studio; // whose file has the first track alone
    auto& song = studio.getSong();
    const auto voice = studio.arm (studio.song.addTrack ("Voice"));
    const auto guitar = studio.arm (phazite::insertTrack (song, studio.song.firstTrack, nullptr)); // above it, made after it
    phazite::setTrackName (song, guitar, "Guitar");
    const auto keys = studio.song.addTrack ("Keys");
    studio.playWithKeys (keys);
    studio.arm (guitar);
    studio.arm (voice);

    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playback.play (0.25);
    phazite::movePlayhead (studio.song.context, at (8.0)); // a take more of each
    studio.playNote (64, 0.25, 0.25);
    studio.playback.play (0.25);

    const auto back = studio.open (studio.crash());
    auto names = back.tracks;
    names.sort (false);
    CHECK (names == juce::StringArray { "Guitar", "Keys", "Voice" });

    std::map<juce::String, int> clips;

    for (const auto track : phazite::getAllPlaylistTracks (studio.song.context))
        clips[phazite::getTrackName (studio.getSong(), track)] = (int) phazite::getClips (studio.song.context, track).size();

    CHECK (clips.size() == 4); // and the first track, which nothing was recorded on
    CHECK (clips["Guitar"] == 2);
    CHECK (clips["Keys"] == 2);
    CHECK (clips["Voice"] == 2);
}

TEST_CASE ("What was recorded on a track that was deleted meanwhile, and the song saved without, comes back on a new track of its name")
{
    Studio studio;
    const auto voice = studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.record();
    studio.playback.play (0.5);
    phazite::deleteTracks (studio.getSong(), { voice }, nullptr);
    studio.save();

    CHECK (studio.open (studio.crash()).tracks == juce::StringArray { "Voice" });
    const auto tracks = phazite::getAllPlaylistTracks (studio.song.context);
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[1] != voice);
    CHECK (phazite::getClips (studio.song.context, tracks[1]).size() == 1);
    CHECK (studio.readSounds().size() == 1);
}

TEST_CASE ("What was recorded on a track that holds the other kind of clips in the project's file comes back on a track of its own")
{
    Studio studio;
    phazite::test::TemporaryFolder sounds;
    const auto before =
        studio.song.addAudioClip (studio.song.firstTrack, phazite::test::writeSound (sounds.folder.getChildFile ("Before.wav"), 1.0), 0.0);
    studio.save();

    // Its clip deleted, it plays a synth, which no file holds yet.
    phazite::deleteClips (studio.getSong(), { before }, false);
    phazite::setTrackName (studio.getSong(), studio.song.firstTrack, "Keys");
    studio.playWithKeys (studio.song.firstTrack);
    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playback.play (0.25);

    const auto back = studio.open (studio.crash());
    CHECK (back.tracks == juce::StringArray { "Keys" });
    const auto tracks = phazite::getAllPlaylistTracks (studio.song.context);
    REQUIRE (tracks.size() == 2);
    CHECK (phazite::getClips (studio.song.context, tracks[0]).size() == 1); // the audio
    const auto clips = phazite::getClips (studio.song.context, tracks[1]);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].kind == phazite::ClipType::midi);
    CHECK (phazite::getNotes (studio.song.context, { clips[0].id }).size() == 1);
}

TEST_CASE ("While a take records, its sound file says how much it holds about once a second, so that what a crash leaves plays")
{
    Studio studio;
    studio.arm (studio.song.firstTrack);
    studio.record();
    studio.playback.play (3.3);
    const auto crashed = studio.crash();
    const auto sounds = crashed.getSiblingFile ("Audio").findChildFiles (juce::File::findFiles, false, "*.wav");
    REQUIRE (sounds.size() == 1);

    juce::WavAudioFormat format;
    const std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (sounds[0].createInputStream().release(), true));
    REQUIRE (reader != nullptr);
    const auto written = (sounds[0].getSize() - headerBytes) / frameBytes;
    CHECK (reader->lengthInSamples > 0);
    CHECK (reader->lengthInSamples > written - (juce::int64) EnginePlayback::sampleRate);
    CHECK (reader->lengthInSamples <= written);
}

TEST_CASE ("A take writes down by itself where it began and what is played, a moment after, and each second how long it is")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.save();

    // What it has written so far: nobody asks for it here, as findJournals() and crash() do.
    const auto read = [file = studio.getFile()]
    {
        const auto journals = phazite::Project::findTakeJournals (file);
        return (journals.size() == 1 ? phazite::readTakeJournal (journals.front()) : std::nullopt).value_or (phazite::TakeJournal {});
    };

    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playback.play (0.1);
    REQUIRE (phazite::test::runTimersUntil ([&read] { return read().start.has_value() && read().played.size() == 2; }));

    studio.playback.play (1.0);
    REQUIRE (phazite::test::runTimersUntil ([&read] { return read().length >= (std::int64_t) EnginePlayback::sampleRate; }));
}

TEST_CASE ("A take that a crash cuts off in its count-in leaves nothing behind")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.song.setSwitch ("transport.countIn", true);
    studio.record();
    studio.playback.play (1.0); // half of the bar counted in
    const auto crashed = studio.crash();
    CHECK (phazite::Project::findTakeJournals (crashed).size() == 1);
    REQUIRE (phazite::Project::getNewTakeJournalFile (crashed).create().wasOk()); // cut off before its first line was written

    const auto back = studio.open (crashed);
    CHECK (back.tracks.isEmpty());
    CHECK (saysNoMore (back));
    CHECK (studio.findJournals().empty());
    CHECK (studio.readSounds().empty());
    CHECK_FALSE (studio.getHistory().canUndo());
    CHECK_FALSE (studio.song.getProject().hasUnsavedChanges());
}

TEST_CASE ("A take comes back once: not where the song was saved with it, nor where the user took it out and saved")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    const auto countClips = [&studio]
    {
        auto count = 0;

        for (const auto track : phazite::getAllPlaylistTracks (studio.song.context))
            count += (int) phazite::getClips (studio.song.context, track).size();

        return count;
    };

    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playback.play (0.25);

    SUBCASE ("Stopped, and saved with it")
    {
        studio.stop();
        studio.save();
        CHECK (studio.open (studio.crash()).tracks.isEmpty());
        CHECK (countClips() == 2);
        CHECK (studio.findJournals().empty());
    }

    SUBCASE ("Stopped, and saved with it, which a power cut kept out of what the take had written down")
    {
        studio.stop();
        studio.save();
        const auto crashed = studio.crash();
        const auto journal = phazite::Project::findTakeJournals (crashed).front();
        const auto text = journal.loadFileAsString();
        REQUIRE (text.contains ("[\"placed\","));
        REQUIRE (journal.replaceWithText (text.upToFirstOccurrenceOf ("[\"placed\",", false, false), false, false, "\n"));
        CHECK (studio.open (crashed).tracks.isEmpty());
        CHECK (countClips() == 2);
        CHECK (studio.findJournals().empty());
    }

    SUBCASE ("Stopped, undone, and saved without it")
    {
        studio.stop();
        phazite::undo (studio.getSong());
        REQUIRE (countClips() == 0);
        studio.song.rename (studio.song.firstTrack, "Keys"); // something to save
        studio.save();
        CHECK (studio.open (studio.crash()).tracks.isEmpty());
        CHECK (countClips() == 0);
        CHECK (studio.findJournals().empty());
    }

    SUBCASE ("Its clips deleted, and saved without them")
    {
        studio.stop();

        for (const auto track : phazite::getAllPlaylistTracks (studio.song.context))
            for (const auto& clip : phazite::getClips (studio.song.context, track))
                phazite::deleteClips (studio.getSong(), { clip.id }, false);

        REQUIRE (countClips() == 0);
        studio.save();
        CHECK (studio.open (studio.crash()).tracks.isEmpty());
        CHECK (countClips() == 0);
    }

    SUBCASE ("Stopped and not saved, it comes back")
    {
        studio.stop();
        CHECK (studio.open (studio.crash()).tracks.size() == 2);
        CHECK (countClips() == 2);
    }

    SUBCASE ("Put back after a crash, and saved then")
    {
        CHECK (studio.open (studio.crash()).tracks.size() == 2);
        CHECK (countClips() == 2);
        studio.save();
        CHECK (studio.open (studio.crash()).tracks.isEmpty());
        CHECK (countClips() == 2);
        CHECK (studio.findJournals().empty());
    }

    SUBCASE ("A part of it saved, as the playhead was moved: the rest comes back")
    {
        phazite::movePlayhead (studio.song.context, at (8.0));
        studio.playNote (64, 0.25, 0.25);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return countClips() == 2; }));
        studio.save();
        studio.playback.play (0.25);
        CHECK (studio.open (studio.crash()).tracks.size() == 2);
        CHECK (countClips() == 4);
    }
}

TEST_CASE ("A wheel moved alone into a clip that was there comes back once too, though nothing recorded of it has an ID of its own")
{
    // Whether the project's file has a take is told by the song's count of IDs, which such a take moves on by itself.
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    const auto clip = studio.song.addMidiClip (studio.song.firstTrack, 0.0, 16.0);
    studio.save();
    const auto countMoves = [&studio, clip] { return phazite::getClipControls (studio.getSong(), clip).size(); };

    studio.record();

    for (const auto value : { 20, 90 })
    {
        studio.playback.play (0.25);
        studio.sendLive (juce::MidiMessage::controllerEvent (1, 1, value));
    }

    studio.playback.play (0.25);

    SUBCASE ("Put back after a crash, and saved then")
    {
        CHECK (studio.open (studio.crash()).tracks.size() == 1);
        CHECK (countMoves() == 2);
        studio.save();
    }

    SUBCASE ("Stopped, and saved with it")
    {
        studio.stop();
        REQUIRE (countMoves() == 2);
        studio.save();
    }

    SUBCASE ("Stopped, undone, and saved without it")
    {
        studio.stop();
        phazite::undo (studio.getSong());
        REQUIRE (countMoves() == 0);
        studio.song.rename (studio.song.firstTrack, "Keys"); // something to save
        studio.save();
    }

    const auto moves = countMoves();
    CHECK (studio.open (studio.crash()).tracks.isEmpty());
    CHECK (countMoves() == moves);
    CHECK (phazite::getClips (studio.song.context, studio.song.firstTrack).size() == 1);
    CHECK (studio.findJournals().empty());
}

TEST_CASE ("Notes come back with no input armed too, a note still held as far as the take had written down")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    studio.save();
    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playNote (64, 0.5, 0.25);
    studio.playback.play (0.25);
    studio.sendLive (juce::MidiMessage::noteOn (1, 67, 0.8f));
    studio.playback.play (0.5);
    const auto crashed = studio.crash();
    studio.stop();

    const auto getAllNotes = [&studio]
    {
        const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        return phazite::getNotes (studio.song.context, { clips.front().id });
    };

    const auto stopped = getAllNotes();
    REQUIRE (stopped.size() == 3);

    CHECK (studio.open (crashed).tracks.size() == 1);
    CHECK (studio.readSounds().empty());
    const auto back = getAllNotes();
    REQUIRE (back.size() == 3);

    for (std::size_t i = 0; i < back.size(); ++i)
    {
        CAPTURE (i);
        CHECK (back[i].pitch == stopped[i].pitch);
        CHECK (back[i].velocity == stopped[i].velocity);
        CHECK (back[i].start == stopped[i].start);
    }

    CHECK (back[0].length == stopped[0].length);
    CHECK (back[1].length == stopped[1].length);
    CHECK (back[2].length <= stopped[2].length);
}

TEST_CASE ("A take whose journal a power cut cuts off comes back with all of its sound, and what was played by then")
{
    Studio studio;
    studio.playWithKeys (studio.song.firstTrack);
    const auto voice = studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playNote (64, 0.25, 0.25);
    studio.playback.play (0.25);
    const auto crashed = studio.crash();
    const auto sounds = studio.readSounds();
    REQUIRE (sounds.size() == 1);

    // Within the line of the second note's end.
    const auto journal = phazite::Project::findTakeJournals (crashed).front();
    juce::MemoryBlock text;
    REQUIRE (journal.loadFileAsData (text));
    const auto last = std::string_view (text.begin(), text.getSize()).rfind ("[\"off\",");
    REQUIRE (last != std::string_view::npos);
    REQUIRE (journal.replaceWithData (text.getData(), last + 9));

    CHECK (studio.open (crashed).tracks.size() == 2);
    const auto keysClips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    const auto voiceClips = phazite::getClips (studio.song.context, voice);
    REQUIRE (keysClips.size() == 1);
    REQUIRE (voiceClips.size() == 1);
    CHECK (phazite::getNotes (studio.song.context, { keysClips[0].id }).size() == 2);
    CHECK (voiceClips[0].range.getLength().inBeats() == doctest::Approx (2.5 - EnginePlayback::blockSize / samplesPerBeat).epsilon (0.001));

    // Its journal goes on after the last whole line: it still says that the song has the take, once it is saved.
    const auto read = phazite::readTakeJournal (studio.getJournal());
    REQUIRE (read.has_value());
    CHECK (read->tries == 1);
    CHECK (read->placed.has_value());
    CHECK (read->bytes == (std::size_t) studio.getJournal().getSize());
    studio.save();
    CHECK (studio.open (studio.crash()).tracks.isEmpty());
}

TEST_CASE ("What a take writes down for a crash goes as its project closes, saved or not, and at once with a take that is dropped")
{
    Studio studio;
    studio.arm (studio.song.firstTrack);
    const auto file = studio.getFile();
    studio.record();
    studio.playback.play (0.5);
    CHECK (studio.findJournals().size() == 1);

    SUBCASE ("Closed with it saved")
    {
        studio.stop();
        CHECK (studio.findJournals().size() == 1); // the song isn't saved yet
        studio.song.reopen();
        CHECK (phazite::Project::findTakeJournals (file).empty());
    }

    SUBCASE ("Closed without saving")
    {
        studio.stop();
        REQUIRE (studio.song.reopenAs (TestSong::Reopening::withoutSaving));
        CHECK (phazite::Project::findTakeJournals (file).empty());
    }

    SUBCASE ("Closed while it records")
    {
        REQUIRE (studio.song.reopenAs (TestSong::Reopening::withoutSaving));
        CHECK (phazite::Project::findTakeJournals (file).empty());
    }

    SUBCASE ("Stopped in its count-in, where nothing is kept of it")
    {
        studio.stop();
        studio.song.setSwitch ("transport.countIn", true);
        studio.record();
        studio.playback.play (0.5);
        CHECK (studio.findJournals().size() == 2);
        studio.stop();
        CHECK (studio.findJournals().size() == 1);
    }

    // Last, as doctest doesn't hear of a part after one that leaves the test.
    SUBCASE ("Closed without saving while another program shows it: it stays, and brings nothing back")
    {
        studio.stop();
        const auto journal = studio.getJournal();

        {
            const phazite::test::HeldFile held (journal, phazite::test::HeldFile::Against::deletion);

            if (! held.works())
                return;

            REQUIRE (studio.song.reopenAs (TestSong::Reopening::withoutSaving));
        }

        REQUIRE (journal.existsAsFile());
        const auto back = phazite::recoverTakes (*phazite::getSession (studio.song.context), studio.song.getProject().getIDCountAsOpened());
        CHECK (back.tracks.isEmpty());
        CHECK (saysNoMore (back));
        CHECK (phazite::getClips (studio.song.context, studio.song.firstTrack).empty());
    }
}

TEST_CASE ("A take that stops Phazite each time it is put back is left out after the third, with its files kept, and told once")
{
    for (const auto notesAlone : { false, true })
    {
        CAPTURE (notesAlone);
        Studio studio;

        if (notesAlone)
        {
            studio.playWithKeys (studio.song.firstTrack);
        }
        else
        {
            studio.playWithKeys (studio.song.addTrack ("Keys")); // on which nothing is played
            studio.arm (studio.song.firstTrack);
        }

        studio.song.rename (studio.song.firstTrack, "Lead");
        studio.save();
        studio.record();

        if (notesAlone)
            studio.playNote (60, 0.1, 0.1);

        studio.playback.play (0.5);
        const juce::StringArray lead { "Lead" }, none;
        auto crashed = studio.crash();

        // Each time, Phazite stops right after it.
        for (int i = 0; i < phazite::mostRecoveries; ++i)
        {
            const auto back = studio.open (crashed);
            CHECK (back.tracks == lead);
            CHECK (saysNoMore (back));
            crashed = studio.crash();
        }

        const auto last = studio.open (crashed);
        CHECK (last.tracks.isEmpty());
        CHECK (last.setAside == (notesAlone ? none : lead));
        CHECK (last.notesSetAside == (notesAlone ? lead : none));
        CHECK_FALSE (studio.getHistory().canUndo());

        // Whatever is done with the song from then on, which counts further than it did as the take was put into it.
        studio.song.addTrack ("Another");
        studio.save();
        const auto after = studio.open (studio.crash());
        CHECK (after.tracks.isEmpty());
        CHECK (saysNoMore (after));
        CHECK (studio.readSounds().size() == (notesAlone ? 0 : 1));
        CHECK (studio.findJournals().size() == 1);

        if (notesAlone)
            continue;

        // Its sound put into the song by hand is the song's, and what the take wrote down goes.
        studio.song.addAudioClip (studio.song.addTrack ("By hand"), findSound (studio.getFile()), 0.0);
        studio.save();
        const auto byHand = studio.open (studio.crash());
        CHECK (byHand.tracks.isEmpty());
        CHECK (saysNoMore (byHand));
        CHECK (studio.readSounds().size() == 1);
        CHECK (studio.findJournals().empty());
    }
}

TEST_CASE ("A take whose files another program holds as its project opens waits for the next time")
{
    Studio studio;
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.record();
    studio.playback.play (0.5);

    SUBCASE ("Cut off as it recorded")
    {
        const auto crashed = studio.crash();

        for (const auto& file : { phazite::Project::findTakeJournals (crashed).front(), findSound (crashed) })
        {
            const phazite::test::HeldFile held (file);

            if (! held.works())
                return;

            const auto back = studio.open (crashed);
            CHECK (back.tracks.isEmpty());
            CHECK (back.isOneWaiting);
            CHECK (back.lostSound.isEmpty());
            CHECK (file.existsAsFile());
        }

        CHECK (studio.open (crashed).tracks == juce::StringArray { "Voice" });
    }

    SUBCASE ("Cut off before it had written down where it starts, as the window stood still")
    {
        studio.playback.play (1.0);
        const auto crashed = studio.crash();
        const auto journal = phazite::Project::findTakeJournals (crashed).front();
        REQUIRE (journal.replaceWithText (journal.loadFileAsString().upToFirstOccurrenceOf ("\n", true, false), false, false, "\n"));

        {
            const phazite::test::HeldFile held (findSound (crashed));

            if (! held.works())
                return;

            CHECK (studio.open (crashed).lostSound.isEmpty());
        }

        CHECK (studio.open (crashed).lostSound == juce::StringArray { "Voice" });
    }
}

TEST_CASE ("A take that had to wait comes back though the song was changed and saved without it, whichever of its files was held")
{
    // It had been in the song once, whose count of IDs is past its clip's now, as if the user had taken it out.
    for (const auto isJournalHeld : { false, true })
        for (const auto crashesAgain : { false, true })
        {
            CAPTURE (isJournalHeld);
            CAPTURE (crashesAgain);
            Studio studio;
            studio.arm (studio.song.addTrack ("Voice"));
            studio.save();
            studio.record();
            studio.playback.play (0.5);
            studio.stop();
            const auto crashed = studio.crash();

            {
                const phazite::test::HeldFile held (isJournalHeld ? phazite::Project::findTakeJournals (crashed).front()
                                                                  : findSound (crashed));

                if (! held.works())
                    return;

                CHECK (studio.open (crashed).isOneWaiting);
            }

            studio.song.addTrack ("Another");
            studio.save();
            const auto back = studio.open (crashesAgain ? studio.crash() : crashed);
            CHECK (back.tracks == juce::StringArray { "Voice" });
            CHECK (saysNoMore (back));
        }
}

TEST_CASE ("A take that the song has isn't put back the next time where its journal couldn't be read as the song opened")
{
    // Notes alone, which no sound file says that the song has.
    for (const auto crashesAgain : { false, true })
    {
        CAPTURE (crashesAgain);
        Studio studio;
        studio.playWithKeys (studio.song.firstTrack);
        studio.save();
        studio.record();
        studio.playNote (60, 0.25, 0.25);
        studio.stop();
        studio.save();
        const auto crashed = studio.crash();

        {
            const phazite::test::HeldFile held (phazite::Project::findTakeJournals (crashed).front());

            if (! held.works())
                return;

            CHECK (studio.open (crashed).isOneWaiting); // for all that Phazite knows
        }

        const auto back = studio.open (crashesAgain ? studio.crash() : crashed);
        CHECK (back.tracks.isEmpty());
        CHECK (saysNoMore (back));
        CHECK (studio.findJournals().empty());
        const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (phazite::getNotes (studio.song.context, { clips[0].id }).size() == 1);
    }
}

TEST_CASE ("A take that had to wait goes on no track that the song got meanwhile, though that has the ID its own had")
{
    Studio studio;
    studio.save();
    const auto voice = studio.arm (studio.song.addTrack ("Voice")); // which the project's file hasn't
    studio.record();
    studio.playback.play (0.5);
    const auto crashed = studio.crash();

    {
        const phazite::test::HeldFile held (findSound (crashed));

        if (! held.works())
            return;

        CHECK (studio.open (crashed).isOneWaiting);
    }

    REQUIRE (studio.song.addTrack ("Guitar") == voice);
    const auto getTracksWithClips = [&studio]
    {
        juce::StringArray names;

        for (const auto track : phazite::getAllPlaylistTracks (studio.song.context))
            for (const auto& clip : phazite::getClips (studio.song.context, track))
                names.add (phazite::getTrackName (studio.getSong(), track) + " at " + juce::String (clip.range.getStart().inBeats()));

        return names;
    };

    SUBCASE ("The song saved with that track")
    {
        studio.save();
        CHECK (studio.open (studio.crash()).tracks == juce::StringArray { "Voice" });
        CHECK (getTracksWithClips() == juce::StringArray { "Voice at 0" });
        CHECK (phazite::getClips (studio.song.context, voice).empty());
    }

    SUBCASE ("That track lost in another crash, with a take of its own: each goes on one of its own")
    {
        studio.arm (voice);
        phazite::movePlayhead (studio.song.context, at (8.0));
        studio.record();
        studio.playback.play (0.5);
        const auto back = studio.open (studio.crash());
        CHECK (back.tracks == juce::StringArray { "Voice", "Guitar" });
        CHECK (saysNoMore (back));
        CHECK (getTracksWithClips() == juce::StringArray { "Voice at 0", "Guitar at 8" });
    }
}

TEST_CASE ("A take waits too where its journal or its sound file can be read alone: no try goes uncounted, and no sound is cut short")
{
    Studio studio;
    const auto voice = studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.record();
    studio.playback.play (0.5);
    const auto crashed = studio.crash();
    const auto sound = findSound (crashed);

    for (const auto& file : { phazite::Project::findTakeJournals (crashed).front(), sound })
    {
        const auto before = readBytes (sound);
        REQUIRE (file.setReadOnly (true));
        const auto isBound = juce::FileOutputStream (file).failedToOpen(); // not a user above permissions, such as root
        const auto back = isBound ? studio.open (crashed) : phazite::RecoveredTakes();
        REQUIRE (file.setReadOnly (false));

        if (! isBound)
            return;

        CHECK (back.tracks.isEmpty());
        CHECK (back.isOneWaiting);
        CHECK ((readBytes (sound) == before));
    }

    CHECK (studio.open (crashed).tracks == juce::StringArray { "Voice" });
    const auto clips = phazite::getClips (studio.song.context, voice);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (1.0 - EnginePlayback::blockSize / samplesPerBeat).epsilon (0.001));
}

TEST_CASE ("A take cut off as its sound file's header was brought up to date comes back whole")
{
    // In its first second, when the header still says that there is no sound: of its two lengths, the file's is written first.
    Studio studio;
    const auto voice = studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.record();
    studio.playback.play (0.5);
    const auto crashed = studio.crash();
    const auto sound = findSound (crashed);
    auto bytes = readBytes (sound);
    REQUIRE (juce::ByteOrder::littleEndianInt (juce::addBytesToPointer (bytes.getData(), headerBytes - 4)) == 0);
    setNumber (bytes, 4, (juce::uint32) bytes.getSize() - 8);
    REQUIRE (sound.replaceWithData (bytes.getData(), bytes.getSize()));

    const auto back = studio.open (crashed);
    CHECK (back.tracks == juce::StringArray { "Voice" });
    CHECK (saysNoMore (back));
    const auto clips = phazite::getClips (studio.song.context, voice);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (1.0 - EnginePlayback::blockSize / samplesPerBeat).epsilon (0.001));
}

TEST_CASE ("The sound of a take whose file a power cut left without its header, or with nothing in it, is said to be missing, once")
{
    enum class Left
    {
        noHeader,
        nothing,
        noSound
    };

    for (const auto withNotes : { true, false })
        for (const auto left : { Left::noHeader, Left::nothing, Left::noSound })
        {
            CAPTURE (withNotes);
            CAPTURE ((int) left);
            Studio studio;

            if (withNotes)
                studio.playWithKeys (studio.song.firstTrack);

            studio.arm (studio.song.addTrack ("Voice"));
            studio.save();
            studio.record();

            if (withNotes)
                studio.playNote (60, 0.25, 0.25);

            studio.playback.play (1.5);
            const auto crashed = studio.crash();
            const auto sound = findSound (crashed);
            auto bytes = readBytes (sound);

            if (left == Left::noHeader)
                std::memset (bytes.getData(), 0, (std::size_t) headerBytes);
            else
                bytes.setSize (left == Left::nothing ? 0 : (std::size_t) headerBytes);

            REQUIRE (sound.deleteFile());
            REQUIRE (sound.create().wasOk());
            REQUIRE (sound.appendData (bytes.getData(), bytes.getSize()));

            // What was played comes back without it.
            const auto back = studio.open (crashed);
            CHECK (back.tracks.size() == (withNotes ? 1 : 0));
            CHECK (back.lostSound == juce::StringArray { "Voice" });
            CHECK (studio.getHistory().canUndo() == withNotes);
            CHECK (sound.getSize() == (juce::int64) bytes.getSize());

            if (withNotes)
                studio.save();

            const auto after = studio.open (studio.crash());
            CHECK (after.tracks.isEmpty());
            CHECK (saysNoMore (after));
            CHECK (studio.readSounds().size() == 1);
            CHECK (studio.findJournals().size() == (withNotes ? 0 : 1)); // which says whose the sound file is
        }
}

TEST_CASE ("A take that a power cut cuts off within its first second, before any of its sound got to the drive, leaves nothing behind")
{
    Studio studio; // whose file has the first track alone
    studio.arm (studio.song.addTrack ("Voice"));
    studio.record();
    studio.playback.play (0.5);
    const auto crashed = studio.crash();
    const auto sound = findSound (crashed);
    auto bytes = readBytes (sound);
    bytes.setSize ((std::size_t) headerBytes);
    REQUIRE (sound.replaceWithData (bytes.getData(), bytes.getSize()));

    const auto back = studio.open (crashed);
    CHECK (back.tracks.isEmpty());
    CHECK (saysNoMore (back));
    CHECK (studio.findJournals().empty());
    CHECK (studio.readSounds().empty());
    CHECK (phazite::getAllPlaylistTracks (studio.song.context).size() == 1); // no track made for it
    CHECK_FALSE (studio.getHistory().canUndo());
}

TEST_CASE ("The sound of a take that wrote down nothing of where it started, as the window stood still, is said to be missing, once")
{
    Studio studio;
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    studio.record();
    studio.playback.play (1.5);
    const auto crashed = studio.crash();
    const auto journal = phazite::Project::findTakeJournals (crashed).front();
    const auto firstLine = journal.loadFileAsString().upToFirstOccurrenceOf ("\n", true, false);
    REQUIRE (journal.replaceWithText (firstLine, false, false, "\n"));

    const auto back = studio.open (crashed);
    CHECK (back.tracks.isEmpty());
    CHECK (back.lostSound == juce::StringArray { "Voice" });

    // Its file plays all of it.
    const auto sound = findSound (crashed);
    juce::WavAudioFormat format;
    const std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (sound.createInputStream().release(), true));
    REQUIRE (reader != nullptr);
    CHECK (reader->lengthInSamples == (sound.getSize() - headerBytes) / frameBytes);
    CHECK (reader->lengthInSamples > (juce::int64) EnginePlayback::sampleRate);

    const auto after = studio.open (studio.crash());
    CHECK (after.tracks.isEmpty());
    CHECK (saysNoMore (after));
    CHECK (studio.readSounds().size() == 1);
}

TEST_CASE ("What is played on no track while an input records isn't written down for its take")
{
    Studio studio;
    studio.arm (studio.song.addTrack ("Voice"));
    studio.save();
    phazite::getSession (studio.song.context)->setLiveTrack ({});
    studio.record();
    studio.playNote (60, 0.25, 0.25);
    studio.playback.play (0.25);
    studio.stop();
    const auto journal = phazite::readTakeJournal (studio.getJournal());
    REQUIRE (journal.has_value());
    CHECK (journal->played.empty());
    CHECK (journal->placed.has_value());

    // So one that is taken out, and the song saved without it, stays out.
    phazite::undo (studio.getSong());
    studio.song.rename (studio.song.firstTrack, "Keys"); // something to save
    studio.save();
    CHECK (studio.open (studio.crash()).tracks.isEmpty());
}

TEST_CASE ("A take comes back whatever its track is called, its sound file in the project's folder")
{
    for (const auto* name : { ".hidden", "~Lead", "~", "..", "a/b\\c:d", "CON", "Voice" })
    {
        CAPTURE (juce::String (name));
        Studio studio;
        studio.arm (studio.song.addTrack (name));
        studio.save();
        studio.record();
        studio.playback.play (0.5);
        const auto crashed = studio.crash(); // by when all of the sound is written: a file read as it grows isn't read whole
        CHECK (studio.readSounds().size() == 1);
        CHECK (studio.open (crashed).tracks == juce::StringArray { name });
        CHECK (studio.readSounds().size() == 1);
    }
}

TEST_CASE ("A take records as ever where nothing can be written down of it")
{
    Studio studio;
    studio.arm (studio.song.firstTrack);

    // A file where the journal's folder goes.
    const auto backups = studio.getFile().getSiblingFile ("Backups");
    REQUIRE (backups.deleteRecursively());
    REQUIRE (backups.create().wasOk());

    studio.record();
    studio.playback.play (1.6); // 300 blocks
    CHECK (studio.findJournals().empty());
    studio.stop();
    const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (3.2 - EnginePlayback::blockSize / samplesPerBeat));
    REQUIRE (backups.deleteFile());
}

TEST_CASE ("A project finds what its own takes wrote down, not another project's in the same folder")
{
    phazite::test::TemporaryFolder temp;
    const auto song = temp.folder.getChildFile ("Song.phazite");
    const auto backups = temp.folder.getChildFile ("Backups");

    const auto first = phazite::Project::getNewTakeJournalFile (song);
    CHECK (first.getParentDirectory() == backups);
    REQUIRE (first.create().wasOk());
    const auto second = phazite::Project::getNewTakeJournalFile (song);
    CHECK (second != first);
    REQUIRE (second.create().wasOk());

    for (const auto* other :
         { "Song 2 (recording 2026-12-31 10-00-00).jsonl", "Song (recording 2026) (recording 2026-12-31 10-00-00).jsonl",
           "Song (recording).jsonl", "Song (autosave).phazite", "Song (recording 2026-12-31 10-00-00).phazite" })
        REQUIRE (backups.getChildFile (other).create().wasOk());

    CHECK (phazite::Project::findTakeJournals (song) == std::vector<juce::File> { std::min (first, second), std::max (first, second) });
    CHECK (phazite::Project::findTakeJournals (temp.folder.getChildFile ("Song 2.phazite")).size() == 1);
}

//==============================================================================
namespace
{
// A take's journal with something of all it can say.
phazite::TakeJournal makeWholeJournal()
{
    using Type = phazite::devices::NoteEvent::Type;
    phazite::TakeJournal take;
    take.made = 1798700000000;
    take.rate = 48000.0;
    take.tempos = { { 0.0, 120.0, 0.0f }, { 8.0, 97.5, 1.0f } };
    take.signatures = { { 0.0, 4, 4 }, { 16.0, 7, 8 } };
    take.punch = phazite::BeatRange (at (4.0), at (8.5));
    take.loop = phazite::BeatRange (at (4.0), at (8.5));
    take.keepsFrom = at (5.0);
    take.audioShift = 312;
    take.midiShift = -20;
    take.afterJump = true;
    take.midi = phazite::TakeJournal::Track { phazite::TrackID::fromRaw (12), juce::String::fromUTF8 ("Fl\xc3\xbcgel \"1\"") };
    take.held = { { {}, phazite::ControlKind::controller, 64, 127, 1 }, { {}, phazite::ControlKind::pitchWheel, 0, 9000, 16 } };
    take.inputs = { { { phazite::TrackID::fromRaw (13), "Voice" }, "Voice 1.wav" },
                    { { phazite::TrackID::fromRaw (14), "" }, "Guitar.wav" } };
    take.start = phazite::TakeJournal::Start { 96000, 1234567 };
    take.length = 480000;
    const auto track = (std::int64_t) take.midi->id.getRaw();
    take.played = { { track, { Type::noteOn, 0, 60, 102.0f / 127.0f, 0 }, 1234600 },
                    { track, { Type::controller, 0, 64, 1.0f, 2 }, 1234700 },
                    { track, { Type::pitchBend, 0, 0, -0.5f, 0 }, 1234800 },
                    { track, { Type::channelPressure, 0, 0, 40.0f / 127.0f, 0 }, 1234900 },
                    { track, { Type::aftertouch, 0, 60, 41.0f / 127.0f, 15 }, 1235000 },
                    { track, { Type::programChange, 0, 5, 0.0f, 0 }, 1235100 },
                    { track, { Type::noteOff, 0, 60, 0.0f, 0 }, 1235200 },
                    { track, { Type::allNotesOff, 0, 0, 0.0f, 0 }, 1235300 } };
    take.waitedFrom = 30;
    take.placed = 40;
    take.tries = 2;
    take.isSetAside = true;
    return take;
}
} // namespace

TEST_CASE ("A take's journal says how hard each note was played, as a keyboard sends it")
{
    auto take = makeWholeJournal();
    take.played.clear();

    for (int velocity = 1; velocity <= 127; ++velocity)
        take.played.push_back ({ 12, *phazite::engine::toNoteEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) velocity), 0), 0 });

    const auto read = phazite::readTakeJournal (phazite::writeTakeJournal (take));
    REQUIRE (read.has_value());
    REQUIRE (read->played.size() == 127);

    for (int velocity = 1; velocity <= 127; ++velocity)
        CHECK (juce::roundToInt (read->played[(std::size_t) velocity - 1].event.value * 127.0f) == velocity);
}

TEST_CASE ("A take's journal reads back as it was written, and cut off anywhere, as far as its last whole line")
{
    const auto text = phazite::writeTakeJournal (makeWholeJournal());
    const auto read = phazite::readTakeJournal (text);
    REQUIRE (read.has_value());
    CHECK (read->bytes == text.size());
    CHECK (phazite::writeTakeJournal (*read) == text);
    CHECK (read->midi->name == juce::String::fromUTF8 ("Fl\xc3\xbcgel \"1\""));
    CHECK (read->played.size() == 8);
    CHECK (read->keepsFrom == std::optional (at (5.0)));
    CHECK (read->tries == 2);
    CHECK (read->isSetAside);
    CHECK (read->placed == std::optional<std::uint64_t> (40));
    CHECK (read->waitedFrom == std::optional<std::uint64_t> (30));

    const auto firstLine = text.find ('\n') + 1;

    for (std::size_t length = 0; length < text.size(); ++length)
    {
        const auto cut = std::string_view (text).substr (0, length);
        const auto whole = cut.rfind ('\n') == std::string_view::npos ? 0 : cut.rfind ('\n') + 1;
        const auto journal = phazite::readTakeJournal (cut);
        CAPTURE (length);
        REQUIRE (journal.has_value() == (length >= firstLine));

        if (journal.has_value())
            REQUIRE (journal->bytes == whole);
    }
}

TEST_CASE ("A take's journal says how often it was tried to put it back, anew once it had to wait, and that it is left out")
{
    using phazite::TakeFate;
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Take.jsonl");
    auto take = makeWholeJournal();
    take.tries = 0;
    take.isSetAside = false;
    take.waitedFrom.reset();
    const auto text = phazite::writeTakeJournal (take);
    REQUIRE (file.replaceWithData (text.data(), text.size()));
    auto known = phazite::readTakeJournal (file);
    REQUIRE (known.has_value());

    // Where it had to wait more than once, the least the song counted then: what it had as it opened, it has had since.
    struct Step
    {
        TakeFate fate;
        std::uint64_t idCount;
        int tries;
        bool isPlaced, isSetAside;
        std::uint64_t waitedFrom;
    };

    for (const auto& [fate, idCount, tries, isPlaced, isSetAside, waitedFrom] :
         { Step { TakeFate::tried, 0, 1, true, false, 0 }, Step { TakeFate::tried, 0, 2, true, false, 0 },
           Step { TakeFate::waits, 50, 0, false, false, 50 }, Step { TakeFate::tried, 0, 1, false, false, 50 },
           Step { TakeFate::waits, 60, 0, false, false, 50 }, Step { TakeFate::waits, 45, 0, false, false, 45 },
           Step { TakeFate::setAside, 0, 0, false, true, 45 } })
    {
        CAPTURE ((int) fate);
        CAPTURE (idCount);
        REQUIRE (phazite::addToJournal (file, *known, fate, idCount));
        const auto read = phazite::readTakeJournal (file);
        REQUIRE (read.has_value());

        // As it is known here, and as it reads.
        for (const auto* now : { &std::as_const (*known), &*read })
        {
            CHECK (now->tries == tries);
            CHECK (now->placed.has_value() == isPlaced);
            CHECK (now->isSetAside == isSetAside);
            CHECK (now->waitedFrom.value_or (0) == waitedFrom);
            CHECK (now->bytes == (std::size_t) file.getSize());
        }
    }
}

TEST_CASE ("What no take writes ends the reading of its journal: nothing after it counts, and no number is one a take can't have")
{
    const auto whole = makeWholeJournal();
    const auto text = phazite::writeTakeJournal (whole);
    const auto begun = text.substr (0, text.find ('\n') + 1);

    // After the first line and a note.
    const std::string note = "[\"on\",1234600,60,102,1]\n", after = "[\"on\",1234700,62,102,1]\n";
    REQUIRE (phazite::readTakeJournal (begun + note + after)->played.size() == 2);

    for (const auto* line : { "",
                              "x",
                              "{}",
                              "[]",
                              "[1]",
                              "[\"on\"]",
                              "[\"on\",1234600,60,102]",
                              "[\"on\",1234600,60,102,1,1]",
                              "[\"on\",-1,60,102,1]",
                              "[\"on\",1234600,128,102,1]",
                              "[\"on\",1234600,60,0,1]",
                              "[\"on\",1234600,60,128,1]",
                              "[\"on\",1234600,60,102,0]",
                              "[\"on\",1234600,60,102,17]",
                              "[\"on\",\"1234600\",60,102,1]",
                              "[\"on\",1e300,60,102,1]",
                              "[\"off\",1234600,60]",
                              "[\"off\",1234600,-1,1]",
                              "[\"alloff\"]",
                              "[\"control\",1234600,\"wheel\",1,1,1]",
                              "[\"control\",1234600,\"controller\",128,1,1]",
                              "[\"start\",0]",
                              "[\"start\",-1,0]",
                              "[\"length\",-1]",
                              "[\"length\"]",
                              "[\"length\",1,2]",
                              "[\"placed\",0]",
                              "[\"placed\"]",
                              "[\"placed\",2305843009213693952]", // past what a song counts on from: 2^61
                              "[\"waits\"]",
                              "[\"waits\",0]",
                              "[\"waits\",10,10]",
                              "[\"waits\",2305843009213693952]",
                              "[\"try\",1]",
                              "[\"setAside\",1]",
                              "[\"something\"]",
                              "[\"take\",{}]" })
    {
        CAPTURE (juce::String (line));
        const auto read = phazite::readTakeJournal (begun + note + line + "\n" + after);
        REQUIRE (read.has_value());
        CHECK (read->played.size() == 1);
        CHECK (read->bytes == begun.size() + note.size());
        CHECK_FALSE (read->start.has_value());
        CHECK (read->length == 0);
        CHECK_FALSE (read->placed.has_value());
        CHECK_FALSE (read->waitedFrom.has_value());
        CHECK (read->tries == 0);
        CHECK_FALSE (read->isSetAside);
    }

    // Something played in a take that records no track's live MIDI.
    auto inputsAlone = whole;
    inputsAlone.midi.reset();
    const auto alone = phazite::writeTakeJournal (inputsAlone);
    const auto read = phazite::readTakeJournal (alone.substr (0, alone.find ('\n') + 1) + note + "[\"length\",5]\n");
    REQUIRE (read.has_value());
    CHECK (read->played.empty());
    CHECK (read->length == 0);

    // A second start: the take starts once.
    CHECK (phazite::readTakeJournal (begun + "[\"start\",5,6]\n[\"start\",7,8]\n")->start->sample == 5);

    // The first line, with one of its parts changed or gone.
    const auto check = [&begun] (const std::string& part, const std::string& instead)
    {
        CAPTURE (juce::String (instead));
        auto changed = begun;
        const auto where = changed.find (part);
        REQUIRE (where != std::string::npos);
        changed.replace (where, part.size(), instead);
        CHECK_FALSE (phazite::readTakeJournal (changed).has_value());
    };

    check ("\"take\"", "\"song\"");
    check ("\"rate\":48000.0", "\"rate\":0.0");
    check ("\"rate\":48000.0", "\"rate\":\"48000\"");
    check ("\"audioShift\":312", "\"shift\":312");
    check ("[8.0,97.5,1.0]", "[8.0,0.0,1.0]");
    check ("[8.0,97.5,1.0]", "[-8.0,97.5,1.0]");
    check ("[8.0,97.5,1.0]", "[8.0,97.5,2.0]");
    check ("[16.0,7,8]", "[16.0,7,3]");
    check ("\"punch\":[4.0,8.5]", "\"punch\":[8.5,4.0]");
    check ("\"loop\":[4.0,8.5]", "\"loop\":4.0");
    check ("\"keepsFrom\":5.0", "\"keepsFrom\":-5.0");
    check ("\"keepsFrom\":5.0", "\"keepsFrom\":\"5.0\"");
    check ("\"keepsFrom\":5.0", "\"keepsFrom\":2000000.0");
    check ("\"track\":13", "\"track\":0");
    check ("\"afterJump\":true", "\"afterJump\":1");

    // No file outside the recordings folder, nor any that is no sound.
    for (const auto* name : { "../Voice.wav", "/Voice.wav", "a/Voice.wav", "C:Voice.wav", "a\\\\Voice.wav", "~Voice.wav", "~/Voice.wav",
                              "Voice.phazite", ".", "..", "" })
        check ("\"Voice 1.wav\"", '"' + std::string (name) + '"');
}

TEST_CASE ("A take's journal holds a controller as the take keeps it: no value twice in a row, and at most one a millisecond")
{
    phazite::test::TemporaryFolder temp;
    const auto project = temp.folder.getChildFile ("Song.phazite");
    const auto song = phazite::createSong (project);
    phazite::TakeJournals journals (*song);

    auto take = makeWholeJournal(); // at 48 kHz: 48 samples a millisecond
    take.start.reset();
    take.length = 0;
    take.played.clear();
    take.placed.reset();
    take.tries = 0;
    take.isSetAside = false;

    const auto writer = journals.begin (take);
    REQUIRE (writer != nullptr);
    const auto play = [&writer] (const juce::MidiMessage& message, std::int64_t clock)
    { writer->addPlayed (*phazite::engine::toNoteEvent (message, 0), clock); };
    const auto turnWheel = [&play] (int value, std::int64_t clock) { play (juce::MidiMessage::controllerEvent (1, 1, value), clock); };

    turnWheel (10, 1000);
    turnWheel (10, 1100);
    turnWheel (11, 1200);
    turnWheel (12, 1230);
    play (juce::MidiMessage::noteOn (1, 60, 0.8f), 1235);
    writer->addLength (500);
    writer->write();
    turnWheel (13, 1240); // within a millisecond of one that is written already
    writer->write();
    journals.waitUntilWritten();

    const auto files = phazite::Project::findTakeJournals (project);
    REQUIRE (files.size() == 1);
    const auto read = phazite::readTakeJournal (files.front());
    REQUIRE (read.has_value());
    std::vector<int> values, clocks;

    for (const auto& played : read->played)
    {
        if (played.event.type != phazite::devices::NoteEvent::Type::controller)
            continue;

        values.push_back (juce::roundToInt (played.event.value * 127.0f));
        clocks.push_back ((int) played.clock);
    }

    CHECK (values == std::vector<int> { 10, 12, 13 });
    CHECK (clocks == std::vector<int> { 1000, 1200, 1240 });

    // How long it is comes after what was played by then: cut off between the two, it isn't said to be longer than that.
    const auto text = files.front().loadFileAsString();
    CHECK (text.indexOf ("[\"on\"") > 0);
    CHECK (text.indexOf ("[\"length\"") > text.indexOf ("[\"on\""));
}

TEST_CASE (
    "A very long journal holds each controller's last value of each time it is written, so that no pedal is lost however long it gets")
{
    phazite::test::TemporaryFolder temp;
    const auto project = temp.folder.getChildFile ("Song.phazite");
    const auto song = phazite::createSong (project);
    phazite::TakeJournals journals (*song, 100); // shorter than its first line
    const auto writer = journals.begin (makeWholeJournal());
    REQUIRE (writer != nullptr);
    const auto turn = [&writer] (int number, int value, std::int64_t clock)
    { writer->addPlayed (*phazite::engine::toNoteEvent (juce::MidiMessage::controllerEvent (1, number, value), 0), clock); };

    turn (1, 10, 100'000);
    turn (1, 20, 200'000);
    turn (64, 127, 210'000);
    turn (1, 30, 300'000);
    turn (64, 0, 310'000);
    turn (64, 127, 320'000);
    writer->write();
    turn (64, 0, 400'000);
    turn (1, 40, 410'000);
    writer->write();
    journals.waitUntilWritten();

    const auto read = phazite::readTakeJournal (phazite::Project::findTakeJournals (project).front());
    REQUIRE (read.has_value());
    const auto first = makeWholeJournal().played.size(); // which were there as it began
    std::vector<std::pair<int, int>> values;             // the controller, and its value

    for (auto i = first; i < read->played.size(); ++i)
        values.emplace_back (read->played[i].event.number, juce::roundToInt (read->played[i].event.value * 127.0f));

    CHECK ((values == std::vector<std::pair<int, int>> { { 1, 30 }, { 64, 127 }, { 64, 0 }, { 1, 40 } })); // not printed
}

TEST_CASE ("A journal that can't be written for a while, as the drive is full, goes on after its last whole line, with nothing left out")
{
    phazite::test::TemporaryFolder temp;
    const auto project = temp.folder.getChildFile ("Song.phazite");
    const auto song = phazite::createSong (project);
    phazite::TakeJournals journals (*song);
    auto take = makeWholeJournal();
    take.played.clear();
    take.placed.reset();
    take.tries = 0;
    take.isSetAside = false;
    const auto writer = journals.begin (take);
    REQUIRE (writer != nullptr);
    journals.waitUntilWritten();
    const auto file = phazite::Project::findTakeJournals (project).front();
    const auto length = file.getSize();

    const auto play = [&writer] (int pitch)
    { writer->addPlayed (*phazite::engine::toNoteEvent (juce::MidiMessage::noteOn (1, pitch, 0.8f), 0), 2'000'000 + pitch); };
    const auto getPitches = [&file]
    {
        std::vector<int> pitches;

        for (const auto& played : phazite::readTakeJournal (file).value_or (phazite::TakeJournal {}).played)
            pitches.push_back (played.event.number);

        return pitches;
    };

    SUBCASE ("While its take records")
    {
        {
            const phazite::test::FullDrive full (length + 9); // within the next line

            if (! full.works())
                return;

            play (60);
            writer->write (true);
            play (62);
            writer->write();
            journals.waitUntilWritten();
        }

        CHECK (file.getSize() == length + 9);
        play (64);
        writer->write(); // not tried again at each note: where the drive is gone, a try can take seconds
        journals.waitUntilWritten();
        CHECK (getPitches().empty());
        writer->write (true);
        journals.waitUntilWritten();
        CHECK (getPitches() == std::vector<int> { 60, 62, 64 });
        play (65);
        writer->write();
        journals.waitUntilWritten();
        CHECK (getPitches() == std::vector<int> { 60, 62, 64, 65 });
    }

    SUBCASE ("As its take is put into the song, with room for that alone: what comes back must not be there twice")
    {
        {
            const phazite::test::FullDrive full (length + 20);

            if (! full.works())
                return;

            play (60);
            play (62);
            writer->addPlaced (77);
            journals.waitUntilWritten();
        }

        CHECK (getPitches().empty());
        CHECK (phazite::readTakeJournal (file)->placed == std::optional<std::uint64_t> (77));
    }

    SUBCASE ("As its take is put into the song, with no room for that either: the journal goes")
    {
        {
            const phazite::test::FullDrive full (length + 3);

            if (! full.works())
                return;

            writer->addPlaced (77);
            journals.waitUntilWritten();
        }

        CHECK_FALSE (file.exists());
    }
}

TEST_CASE ("What looks like a take's journal but is none deletes no sound and changes no file elsewhere")
{
    // As in a project from someone else.
    phazite::test::TemporaryFolder elsewhere;
    Studio studio;
    studio.save();
    const auto crashed = studio.crash();
    const auto journal = phazite::Project::getNewTakeJournalFile (crashed);
    const auto sound = crashed.getSiblingFile ("Audio").getChildFile ("Kept.wav");
    REQUIRE (sound.getParentDirectory().createDirectory().wasOk());
    const auto bytes = writeTakeFile (sound, 1, 1000);

    auto take = makeWholeJournal();
    take.midi.reset();
    take.played.clear();
    take.placed.reset();
    take.tries = 0;
    take.isSetAside = false;
    take.afterJump = false;
    take.length = 1000;
    take.inputs = { { { studio.song.firstTrack, "Voice" }, "Kept.wav" } };
    take.audioShift = 0;
    take.start->sample = 1'000'000;

    SUBCASE ("One that says it was recorded round a range, far from it: silence before what is kept, longer than the sound")
    {
        take.punch.reset();
    }

    SUBCASE ("One that says it was punched in elsewhere")
    {
        take.loop.reset();
    }

    SUBCASE ("One that says nothing of where it started")
    {
        take.start.reset();
    }

    const auto text = phazite::writeTakeJournal (take);
    REQUIRE (journal.replaceWithData (text.data(), text.size()));

#if ! JUCE_WINDOWS // where making a link to a file asks for rights of its own
    // And one that is a link, to anything.
    const auto diary = elsewhere.folder.getChildFile ("Diary.txt");
    REQUIRE (diary.replaceWithText ("Dear diary"));
    const auto link = phazite::Project::getNewTakeJournalFile (crashed);
    REQUIRE (link != journal);
    REQUIRE (diary.createSymbolicLink (link, false));
#endif

    const auto back = studio.open (crashed);
    CHECK (back.tracks.isEmpty());
    CHECK (saysNoMore (back));
    CHECK (studio.findJournals().empty()); // which waits until what was put back has let go of its journal
    CHECK_FALSE (journal.exists());
    REQUIRE (sound.existsAsFile());
    CHECK ((readBytes (sound) == bytes));

#if ! JUCE_WINDOWS
    CHECK (diary.loadFileAsString() == "Dear diary");
    CHECK (link.isSymbolicLink());
#endif
}

TEST_CASE ("A take's journal goes in the backups' folder of its project, which is made where the project's own is there still")
{
    phazite::test::TemporaryFolder temp;

    for (const auto isThere : { true, false }) // or on a drive that was pulled out
    {
        CAPTURE (isThere);
        const auto project = temp.folder.getChildFile (isThere ? "There" : "Gone").getChildFile ("Song.phazite");
        const auto folder = project.getParentDirectory();

        if (isThere)
            REQUIRE (folder.createDirectory().wasOk());

        const auto song = phazite::createSong (project);
        phazite::TakeJournals journals (*song);
        const auto writer = journals.begin (makeWholeJournal());
        journals.waitUntilWritten();
        CHECK (folder.exists() == isThere);
        CHECK (phazite::Project::findTakeJournals (project).size() == (isThere ? 1 : 0));
    }
}

TEST_CASE ("What a journal says of a take past the longest song there is brings nothing back, and goes")
{
    for (const auto isInSong : { true, false })
    {
        CAPTURE (isInSong);
        Studio studio;
        studio.save();
        const auto crashed = studio.crash();

        auto take = makeWholeJournal();
        take.midi->id = studio.song.firstTrack;
        take.inputs.clear();
        take.punch.reset();
        take.loop.reset();
        take.keepsFrom.reset();
        take.placed.reset();
        take.tries = 0;
        take.isSetAside = false;
        take.start->sample = isInSong ? 96000 : (std::int64_t) 1 << 49;
        const auto text = phazite::writeTakeJournal (take);
        REQUIRE (phazite::Project::getNewTakeJournalFile (crashed).replaceWithData (text.data(), text.size()));

        CHECK (studio.open (crashed).tracks.isEmpty() != isInSong);
        CHECK (phazite::getClips (studio.song.context, studio.song.firstTrack).size() == (isInSong ? 1 : 0));
        CHECK (studio.findJournals().size() == (isInSong ? 1 : 0));
    }
}

//==============================================================================
namespace
{
// What is said of a take's sound file that plays so much.
phazite::TakeSound plays (std::int64_t frames)
{
    return { phazite::TakeSound::State::plays, frames };
}
} // namespace

TEST_CASE ("A sound file's header is put right from how long the file is, whatever it said, and the file is as Stop would have left it")
{
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Take.wav");

    for (const auto channels : { 1, 2 })
        for (const auto frames : { 0, 1, 2, 999, 1000 })
        {
            CAPTURE (channels);
            CAPTURE (frames);
            const auto whole = writeTakeFile (file, channels, frames);
            const auto sound = (juce::int64) frames * channels * frameBytes;
            REQUIRE ((juce::int64) whole.getSize() == headerBytes + sound + (sound & 1));

            // As it is: nothing changes.
            CHECK (phazite::mendWavFile (file) == plays (frames));
            CHECK ((readBytes (file) == whole));

            // The lengths of a file just begun, of one written on since, and of one that never got as far.
            for (const auto said :
                 { (juce::uint32) 0, (juce::uint32) std::min<juce::int64> (sound, 300), (juce::uint32) sound + 6000u, 0xffffffffu })
            {
                CAPTURE (said);
                auto cut = whole;
                setNumber (cut, 4, said + (said & 1) + (juce::uint32) headerBytes - 8);
                setNumber (cut, (std::size_t) headerBytes - 4, said);
                REQUIRE (file.replaceWithData (cut.getData(), cut.getSize()));
                CHECK (phazite::mendWavFile (file) == plays (frames));
                CHECK ((readBytes (file) == whole));

                // And one that ends without the byte that follows an odd number of them.
                if ((sound & 1) == 0 || said == (juce::uint32) sound)
                    continue;

                cut.setSize ((std::size_t) (headerBytes + sound));
                REQUIRE (file.replaceWithData (cut.getData(), cut.getSize()));
                CHECK (phazite::mendWavFile (file) == plays (frames));
                CHECK ((readBytes (file) == whole));
            }

            // Cut off in the middle of a frame, which goes.
            if (frames < 2)
                continue;

            auto cut = whole;
            cut.setSize ((std::size_t) (headerBytes + sound - 1));
            REQUIRE (file.replaceWithData (cut.getData(), cut.getSize()));
            CHECK (phazite::mendWavFile (file) == plays (frames - 1));
            juce::WavAudioFormat format;
            const std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (file.createInputStream().release(), true));
            REQUIRE (reader != nullptr);
            CHECK (reader->lengthInSamples == frames - 1);
        }
}

TEST_CASE ("A sound file whose header a crash left half brought up to date plays all it holds, silence too")
{
    // The file's length is written before the sound's, which is a second old then, or 0 still.
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Take.wav");
    constexpr int frames = 1000;

    for (const auto channels : { 1, 2 })
        for (const auto isSilent : { false, true })
            for (const auto said : { 0, 1, 100, 990, 992, 999 }) // after 992 silent ones come zeros as long as whole chunks
            {
                CAPTURE (channels);
                CAPTURE (isSilent);
                CAPTURE (said);
                auto whole = writeTakeFile (file, channels, frames);

                if (isSilent)
                    std::memset (juce::addBytesToPointer (whole.getData(), headerBytes), 0, whole.getSize() - (std::size_t) headerBytes);

                auto half = whole;
                setNumber (half, (std::size_t) headerBytes - 4, (juce::uint32) (said * channels * frameBytes));
                REQUIRE (file.replaceWithData (half.getData(), half.getSize()));
                CHECK (phazite::mendWavFile (file) == plays (frames));
                CHECK ((readBytes (file) == whole));
            }
}

TEST_CASE ("The header of a sound file past 4 GB says its lengths in a chunk of its own, which is put right too")
{
    // RF64 as JUCE's writer writes it, but short: "ds64" with the lengths, a longer "fmt ", and 0xffffffff where they were.
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Take.wav");
    constexpr int frames = 500;

    const auto write = [&file] (juce::int64 length)
    {
        juce::FileOutputStream stream (file);
        REQUIRE (stream.openedOk());
        REQUIRE (stream.setPosition (0));
        REQUIRE (stream.truncate().wasOk());
        stream.write ("RF64", 4);
        stream.writeInt (-1);
        stream.write ("WAVEds64", 8);
        stream.writeInt (28);
        stream.writeInt64 (headerBytes + length + (length & 1) - 8);
        stream.writeInt64 (length);
        stream.writeRepeatedByte (0, 12);
        stream.write ("fmt ", 4);
        stream.writeInt (40);
        stream.writeShort (-2); // 0xfffe
        stream.writeShort (1);
        stream.writeInt ((int) EnginePlayback::sampleRate);
        stream.writeInt ((int) EnginePlayback::sampleRate * 3);
        stream.writeShort (3);
        stream.writeShort (24);
        stream.writeRepeatedByte (0, 24);
        stream.write ("data", 4);
        stream.writeInt (-1);

        for (int i = 0; i < frames * 3; ++i)
            stream.writeByte ((char) i);
    };

    write (frames * 3);
    const auto whole = readBytes (file);

    for (const auto said : { (juce::int64) 0, (juce::int64) 300, (juce::int64) 1 << 33 })
    {
        CAPTURE (said);
        write (said);
        CHECK (phazite::mendWavFile (file) == plays (frames));
        CHECK ((readBytes (file) == whole));
    }
}

TEST_CASE ("A file that another program saved again since, with more after its sound, plays its sound alone")
{
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Take.wav");

    // An odd number of bytes of sound has one more after it, as each chunk has, but for the last in some files.
    for (const auto frames : { 999, 1000 })
        for (const auto length : { 18, 29, 30 })
        {
            CAPTURE (frames);
            CAPTURE (length);
            auto bytes = writeTakeFile (file, 1, frames);
            bytes.append ("LIST\x0a\0\0\0INFOabcdefid3 \x03\0\0\0xyz", (std::size_t) length);
            setNumber (bytes, 4, (juce::uint32) bytes.getSize() - 8);
            REQUIRE (file.replaceWithData (bytes.getData(), bytes.getSize()));
            CHECK (phazite::mendWavFile (file) == plays (frames));
            CHECK ((readBytes (file) == bytes));
        }
}

TEST_CASE ("A file that no take writes is left as it is")
{
    using State = phazite::TakeSound::State;
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Take.wav");
    CHECK (phazite::mendWavFile (file).state == State::gone);
    CHECK_FALSE (file.exists());

    const auto take = writeTakeFile (temp.folder.getChildFile ("Whole.wav"), 1, 100);

    // Empty, no sound file, and one cut off within its header.
    for (const auto length : { 0, 3, 12, 40, 103 })
    {
        CAPTURE (length);
        REQUIRE (file.deleteFile());
        REQUIRE (file.create().wasOk());
        REQUIRE (file.appendData (take.getData(), (std::size_t) length));
        CHECK (phazite::mendWavFile (file).state == State::unreadable);
        CHECK (file.getSize() == length);
    }

    REQUIRE (file.replaceWithText (juce::String::repeatedString ("Not a sound file. ", 100)));
    const auto text = readBytes (file);
    CHECK (phazite::mendWavFile (file).state == State::unreadable);
    CHECK ((readBytes (file) == text));

    // One of another program's, 16-bit, that says less than it holds.
    writeTakeFile (file, 1, 100, 16);
    REQUIRE (file.appendData ("abcd", 4));
    const auto other = readBytes (file);
    CHECK (phazite::mendWavFile (file).state == State::unreadable);
    CHECK ((readBytes (file) == other));

    // And one that is 24-bit as a take's is, with the shortest header there is: one that says less than the file holds, or that
    // there is no sound, as there may be none. But one that is whole is a take's that such a program saved again.
    const auto writePlain = [&file] (int said, int held)
    {
        juce::MemoryOutputStream stream;
        stream.write ("RIFF", 4);
        stream.writeInt (said + 36);
        stream.write ("WAVEfmt ", 8);
        stream.writeInt (16);
        stream.writeShort (1);
        stream.writeShort (1);
        stream.writeInt ((int) EnginePlayback::sampleRate);
        stream.writeInt ((int) EnginePlayback::sampleRate * 3);
        stream.writeShort (3);
        stream.writeShort (24);
        stream.write ("data", 4);
        stream.writeInt (said);
        stream.writeRepeatedByte (1, (std::size_t) held);
        REQUIRE (file.replaceWithData (stream.getData(), stream.getDataSize()));
        return readBytes (file);
    };

    for (const auto& [said, held] : { std::pair (300, 600), std::pair (0, 600), std::pair (0, 0) })
    {
        CAPTURE (said);
        CAPTURE (held);
        const auto plain = writePlain (said, held);
        CHECK (phazite::mendWavFile (file).state == State::unreadable);
        CHECK ((readBytes (file) == plain));
    }

    writePlain (600, 600);
    CHECK (phazite::mendWavFile (file) == plays (200));

#if ! JUCE_WINDOWS
    // A link, to a file that may be any.
    const auto target = temp.folder.getChildFile ("Elsewhere.wav");
    auto cut = take;
    setNumber (cut, (std::size_t) headerBytes - 4, 0);
    REQUIRE (target.replaceWithData (cut.getData(), cut.getSize()));
    REQUIRE (file.deleteFile());
    REQUIRE (target.createSymbolicLink (file, true));
    CHECK (phazite::mendWavFile (file).state == State::unreadable);
    CHECK ((readBytes (target) == cut));
#endif
}

//==============================================================================
namespace
{
// The app's session, on folders of its own, with what it says and asks kept or answered by the test. What it says that stays on
// the screen (an error) is a fault unless the test looked at it, and took it out of errors.
struct AppSession
{
    using Answer = phazite::ProjectSession::UnsavedChanges;

    explicit AppSession (const juce::File& folder)
        : session (phazite::test::getEngineContext(), recent, folder.getChildFile ("Projects"), folder.getChildFile ("Unsaved"))
    {
        session.setAutoSave (false);
        session.onNotice = [this] (const juce::String& title, const juce::String& message) { notices.add (title + ": " + message); };
        session.onError = [this] (const juce::String& title, const juce::String& message) { errors.add (title + ": " + message); };
        session.askToRestore = [this] (const juce::File&, bool, std::function<void (bool)> callback) { callback (restores); };
        session.askToSave = [] (const juce::File&, const juce::String&, std::function<void (Answer)> callback)
        { callback (Answer::discard); };
    }

    ~AppSession()
    {
        CHECK (errors == juce::StringArray());
        phazite::test::checkSessionIdle (session);
    }

    phazite::ProjectContext& getContext() { return session.getContext(); }
    phazite::Project& getProject() { return *session.getProject(); }

    void open (const juce::File& file)
    {
        session.openProject (file);
        REQUIRE (session.getProject() != nullptr);
        REQUIRE (session.getProject()->getFile() == file);
        REQUIRE (phazite::test::waitForVersionHistory (getContext()));
    }

    // Opens a new project of this name, with a track.
    void openNew (const juce::File& folder, const juce::String& name)
    {
        juce::String error;
        auto project = phazite::Project::create (folder, name, error);
        REQUIRE (project != nullptr);
        const auto file = project->getFile();
        project = nullptr;
        open (file);
    }

    // Half a second recorded on the first track, from a beat on; the track's name.
    juce::String record (EnginePlayback& playback, double beat = 0.0)
    {
        const auto track = phazite::getAllPlaylistTracks (getContext()).front();
        phazite::setTrackInput (getContext(), track, "1");
        phazite::setArmed (getContext(), track, true);
        phazite::movePlayhead (getContext(), at (beat));
        playback.play (0.01);
        phazite::startRecording (getProject().getSong());
        REQUIRE (phazite::isRecording (getContext()));
        playback.play (0.5);
        return phazite::getTrackName (getProject().getSong(), track);
    }

    // The clips of the whole song.
    std::vector<phazite::ClipInfo> getAllClips()
    {
        std::vector<phazite::ClipInfo> all;

        for (const auto track : phazite::getAllPlaylistTracks (getContext()))
            for (const auto& clip : phazite::getClips (getContext(), track))
                all.push_back (clip);

        return all;
    }

    int countNotes()
    {
        std::vector<phazite::ClipID> clips;

        for (const auto& clip : getAllClips())
            clips.push_back (clip.id);

        return (int) phazite::getNotes (getContext(), clips).size();
    }

    // Its folder, where a crash would leave it, copied into another.
    juce::File crash (const juce::File& to) { return ::crash (getContext(), getProject(), to); }

    // The same without the autosave that a recording's beginning writes, which only a slow machine has the time for before the copy is
    // made: opened in place of the project's file, it is an unsaved change itself, whatever comes of the take.
    juce::File crashBeforeAutosave (const juce::File& to)
    {
        const auto crashed = crash (to);
        REQUIRE (phazite::Project::getAutosaveFile (crashed).deleteFile());
        return crashed;
    }

    phazite::Settings settings;
    phazite::RecentProjects recent { settings };
    phazite::ProjectSession session;
    juce::StringArray notices, errors;
    bool restores = true; // whether a newer autosave is opened in place of the project's file
};

juce::String sayTakesBack (const juce::String& track)
{
    return "Recordings recovered: What you recorded on " + track
           + " is back in the song. It wasn't saved yet when Phazite stopped. Undo takes it out again.";
}
} // namespace

TEST_CASE ("The app puts back what a crash cut off as it opens a project, says so, and asks to save it as any change")
{
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    juce::File crashed;
    juce::String track;

    {
        EnginePlayback playback { EnginePlayback::Input::loopback }; // which outlives the session, as the app's device does
        AppSession app (temp.folder.getChildFile ("Before"));
        app.openNew (temp.folder.getChildFile ("Before"), "Song");
        track = app.record (playback);
        crashed = app.crashBeforeAutosave (temp.folder.getChildFile ("Song"));
        CHECK (app.notices.isEmpty());
    }

    AppSession app (temp.folder.getChildFile ("After"));
    app.open (crashed);
    CHECK (app.notices == juce::StringArray { sayTakesBack (track) });
    CHECK (app.getAllClips().size() == 1);
    CHECK (app.getProject().hasUnsavedChanges());
    CHECK (app.getContext().getSongHistory()->getUndoName() == juce::String ("Record"));

    SUBCASE ("Opened over itself without saving, it has gone: the user let go of it")
    {
        app.notices.clear();
        app.open (crashed);
        CHECK (app.notices.isEmpty());
        CHECK (app.getAllClips().empty());
        CHECK_FALSE (app.getProject().hasUnsavedChanges());
        CHECK (phazite::Project::findTakeJournals (crashed).empty());
    }

    SUBCASE ("Where Phazite stops each time it is put back, the app says that it is left out, and where it is")
    {
        for (int i = 2; i <= phazite::mostRecoveries + 1; ++i)
        {
            const auto again = app.crash (temp.folder.getChildFile ("Song " + juce::String (i)));
            app.notices.clear();
            app.open (again);
            crashed = again;
            CHECK (app.getAllClips().size() == (i <= phazite::mostRecoveries ? 1 : 0));
        }

        CHECK (app.notices.isEmpty());
        CHECK (app.errors
               == juce::StringArray { "A recording was left out: Phazite stopped right after it put back what you recorded on " + track
                                      + ", 3 times in a row, so it leaves that recording out from now on. Its sound is still in "
                                      + crashed.getSiblingFile ("Audio").getFullPathName() + "." });
        app.errors.clear();
        CHECK_FALSE (app.getProject().hasUnsavedChanges());
    }

    SUBCASE ("Where that was a recording of notes alone, which no file holds, the app says that it is left out")
    {
        auto notes = makeWholeJournal();
        notes.midi->name = "Keys";
        notes.inputs.clear();
        notes.placed.reset();
        notes.tries = phazite::mostRecoveries;
        notes.isSetAside = false;
        const auto text = phazite::writeTakeJournal (notes);
        REQUIRE (app.getProject().save().wasOk()); // with the take that was put back
        const auto again = app.crash (temp.folder.getChildFile ("Song 2"));
        REQUIRE (phazite::Project::getNewTakeJournalFile (again).replaceWithData (text.data(), text.size()));
        app.notices.clear();
        app.open (again);
        CHECK (app.notices.isEmpty());
        CHECK (app.errors
               == juce::StringArray { "A recording was left out: Phazite stopped right after it put back the notes you recorded on Keys, "
                                      "3 times in a row, so it leaves them out from now on." });
        app.errors.clear();
    }

    SUBCASE ("Where its sound can't be read any more, the app says so, and where it is")
    {
        const auto again = app.crash (temp.folder.getChildFile ("Song 2"));
        const auto sound = findSound (again);
        REQUIRE (sound.deleteFile());
        REQUIRE (sound.create().wasOk());
        app.notices.clear();
        app.open (again);
        CHECK (app.notices.isEmpty());
        CHECK (app.errors
               == juce::StringArray { "The sound of a recording is missing: Phazite couldn't put back the sound of what you recorded on "
                                      + track + " before it stopped. The sound file is still in "
                                      + again.getSiblingFile ("Audio").getFullPathName() + "." });
        app.errors.clear();
        CHECK (app.getAllClips().empty());
    }

    SUBCASE ("Where another program holds its sound, the app says that it may be missing, until the project is opened again")
    {
        const auto again = app.crash (temp.folder.getChildFile ("Song 2"));
        app.notices.clear();

        {
            const phazite::test::HeldFile held (findSound (again));

            if (! held.works())
                return;

            app.open (again);
        }

        CHECK (app.notices.isEmpty());
        CHECK (
            app.errors
            == juce::StringArray { "A recording may be missing: Phazite can't use the files of a recording from before it stopped, so the "
                                   "recording may be missing from the song. Another program may be using them, or the drive may be full. "
                                   "Open the project again to get the recording back." });
        app.errors.clear();
        app.open (again);
        CHECK (app.notices == juce::StringArray { sayTakesBack (track) });
        CHECK (app.getAllClips().size() == 1);
    }
}

TEST_CASE ("An untitled song that a crash cut off in a take is restored with the take where it was recorded, not at its start too")
{
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    const auto left = temp.folder.getChildFile ("After").getChildFile ("Unsaved").getChildFile ("2026-12-31 10-00-00");

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        AppSession app (temp.folder.getChildFile ("Before"));
        REQUIRE (app.session.createProject ({}).wasOk());
        auto& song = app.getProject().getSong();
        phazite::setTrackName (song, phazite::insertTrack (song, {}, nullptr), "Voice");
        REQUIRE (app.getProject().autosave().wasOk()); // as a recording begins
        app.record (playback, 4.0);
        app.crash (left.getChildFile ("Untitled"));
    }

    EnginePlayback playback { EnginePlayback::Input::loopback };
    AppSession app (temp.folder.getChildFile ("After"));
    app.session.openAtStartup();
    REQUIRE (app.session.getProject() != nullptr);
    CHECK (app.getProject().getFile().isAChildOf (left));
    CHECK (app.session.isUntitled());
    CHECK (app.notices == juce::StringArray { sayTakesBack ("Voice") });
    const auto clips = app.getAllClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (phazite::getAllPlaylistTracks (app.getContext()).size() == 1);
    REQUIRE (phazite::test::waitForVersionHistory (app.getContext()));

    // Its first save moves it to a folder of its own, where the next take writes down what it records; what was written down
    // where it was goes, as the song has it saved now.
    const auto before = app.getProject().getFile();
    CHECK (phazite::Project::findTakeJournals (before).size() == 1);
    app.session.chooseSaveFile = [&temp] (const juce::File&, std::function<void (const juce::File&)> callback)
    { callback (temp.folder.getChildFile ("Songs").getChildFile ("Song")); };
    app.session.saveProject();
    const auto saved = temp.folder.getChildFile ("Songs").getChildFile ("Song").getChildFile ("Song.phazite");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return app.session.getProject()->getFile() == saved; }));
    REQUIRE (phazite::test::waitForVersionHistory (app.getContext()));
    CHECK (phazite::Project::findTakeJournals (before).empty());
    CHECK (phazite::Project::findTakeJournals (saved).empty());
    app.record (playback, 8.0);
    phazite::getSession (app.getContext())->writeJournalNow();
    CHECK (phazite::Project::findTakeJournals (saved).size() == 1);
    phazite::stopPlaying (app.getProject().getSong());
    CHECK (app.getAllClips().size() == 2);
}

TEST_CASE ("An untitled song with nothing changed in it, such as an example, is restored for the notes a crash cut off alone")
{
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    const auto left = temp.folder.getChildFile ("After").getChildFile ("Unsaved").getChildFile ("2026-12-31 10-00-00");

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        AppSession app (temp.folder.getChildFile ("Before"));
        REQUIRE (app.session.createProject ({}).wasOk());
        auto& song = app.getProject().getSong();
        const auto track = phazite::insertTrack (song, {}, nullptr);
        phazite::setTrackName (song, track, "Lead");
        REQUIRE (app.getProject().save().wasOk()); // as an example's first save has all of it
        phazite::getSession (app.getContext())->setLiveTrack (track);
        playback.play (0.01);
        phazite::startRecording (song);
        REQUIRE (phazite::isRecording (app.getContext()));
        playback.play (0.25);
        Studio::sendLive (juce::MidiMessage::noteOn (1, 60, 0.8f));
        playback.play (0.5);
        const auto file = app.crash (left.getChildFile ("Untitled"));
        CHECK_FALSE (phazite::Project::hasNewerAutosave (file));
        CHECK (phazite::Project::findTakeJournals (file).size() == 1);
    }

    AppSession app (temp.folder.getChildFile ("After"));
    app.session.openAtStartup();
    REQUIRE (app.session.getProject() != nullptr);
    CHECK (app.getProject().getFile().isAChildOf (left));
    CHECK (app.notices == juce::StringArray { sayTakesBack ("Lead") });
    CHECK (app.getAllClips().size() == 1);
}

TEST_CASE ("An untitled song that a crash cut off before its take had written down where it starts keeps what sound there is, and no more")
{
    for (const auto countIn : { true, false })
    {
        CAPTURE (countIn);
        auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
        audio.setCountInOn (countIn); // the app's setting
        const juce::ScopeGuard after { [&audio] { audio.setCountInOn (false); } };
        phazite::test::TemporaryFolder temp;
        const auto left = temp.folder.getChildFile ("After").getChildFile ("Unsaved").getChildFile ("2026-12-31 10-00-00");

        {
            EnginePlayback playback { EnginePlayback::Input::loopback };
            AppSession app (temp.folder.getChildFile ("Before"));
            REQUIRE (app.session.createProject ({}).wasOk());
            auto& song = app.getProject().getSong();
            phazite::setTrackName (song, phazite::insertTrack (song, {}, nullptr), "Voice");
            REQUIRE (app.getProject().autosave().wasOk()); // as a recording begins
            app.record (playback);                         // within the bar counted in; or the take itself
            playback.play (1.0);
            const auto crashed = app.crash (left.getChildFile ("Untitled"));
            const auto journal = phazite::Project::findTakeJournals (crashed).front();
            REQUIRE (phazite::readTakeJournal (journal)->start.has_value() == ! countIn);
            const auto firstLine = journal.loadFileAsString().upToFirstOccurrenceOf ("\n", true, false);
            REQUIRE (journal.replaceWithText (firstLine, false, false, "\n"));
        }

        AppSession app (temp.folder.getChildFile ("After"));
        app.session.openAtStartup();
        REQUIRE (app.session.getProject() != nullptr);
        CHECK (app.getProject().getFile().isAChildOf (left));
        CHECK (app.getAllClips().size() == (countIn ? 0 : 1));
        CHECK (phazite::getAllPlaylistTracks (app.getContext()).size() == (countIn ? 1 : 2)); // which one is its own
        CHECK (app.notices.size() == (countIn ? 0 : 1));
        CHECK (app.getProject().getAudioFolder().getNumberOfChildFiles (juce::File::findFiles) == (countIn ? 0 : 1));
        CHECK (phazite::Project::findTakeJournals (app.getProject().getFile()).empty());
    }
}

TEST_CASE ("A take comes back once whichever file of the song is opened after a second crash: the saved one or the newer autosave")
{
    // The autosave left as the saved one is opened stays, to be opened the next time. It counts further than the saved song,
    // so that its count alone doesn't say whether it has the take.
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting

    struct Kind
    {
        bool isStopped, autosaveHasIt; // before the first crash
    };

    for (const auto& [isStopped, autosaveHasIt] : { Kind { false, false }, Kind { true, false }, Kind { true, true } })
    {
        CAPTURE (isStopped);
        CAPTURE (autosaveHasIt);
        phazite::test::TemporaryFolder temp;
        juce::File crashed;

        {
            EnginePlayback playback { EnginePlayback::Input::loopback };
            AppSession app (temp.folder.getChildFile ("Before"));
            app.openNew (temp.folder.getChildFile ("Before"), "Song");
            auto& song = app.getProject().getSong();
            const auto track = phazite::getAllPlaylistTracks (app.getContext()).front();
            phazite::getSession (app.getContext())->setLiveTrack (track); // notes alone: no sound file says whose they are

            for (int i = 0; i < 5; ++i)
                phazite::insertTrack (song, {}, nullptr);

            if (! autosaveHasIt)
                REQUIRE (app.getProject().autosave().wasOk()); // as a recording begins

            playback.play (0.01);
            phazite::startRecording (song);
            REQUIRE (phazite::isRecording (app.getContext()));
            playback.play (0.25);
            Studio::sendLive (juce::MidiMessage::noteOn (1, 60, 0.8f));
            playback.play (0.5);

            if (isStopped)
            {
                phazite::stopPlaying (song);
                REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return app.getAllClips().size() == 1; }));
            }

            if (autosaveHasIt)
                REQUIRE (app.getProject().autosave().wasOk());

            crashed = app.crash (temp.folder.getChildFile ("First"));
            REQUIRE (phazite::Project::hasNewerAutosave (crashed));
        }

        AppSession app (temp.folder.getChildFile ("After"));
        app.restores = false;
        app.open (crashed);
        CHECK (phazite::getAllPlaylistTracks (app.getContext()).size() == 1);
        CHECK (app.getAllClips().size() == 1);
        CHECK (app.countNotes() == 1);

        const auto again = app.crash (temp.folder.getChildFile ("Second"));
        app.restores = true;
        app.open (again);
        CHECK (phazite::getAllPlaylistTracks (app.getContext()).size() == 6);
        CHECK (app.getAllClips().size() == 1);
        CHECK (app.countNotes() == 1); // a take put back a second time joins the clip that is there
    }
}

TEST_CASE ("Notes come back once after three crashes too, beside a take that had to wait and then counts as far as the autosave")
{
    // The autosave has both takes. The saved song is opened twice, the first time while the one's sound is held; then the
    // autosave.
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    juce::File crashed;

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        AppSession app (temp.folder.getChildFile ("Before"));
        app.openNew (temp.folder.getChildFile ("Before"), "Song");
        auto& song = app.getProject().getSong();
        const auto voice = phazite::getAllPlaylistTracks (app.getContext()).front();
        app.record (playback);
        phazite::stopPlaying (song);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return app.getAllClips().size() == 1; }));
        phazite::setArmed (app.getContext(), voice, false);
        phazite::getSession (app.getContext())->setLiveTrack (phazite::insertTrack (song, {}, nullptr));
        playback.play (0.01);
        phazite::startRecording (song);
        REQUIRE (phazite::isRecording (app.getContext()));
        playback.play (0.25);
        Studio::sendLive (juce::MidiMessage::noteOn (1, 60, 0.8f));
        playback.play (0.5);
        phazite::stopPlaying (song);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return app.getAllClips().size() == 2; }));

        for (int i = 0; i < 5; ++i)
            phazite::insertTrack (song, {}, nullptr);

        REQUIRE (app.getProject().autosave().wasOk());
        crashed = app.crash (temp.folder.getChildFile ("First"));
        REQUIRE (phazite::Project::findTakeJournals (crashed).size() == 2);
    }

    AppSession app (temp.folder.getChildFile ("After"));
    app.restores = false;

    {
        const phazite::test::HeldFile held (findSound (crashed));

        if (! held.works())
            return;

        app.open (crashed);
    }

    CHECK (app.errors.size() == 1);
    app.errors.clear();
    CHECK (app.getAllClips().size() == 1);
    CHECK (app.countNotes() == 1);

    const auto again = app.crash (temp.folder.getChildFile ("Second"));
    app.open (again);
    CHECK (app.getAllClips().size() == 2);
    CHECK (app.countNotes() == 1);

    const auto atLast = app.crash (temp.folder.getChildFile ("Third"));
    app.restores = true;
    app.open (atLast);
    CHECK (phazite::getAllPlaylistTracks (app.getContext()).size() == 7);
    CHECK (app.getAllClips().size() == 2);
    CHECK (app.countNotes() == 1);
}

TEST_CASE (
    "An untitled song's take that has to wait, and one that was left out, come along as the song is saved; the first is back as that "
    "is opened again")
{
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    const auto left = temp.folder.getChildFile ("After").getChildFile ("Unsaved").getChildFile ("2026-12-31 10-00-00");
    juce::File crashed;

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        AppSession app (temp.folder.getChildFile ("Before"));
        REQUIRE (app.session.createProject ({}).wasOk());
        auto& song = app.getProject().getSong();
        phazite::setTrackName (song, phazite::insertTrack (song, {}, nullptr), "Voice");
        REQUIRE (app.getProject().autosave().wasOk()); // as a recording begins
        app.record (playback, 4.0);
        crashed = app.crash (left.getChildFile ("Untitled"));
    }

    const auto journals = phazite::Project::findTakeJournals (crashed);
    REQUIRE (journals.size() == 1);
    const auto leftOut = phazite::Project::getNewTakeJournalFile (crashed);
    REQUIRE (journals[0].copyFileTo (leftOut));
    auto take = phazite::readTakeJournal (leftOut);
    REQUIRE (take.has_value());
    REQUIRE (phazite::addToJournal (leftOut, *take, phazite::TakeFate::setAside));
    AppSession app (temp.folder.getChildFile ("After"));

    {
        const phazite::test::HeldFile held (findSound (crashed));

        if (! held.works())
            return;

        app.session.openAtStartup();
    }

    REQUIRE (app.session.getProject() != nullptr);
    REQUIRE (app.session.isUntitled());
    CHECK (app.errors
           == juce::StringArray { "A recording may be missing: Phazite can't use the files of a recording from before it stopped, so the "
                                  "recording may be missing from the song. Another program may be using them, or the drive may be full. "
                                  "Save the song, then open it again to get the recording back." });
    app.errors.clear();
    CHECK (app.getAllClips().empty());
    REQUIRE (phazite::test::waitForVersionHistory (app.getContext()));

    app.session.chooseSaveFile = [&temp] (const juce::File&, std::function<void (const juce::File&)> callback)
    { callback (temp.folder.getChildFile ("Songs").getChildFile ("Song")); };
    app.session.saveProject();
    const auto saved = temp.folder.getChildFile ("Songs").getChildFile ("Song").getChildFile ("Song.phazite");
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return app.getProject().getFile() == saved; }));
    REQUIRE (phazite::test::waitForVersionHistory (app.getContext()));
    CHECK (phazite::Project::findTakeJournals (crashed).empty());
    CHECK (phazite::Project::findTakeJournals (saved).size() == 2);
    CHECK (app.getProject().hasTakesLeft()); // which a copy made of it now takes along too
    CHECK (app.getAllClips().empty());

    app.open (saved);
    CHECK (app.notices == juce::StringArray { sayTakesBack ("Voice") });
    const auto clips = app.getAllClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (phazite::getAllPlaylistTracks (app.getContext()).size() == 1);
}

TEST_CASE ("A take that has to wait comes along into the copy that Save As makes, and stays with the project too")
{
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    juce::File crashed;
    juce::String track;

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        AppSession app (temp.folder.getChildFile ("Before"));
        app.openNew (temp.folder.getChildFile ("Before"), "Song");
        track = app.record (playback);
        crashed = app.crashBeforeAutosave (temp.folder.getChildFile ("Song"));
    }

    AppSession app (temp.folder.getChildFile ("After"));

    {
        const phazite::test::HeldFile held (findSound (crashed));

        if (! held.works())
            return;

        app.open (crashed);
    }

    REQUIRE (app.errors.size() == 1);
    CHECK (app.errors[0].endsWith ("Open the project again to get the recording back."));
    app.errors.clear();

    // Closed as it is, it waits on: nothing is asked.
    auto asked = 0;
    auto closed = false;
    app.session.askToSave = [&asked] (const juce::File&, const juce::String&, std::function<void (AppSession::Answer)> callback)
    {
        ++asked;
        callback (AppSession::Answer::discard);
    };
    app.session.closeThen ([&closed] (bool was) { closed = was; });
    CHECK (closed);
    CHECK (asked == 0);

    app.session.chooseSaveFile = [&temp] (const juce::File&, std::function<void (const juce::File&)> callback)
    { callback (temp.folder.getChildFile ("Songs").getChildFile ("Another name")); };
    app.session.saveProjectAs();
    const auto copy = temp.folder.getChildFile ("Songs").getChildFile ("Another name").getChildFile ("Another name.phazite");
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return app.session.getProject() != nullptr && app.session.getProject()->getFile() == copy; }));
    REQUIRE (phazite::test::waitForVersionHistory (app.getContext()));

    for (const auto& file : { copy, crashed })
    {
        CAPTURE (file.getFileName());

        if (file == crashed)
            app.open (crashed);

        CHECK (app.notices == juce::StringArray { sayTakesBack (track) });
        CHECK (app.getAllClips().size() == 1);
        app.notices.clear();
    }
}

TEST_CASE ("A take that waits as another program holds its journal keeps nobody from saving the project elsewhere")
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    const auto project = phazite::Project::create (temp.folder.getChildFile ("Unsaved"), "Untitled", error);
    REQUIRE (project != nullptr);
    REQUIRE (phazite::test::writeSound (project->getAudioFolder().getChildFile ("Voice.wav"), 0.1).existsAsFile());
    const auto text = phazite::writeTakeJournal (makeWholeJournal());
    std::vector<juce::File> journals;

    for (int i = 0; i < 2; ++i)
    {
        journals.push_back (phazite::Project::getNewTakeJournalFile (project->getFile()));
        REQUIRE (journals.back().replaceWithData (text.data(), text.size()));
    }

    project->setTakesLeft (journals);
    REQUIRE (project->hasTakesLeft());
    const phazite::test::HeldFile held (journals[0]);

    if (! held.works())
        return;

    // The other comes along, under the copy's name, and so does the takes' sound.
    const auto copy = phazite::test::saveCopyAs (*project, temp.folder, "Copy", error);
    CHECK (error == juce::String());
    REQUIRE (copy.existsAsFile());
    CHECK (copy.getSiblingFile ("Audio").getChildFile ("Voice.wav").existsAsFile());
    const auto copied = phazite::Project::findTakeJournals (copy);
    REQUIRE (copied.size() == 1);
    CHECK ((readBytes (copied[0]) == juce::MemoryBlock (text.data(), text.size())));
    CHECK (journals[0].getFileName().replace ("Untitled", "Copy") != copied[0].getFileName());
}

TEST_CASE ("Closing an untitled song asks whether to save it while a take of it waits, though nothing changed")
{
    phazite::getAudioIO (phazite::test::getEngineContext()).setCountInOn (false); // the app's setting
    phazite::test::TemporaryFolder temp;
    const auto left = temp.folder.getChildFile ("After").getChildFile ("Unsaved").getChildFile ("2026-12-31 10-00-00");
    juce::File crashed;

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        AppSession app (temp.folder.getChildFile ("Before"));
        REQUIRE (app.session.createProject ({}).wasOk());
        auto& song = app.getProject().getSong();
        const auto track = phazite::insertTrack (song, {}, nullptr);
        REQUIRE (app.getProject().save().wasOk()); // as an example's first save has all of it
        phazite::getSession (app.getContext())->setLiveTrack (track);
        playback.play (0.01);
        phazite::startRecording (song);
        REQUIRE (phazite::isRecording (app.getContext()));
        playback.play (0.25);
        Studio::sendLive (juce::MidiMessage::noteOn (1, 60, 0.8f));
        playback.play (0.5);
        crashed = app.crash (left.getChildFile ("Untitled"));
    }

    AppSession app (temp.folder.getChildFile ("After"));

    {
        const phazite::test::HeldFile held (phazite::Project::findTakeJournals (crashed).front());

        if (! held.works())
            return;

        app.session.openAtStartup();
    }

    REQUIRE (app.session.getProject() != nullptr);
    REQUIRE (app.session.isUntitled());
    CHECK (app.errors.size() == 1);
    app.errors.clear();
    REQUIRE (phazite::test::waitForVersionHistory (app.getContext()));
    CHECK_FALSE (app.getProject().hasUnsavedChanges());

    auto asked = 0;
    auto closed = true;
    auto answer = AppSession::Answer::cancel;
    app.session.askToSave = [&] (const juce::File&, const juce::String&, std::function<void (AppSession::Answer)> callback)
    {
        ++asked;
        callback (answer);
    };
    app.session.closeThen ([&closed] (bool was) { closed = was; });
    CHECK (asked == 1);
    CHECK_FALSE (closed);

    // Let go of on purpose, it goes with the song.
    answer = AppSession::Answer::discard;
    app.session.closeThen ([&closed] (bool was) { closed = was; });
    CHECK (asked == 2);
    CHECK (closed);
}

TEST_CASE ("What is unsaved as a recording begins is written at once, so that a crash finds its tracks, and nothing more until it ends")
{
    for (const auto autoSave : { false, true })
    {
        CAPTURE (autoSave);
        Studio studio;
        studio.arm (studio.song.firstTrack);
        studio.save();
        auto& project = studio.song.getProject();
        const auto file = autoSave ? project.getFile() : phazite::Project::getAutosaveFile (project.getFile());
        const auto holds = [&file] (const char* name) { return file.loadFileAsString().contains (name); };
        const auto settled = [&project] { return ! project.isAutosaving(); };

        phazite::test::HeldClock clock; // which moves only as the test says
        phazite::AutosaveTimer timer (project, 120, 15);
        timer.setAutoSave (autoSave);
        studio.arm (studio.song.addTrack ("Voice"));
        timer.tickNow();
        CHECK_FALSE (project.isAutosaving());
        CHECK_FALSE (holds ("Voice"));

        studio.record();
        timer.tickNow();

        // A change made since, however long it records then.
        studio.song.rename (studio.song.firstTrack, "Guitar");
        REQUIRE (phazite::test::runTimersUntil ([&] { return settled() && holds ("Voice"); }));
        timer.tickNow(); // which sees it written
        studio.playback.play (0.5);

        for (int i = 0; i < 3; ++i)
        {
            clock.advance (600'000.0);
            timer.tickNow();
            CHECK (settled());
        }

        CHECK_FALSE (holds ("Guitar"));
        studio.stop();
        timer.tickNow();
        REQUIRE (phazite::test::runTimersUntil ([&] { return settled() && holds ("Guitar"); }));
        CHECK (holds ("kind=\"audio\"")); // the take's clip
    }
}

TEST_CASE ("What is unsaved as a recording begins is written also where a version's name is just being written into the project's file")
{
    for (const auto autoSave : { false, true })
    {
        CAPTURE (autoSave);
        juce::WaitableEvent letGo { true };
        std::atomic<bool> held { false };
        Studio studio;
        studio.song.rename (studio.song.firstTrack, "Guitar");
        studio.save();
        auto& project = studio.song.getProject();
        const auto file = project.getFile();
        const phazite::WholeFileHook hook (
            [&letGo, &held, file] (const juce::File& written)
            {
                if (written == file && ! held.exchange (true))
                    letGo.wait();

                return true;
            });
        const juce::ScopeGuard goOn { [&letGo] { letGo.signal(); } };
        phazite::setVersionDraft (studio.song.context, "Guitar", {});
        REQUIRE (phazite::saveVersion (studio.song.context, [] (const juce::Result& result) { CHECK (result.wasOk()); }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.load(); }));

        phazite::test::HeldClock clock; // which moves only as the test says
        phazite::AutosaveTimer timer (project, 120, 15);
        timer.setAutoSave (autoSave);
        studio.arm (studio.song.addTrack ("Voice"));
        timer.tickNow();
        studio.record();
        timer.tickNow();
        CHECK_FALSE (project.isAutosaving());

        letGo.signal();
        REQUIRE (phazite::test::runTimersUntil ([&project] { return project.hasVersionsNamesWritten(); }));
        timer.tickNow();
        CHECK (project.isAutosaving());
        REQUIRE (phazite::test::runTimersUntil ([&project] { return ! project.isAutosaving(); }));
        CHECK (phazite::isRecording (studio.song.context));
        const auto target = autoSave ? file : phazite::Project::getAutosaveFile (file);
        CHECK (target.loadFileAsString().contains ("Voice"));
        CHECK (phazite::Project::hasNewerAutosave (file) == ! autoSave);
        studio.stop();
    }
}
