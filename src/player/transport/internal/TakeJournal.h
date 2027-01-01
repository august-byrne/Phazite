// SPDX-License-Identifier: AGPL-3.0-or-later
// What a take writes down as it records, so that a crash or a power cut doesn't lose it (roadmap step S5.5): its journal, a
// small file beside the project's autosave (model/project/internal/Project.h: findTakeJournals()) with where the take
// started, the tracks and sound files it records into, the tempo map it plays by, the notes and controllers played live, and
// how long it has got. The sound itself is in the take's own files (Take.cpp), whose headers say how much of it they hold
// about once a second, and are put right from the files' lengths before a take is put back (mendWavFile()). TakeRecovery.h
// puts it back into the song as the project opens again.
//
// The file is lines of JSON, each a list that begins with what the line says (TakeJournal.cpp), only ever added to at its
// end, so that one cut short anywhere says what its whole lines say. The message thread makes the lines, a few dozen times a
// second (Take::keepJournal()), and a thread of the journals' own writes them: neither the audio thread nor the one that
// writes the take's sound ever waits for a journal. One that can't be written (a full drive, a folder nothing can be
// written in) is tried again every few seconds without a word, and its take records on as it would without one.
//
// A take's journal goes as the take is dropped, and every other as its song closes: the user has saved the song by then, or
// chosen not to. So one that is there as a project opens was left by a crash.
#pragma once

#include "engine/core/Engine.h"
#include "engine/core/TempoMap.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/notes/internal/Notes.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite
{
class Song;

// A take, as its journal has it: what Take::recover() makes it again of.
struct TakeJournal
{
    // A track it records onto: its ID, and its name, for the new track made where the song that opens hasn't it.
    struct Track
    {
        TrackID id;
        juce::String name;
    };

    // An armed track's input, and its file, by its name in the song's recordings folder (AudioRecorder.h).
    struct Input
    {
        Track track;
        juce::String file;
    };

    juce::int64 made = 0; // when it was started, in milliseconds since 1970
    double rate = 44100.0;

    // The song's tempo map as the take started; from where on it keeps what is played, for one with a pre-roll
    // (RecordFrom::keeps); the ranges it is punched to and loops; how late an input's sound and a note come in, in samples;
    // and whether it goes on from another after a jump of the playhead (Take::followOn()).
    std::vector<engine::TempoMap::Tempo> tempos;
    std::vector<engine::TempoMap::TimeSignature> signatures;
    std::optional<BeatPosition> keepsFrom;
    std::optional<BeatRange> punch, loop;
    std::int64_t audioShift = 0, midiShift = 0;
    bool afterJump = false;

    // Live MIDI's track, if there was one, with each controller's value there as the take started (without a beat); and the
    // armed tracks' inputs.
    std::optional<Track> midi;
    std::vector<ControlValue> held;
    std::vector<Input> inputs;

    // Where in the song it started, and the engine's clock then; none while it hadn't (the count-in). How long it had got, in
    // samples; and what was played on live MIDI's track, in order.
    struct Start
    {
        std::int64_t sample = 0, clock = 0;
    };

    std::optional<Start> start;
    std::int64_t length = 0;
    std::deque<engine::Engine::PlayedEvent> played;

    // The song's count of its IDs (Song::getIDCount()) just before its clips were made, the first time they were, or since it
    // last had to wait: a file of the song that counts further was written after, and holds them, or the user had taken them
    // out again. How many times its clips have been put back after a crash, or begun to be; and whether that is given up
    // (TakeFate).
    std::optional<std::uint64_t> placed;
    int tries = 0;
    bool isSetAside = false;

    // Where it had to wait: the least that the song counted then as it opened. Whatever the song got since has a later ID,
    // also one that the take's own track had, which that song hadn't.
    std::optional<std::uint64_t> waitedFrom;

    // How long its whole lines are in the file, in bytes: what is added next goes there.
    std::size_t bytes = 0;
};

// A journal's text read, as far as its last whole line that says something a take writes: the first line that is cut short
// or says anything else, and whatever comes after it, are left out, so that every number is one a take can have. None where
// the first line doesn't say what the take is.
std::optional<TakeJournal> readTakeJournal (std::string_view text);

// The same for a file, whose take has not even started where nothing in it says what the take is. None for a file that can't
// be read (it isn't there, or another program holds it), or is longer than any take makes one.
std::optional<TakeJournal> readTakeJournal (const juce::File&);

// A journal's text: a take's as its journal has it.
std::string writeTakeJournal (const TakeJournal&);

// What comes of putting a take back after a crash, as its journal says for the next time (TakeRecovery.h).
enum class TakeFate : std::uint8_t
{
    tried,   // it is about to be put back
    waits,   // it can't be put back yet: the song hasn't it, however far it counts by the next time, and no try failed
    setAside // it isn't put back any more
};

// Adds that to a take's journal, after the whole lines read, and to what was read of it; for one that waits, with the song's
// count of its IDs as it opened (TakeJournal::waitedFrom). At once, on the calling thread; false, with nothing changed, where
// it can't be written.
bool addToJournal (const juce::File&, TakeJournal&, TakeFate, std::uint64_t idCountAsOpened = 0);

// What became of a take's sound file, and how many frames of sound it plays.
struct TakeSound
{
    enum class State : std::uint8_t
    {
        plays,
        gone,      // it isn't there
        held,      // it can't be read, or its header not be put right, as things are: another program holds it, or the drive is full
        unreadable // it is no file of a take's: a power cut left nothing of its header, or it is a link to another place
    };

    State state = State::gone;
    std::int64_t frames = 0;

    bool operator== (const TakeSound&) const = default;
};

// Puts right what a WAV file's header (RIFF or RF64) says of its length, from the file's own, for a take cut off as it was
// written: as many whole frames as are there, however few or many the header says. A file whose header is whole stays as it
// is, also one that another program saved again since. So does one whose header isn't laid out as a take's, which plays only
// where it is whole and holds sound: it may be the user's.
TakeSound mendWavFile (const juce::File&);

//==============================================================================
// A take's journal as the take writes it (message thread): what has happened since is added in turn, and handed to the
// journals' thread in one piece (write()).
class TakeJournals;

class TakeJournalWriter
{
public:
    // Where the take started, once.
    void addStart (std::int64_t sample, std::int64_t clock);

    // Something played live. A controller is thinned as the take thins it (Take::controlSeconds): a value that repeats the one
    // before is left out, and one within a millisecond of the last of those not handed on yet takes that one's place. Once
    // the journal is very long (TakeJournals::bytesInFull), so does any after one of those: each controller's value is
    // written once each time the journal is.
    void addPlayed (const devices::NoteEvent&, std::int64_t clock);

    // How long the take is, in samples.
    void addLength (std::int64_t);

    // That the take's clips are in the song now, made from this count of its IDs on (TakeJournal::placed). Nothing comes
    // after: the file is closed, and written out to the drive with the take's sound files, whole by then. Where that can't
    // be written, the journal goes. One that says so already, of a take put back after a crash, stays as it is.
    void addPlaced (std::uint64_t idCount);

    // Hands on what was added since; and, with toDrive, has the system write all of the journal out to the drive, and the
    // take's sound files with it where it lets a second hand on them do so (not on Windows, which writes them out by itself
    // within seconds), so that a power cut loses no more than what came after.
    void write (bool toDrive = false);

    // Deletes the journal: the take was dropped.
    void drop();

private:
    friend class TakeJournals;
    class File;

    TakeJournalWriter (BackgroundJobs&, std::shared_ptr<File>, double rate, std::size_t bytesInFull);

    BackgroundJobs& jobs; // the journals', which go after every take of theirs
    const std::shared_ptr<File> file;
    const std::int64_t millisecond; // in samples
    const std::size_t bytesInFull;  // the journals'

    std::string lines;                                    // not handed on yet, but for what was played
    std::vector<engine::Engine::PlayedEvent> playedSince; // which goes before them
    std::vector<int> lastValue;                           // each controller's (Take::getKey()), -1 for none
    std::vector<int> lastSince;                           // where its last one is in playedSince, -1 for none
    std::size_t written = 0;                              // how many bytes were handed on in all
    bool isPlaced = false;                                // whether the file says so already
    void addPlayedLines();
};

// The journals of one song's takes, which its playback session keeps, and the thread that writes them. Message thread.
class TakeJournals final : private juce::Timer
{
public:
    // How long a journal gets with every value of its controllers that a take keeps, in bytes: a minute or two of ten keys
    // held whose pressure never rests, half an hour of one wheel. For tests: less.
    static constexpr std::size_t defaultBytesInFull = (std::size_t) 64 << 20;

    explicit TakeJournals (const Song&, std::size_t bytesInFull = defaultBytesInFull);
    ~TakeJournals() override; // waits for what is being written, then deletes them all: the song closes

    // A take's, as it starts, with what is known of it by then. None for a song without a project's file, which nothing opens
    // again.
    std::unique_ptr<TakeJournalWriter> begin (const TakeJournal&);

    // The journal a crash left, of a take that is put back: this song's own from now on.
    std::unique_ptr<TakeJournalWriter> goOnWith (const juce::File&, const TakeJournal&);

    // What may not be possible with a journal as things are (another program holds it, or the drive is full), done as soon as it
    // is: tried at once, then every few seconds on the journals' thread until it returns that it is done, and a last time as
    // the song closes.
    void keepTrying (std::function<bool()>);

    // For tests: waits until all that was handed on is written, and what is still to be done has been tried once more.
    void waitUntilWritten();

private:
    const Song& song;
    const std::size_t bytesInFull;
    std::vector<std::shared_ptr<TakeJournalWriter::File>> files;

    std::vector<std::function<bool()>> undone; // on the journals' thread alone
    int numKept = 0;                           // how many were given to it, in all,
    std::atomic<int> numDone { 0 };            // and how many of them are done
    BackgroundJobs jobs { "Phazite take journal", 1, juce::Thread::Priority::normal };

    void tryAgain();
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE (TakeJournals)
};
} // namespace phazite
