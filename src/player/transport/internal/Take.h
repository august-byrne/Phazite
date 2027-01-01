// SPDX-License-Identifier: AGPL-3.0-or-later
// A take recorded through Phazite's own engine (Recording.h says what recording does): each armed track's audio input into
// a WAV file in the song's recordings folder (AudioRecorder.h), which a thread of its own writes, and the notes played live
// into the track live MIDI plays, from where the engine starts playing it (after the count-in) to where it stops, known to
// the sample from the engine's own playhead and clock (engine/core/Recording.h). What came in goes where it was heard: an
// input's sound earlier by the delays the audio device reports for its input and output, the song's delay compensation
// and the audio settings' correction (AudioIO::getRecordingCorrection(), player/engine/internal/AudioIO.h: how much earlier,
// in milliseconds, for a driver that reports its delays wrongly), a note by the output's delay and the delay compensation.
// While it records, the session that keeps it (PlaybackSession::startTake()) loops the range looped on purpose, takes
// round it of any length, the first time round from wherever recording started (AudioRecorder.h: TakeLoop), each one a
// take, the first too: as Logic Pro and Bitwig keep a partial first pass, an input's file starts with silence from the
// range's start when recording started within it. The song's own loop doesn't loop a take, which plays on past the song's
// end, nor does a punched one. Meanwhile it says what it has recorded so far, where it will go, for the playlist to draw it
// growing on each track it records onto, as Ableton Live does (player/transport/RecordingModel.h: getRecordingsInProgress()).
// Where the writing thread fell so far behind that sound was lost (a drive that stalls), its file has silence in its place,
// so that the rest stays where it was played, and the take says so as it is finished. A write that fails (a full drive, one
// that went away) ends the file there, whole: the session stops recording, keeping what was written, and the take says
// so; and where the drive has room for little recording, starting says so. Stopping waits for the writing thread to finish
// what it is writing, however long the drive takes. The notes keep those played just before the take's start, moved to it
// (a downbeat played a little early after the count-in), and the sustain pedal, the mod wheel and every other controller,
// the pitch bend, the keys' pressure (the channel's, and each note's: aftertouch) and program changes played on the track
// go into its clips beside them, as a MIDI file's import makes them: each on the MIDI channel it was played on, and what a
// take keeps and lets go of for each controller, for each channel. As it records it writes down what a crash would lose of
// it (TakeJournal.h), which makes it again when the project opens (recover()).
#pragma once

#include "AudioRecorder.h"
#include "TakeJournal.h"
#include "devices/core/Processor.h"
#include "engine/core/Engine.h"
#include "engine/core/TempoMap.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/notes/internal/Notes.h"
#include "model/transport/RecordingValues.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace phazite
{
class PlaybackSession;

namespace engine
{
    class Recording;
}

// How long a recording of so many bytes a second the space left on a drive holds, as the user is told when it is little
// (under littleSpaceSeconds) before recording starts: "about 4 minutes"; nothing when there is room enough.
inline constexpr double littleSpaceSeconds = 10.0 * 60.0;
std::optional<juce::String> describeLittleSpace (std::int64_t bytesFree, double bytesPerSecond);

class Take;

// From where in the song a take is recorded: where it is asked to begin, which Record Again records it from again; where the
// song plays from for it, before that for a pre-roll; and from where what comes in is kept then, the pre-roll itself left out
// (without, all of it). Recording.h: findRecordFrom() works them out.
struct RecordFrom
{
    BeatPosition begins, plays;
    std::optional<BeatPosition> keeps {};
};

// How a take starts (Take::start()): with nothing said, from where the song plays already.
struct TakeStart
{
    std::optional<RecordFrom> from {}; // whoever starts it puts the playhead where the song plays from next
    Take* goesOnFrom = nullptr;        // the take before, for one that goes on from it after a jump there
    const Take* inPlaceOf = nullptr;   // the one it is recorded in place of, dropped just before (Take::drop())
};

class Take
{
public:
    // Starts one, giving the session's engine what it records from its next block on; nothing if nothing would record
    // (no track for live MIDI to play, and none armed with an input the audio device has). Where the drive has little room
    // for its inputs, the session's problem report says so (describeLittleSpace()), and where an input's file can't be made,
    // which track isn't recorded (after a jump too). Nothing while the engine's plan is for another rate than the engine's
    // (the audio device started again, and the song isn't given for its rate yet). One that goes on from another after a
    // jump (PlaybackSession::locateWhileRecording()) is started whole, its files made, before the jump is asked for, which
    // it waits for (the next locate the message thread asks): it starts where the playhead lands, to the sample, the one
    // before handing it what the engine records once the jump is taken (engine/core/Recording.h); and it
    // records the inputs of the armed tracks that one recorded, no others: a track armed since waits for Stop, as it did
    // before the jump, when the audio device's inputs are opened for it (AudioRecorder::update()), and until then its input
    // isn't open to record. It keeps the notes played (keepPlayed()) once the one before is finished. One recorded in place
    // of another (PlaybackSession::startTakeAgain()) waits for the next locate too, the song playing on until then, and
    // records every armed track; a note played before it was asked for was the dropped one's, however soon it starts after.
    static std::unique_ptr<Take> start (PlaybackSession&, const TakeStart& = {});

    // One that a crash cut off, made again of what it wrote down (TakeRecovery.h), once it had started: ended where its
    // journal and its sound files end, of which it is told how many frames each input's plays (mendWavFile()), 0 for one that
    // can't be used; to be placed, on the tracks that the function given names for those it was recorded on (for notes, or for
    // audio), asked only for those that something goes on. The journal, by its file, is the song's own from then on. Nothing
    // if nothing was recorded. None of its sound files goes, whatever is kept of it.
    using FindTrack = std::function<TrackID (const TakeJournal::Track&, bool midi)>;
    static std::unique_ptr<Take> recover (PlaybackSession&, const juce::File& journalFile, const TakeJournal&,
                                          const std::vector<std::int64_t>& frames, const FindTrack&);

    // Dropped: the engine records nothing more of it, and its files and what it wrote down go. What the keyboards hold as it
    // goes stays known, for the one recorded in its place (TakeStart::inPlaceOf). The inputs of the tracks armed since it
    // started are opened, for which the audio device may start again: so its session no longer keeps it.
    void drop();

    // Where in the song it began: where it was asked to, or for one begun while the song played, where the engine took it
    // up (where the song is, until it has).
    BeatPosition getBeginning() const;

    // The armed tracks whose inputs it records.
    std::vector<TrackID> getInputTracks() const;

    // The sample rate it records at: the engine's as it started; and how many times the audio device had started then
    // (PlaybackHost::getDeviceStarts()). An audio device that starts again, at another rate or the same, ends it
    // (PlaybackSession::deviceStarted()).
    double getSampleRate() const noexcept { return rate; }
    int getDeviceStarts() const noexcept { return deviceStarts; }

    // The notes played live are kept for it from just before it starts (PlaybackSession::keepPlayedFrom()).
    void keepPlayed();

    // One that goes on from another after a jump: where the one before ended, and what it let go of there (the pedal held,
    // the bend away from its middle, the pressure) as it is placed (at once, or after a drag), which this one takes back as
    // it is placed if it carries it on from where that one ended (a jump that lands where the take before ended: known bug
    // 175), as nothing lets go between the parts of one take. And the tracks the one before's audio went on where its armed
    // tracks could no longer hold it, which this one's goes on too (placeTake()).
    void followOn (const Take& before);

    // The tracks it was recorded on that something of it was put into the song from, once it was placed (what went on a new
    // track beside one that could no longer hold it counts for that one).
    std::vector<TrackID> getTracksPlaced() const;

    // Writes down what has come in since the last time (TakeJournal.h): what was played, and how long it is, about once a
    // second. The session's timer calls it while it records, and so does its end.
    void keepJournal();

    // Whether a write of one of its files failed (a full drive), after which nothing more is written into any of them: the
    // session stops recording (any thread).
    bool hasFailedWriting() const noexcept { return writeFailed.load(); }

    // One not finished keeps nothing: its files go.
    ~Take();

    // The range the engine loops while it records, if any.
    std::optional<BeatRange> getLoop() const noexcept { return loop; }

    // Its clips, in the caller's undo step: each armed track's audio where it was played (AudioRecorder.h's placeTake()),
    // and the notes played, each where it was heard, kept to the punched range; round a looped range, once recording has
    // gone round it, those played before the range in a clip of their own and the rest folded into the range; quantized to
    // sixteenths when recordings are; with Overdub, in the first of the track's MIDI clips that they overlap, starting at
    // or before them, or else in a new clip over what was recorded; without, in place of the clips there. The controllers
    // and the bend played go into the clips the notes do, where they were heard, beside them (the pedal held down and the
    // bend away from its middle as the take started, at its start). Where an input's sound was lost, it tells the
    // session's problem report (PlaybackSession::onProblem) which track, where in the song and how much, in one message;
    // where a write failed, where its files end. It records nothing more. end() and then place(), at once.
    void finish();

    // Its end: the engine records nothing more, its files are written whole, and what it recorded is kept for place(), which
    // makes its clips; until then the song is as it was (a take stopped during a drag waits for the drag to end, so that its
    // Escape doesn't take the take back: player/transport/internal/Playback.h, stopPlaying()). Nothing to place if it hadn't
    // started, or its pre-roll wasn't over: its files go then, and place() says only that a write failed, if one did.
    void end();
    void place();

    // What it has recorded so far, where it will go (RecordingModel.h): each armed track's input from where it started, or its
    // pre-roll was over, to where it has got to (round a looped range, once recording has gone round it, what was played before
    // the range, and this time round from the range's start; punched in, what falls in the range), and the notes played into
    // live MIDI's track once there are any, over what they will be kept in. Once it has ended, what it recorded, until its
    // clips are placed (a take stopped during a drag, which waits for the drag's end: known bug 176), then nothing. Message
    // thread.
    std::vector<RecordingInProgress> getInProgress();

    // Where an armed track's input shows so far (as getInProgress() has it), without the notes: what its levels are drawn
    // over.
    std::vector<BeatRange> getInputRanges (TrackID) const;

    // An armed track's input so far: the loudest sample in each of so many columns across a stretch of the song, as this
    // time round a looped range plays it (and before the range, as the first time round played it), from 0 to 1; 0 where
    // nothing has come in yet. Once it has ended, all it recorded, until its clips are placed. Message thread.
    std::vector<float> getLevels (TrackID, BeatRange span, int columns) const;

    // Whether it records onto a track: one armed with an input the audio device has, or live MIDI's; and whether it shows
    // what it recorded there, until its clips are placed (getInProgress()).
    bool recordsOnto (TrackID) const;
    bool showsOn (TrackID) const;

    // For tests: holds the writing thread back until let go, as a drive that stalls holds it, from its next turn (holding it
    // waits for that); what comes in meanwhile waits in the inputs' buffers, and is lost once they are full.
    void holdWriting (bool held);

    // For tests: the drive its files are on is full from now on: a write that would make a file longer fails, as the
    // operating system fails it, and one over what a file holds already (its header, as the file is ended) doesn't.
    void fillDrive() noexcept { driveFull.store (true); }

    // Each controller's own place among what a take (and Capture) keeps of each, on each MIDI channel (1 to 16): the MIDI
    // controllers' by their numbers, then the bend's, the channel's pressure's, each note's pressure's by its note and the
    // program's.
    static constexpr std::size_t controlKeysPerChannel = 130 + 128 + 1;
    static constexpr std::size_t numControlKeys = 16 * controlKeysPerChannel;
    static std::size_t getKey (ControlKind, int number, int channel) noexcept;

    // How often a take and Capture keep a value of each controller at most, a note's pressure by its note: once a
    // millisecond, the latest at the time of the first, besides leaving out a value that repeats the one before. Not to be
    // heard: a MIDI cable carries a message a millisecond at most, for every controller together, and Phazite moves what
    // automation moves every 32 samples (0.7 ms at 48 kHz); and it bounds a long take of a keyboard that sends its keys'
    // pressure all the time (a thousand values a second for each key held, as ten keys held for five minutes are 3 million
    // at most, where a USB keyboard sending every key's pressure every 0.2 ms would make 15 million).
    static constexpr double controlSeconds = 0.001;

    // A controller's change played live (one of the engine's events), in MIDI's terms: its kind, its number (a controller's,
    // or a note's for its pressure; 0 for the others), its value (0 to 127, the bend 0 to 16383, a program change's the
    // program) and its channel (1 to 16), without a beat; none for a note.
    static std::optional<ControlValue> toControl (const devices::NoteEvent&);

private:
    explicit Take (PlaybackSession&);

    struct AudioTake;
    class Writer;
    class FileStream;

    PlaybackSession& session;
    double rate = 44100.0;                  // the engine's, as the take started
    std::optional<engine::TempoMap> tempo;  // the song's, as the take started
    engine::Recording* recording = nullptr; // the engine's, until finished
    std::int64_t keepFrom = 0;              // the engine's clock, from which the notes played are kept for it
    std::atomic<bool> writeFailed { false }, driveFull { false };
    std::vector<std::unique_ptr<AudioTake>> audio;
    std::unique_ptr<Writer> writer;
    TrackID midiTrack;                             // live MIDI's, as recording starts, or none
    std::optional<BeatPosition> begins, keepsFrom; // RecordFrom's
    std::optional<BeatRange> punch, loop;
    std::optional<TakeLoop> looped;             // the loop in the song's samples, as the engine plays it
    std::int64_t audioShift = 0, midiShift = 0; // how late an input's sound and a note come in, in samples
    bool finished = false;
    bool isRecovered = false; // recover()'s

    // The journal, none for a song without a file; how many of the notes played were looked at for it
    // (PlaybackSession::countPlayedEvents()); and how long the take was as that was written down last, and as the journal was
    // last written out to the drive: -1 before it started.
    std::unique_ptr<TakeJournalWriter> journal;
    std::uint64_t playedInJournal = 0;
    std::int64_t lengthInJournal = -1, lengthOnDrive = -1;
    void beginJournal();
    void keepJournal (bool isWhole);

    // A sample of the song, as the engine places a beat.
    std::int64_t toSample (BeatPosition) const;

    // Where what is kept of a take that started at a sample of the song begins: where its pre-roll ends, or right there.
    std::int64_t getKeptStart (std::int64_t startSample) const;

    // The loop in samples, as the engine plays it (Engine::process() rounds its ends to samples by the plan's tempo).
    std::optional<TakeLoop> getLoopInSamples() const;

    // The time round a looped range that the take has got to, once so many samples have been heard of it: that of the last
    // one (TakeLoop::getRound()); 0 without a loop.
    int getRoundHeard (std::int64_t heard) const;

    // How much silence an input's file starts with, for a take that started at a sample of the song: round a looped range
    // that recording started within, from the range's start to where what came in first was played, so that each time round
    // lies in the file where the range does, the first one too (AudioRecorder.h: TakePlace::lead); otherwise none.
    std::int64_t getLead (std::int64_t startSample) const;

    // The writing thread, then the message thread as the take ends: what has come into each input, written into its file
    // as far as so many frames of the take, once the take has started (where it started says how much silence each file
    // starts with).
    void write (std::int64_t upTo);

    // A note played live: its pitch and velocity, and where it was heard in the song, as if nothing looped, to where it
    // ended (or the take did, while it is held), in samples; and its MIDI channel (1 to 16).
    struct Played
    {
        int pitch = 60, velocity = 100;
        std::int64_t start = 0, end = 0;
        int channel = 1;
    };

    // A controller moved, the pitch bend, a key's pressure or a program change played live: in MIDI's own terms (a
    // controller's number, or a note's for its pressure, and the value from 0 to 127, or the bend from 0 to 16383, 8192 its
    // middle), and where it was heard in the song, as if nothing looped; and its MIDI channel (1 to 16).
    struct PlayedControl
    {
        ControlKind kind = ControlKind::controller;
        int number = 0, value = 0;
        std::int64_t at = 0;
        int channel = 1;
    };

    static std::size_t getKey (const PlayedControl& control) noexcept { return getKey (control.kind, control.number, control.channel); }

    // Notes and controls played live, in order, each where it goes in the song, and the samples of the song a clip of them
    // would go between: round a looped range, the range's (looped), whose notes are every time round's. Only what was played
    // in it (notes, and controls moved within it) makes a clip; the state it starts with (carried: the pedal held down, the
    // bend away from its middle, the channel's pressure held, a controller moved a moment before) and the pedal, the bend and
    // the pressure let go of just before its end (released: a control at or past a clip's end isn't played, and the song
    // plays its clips' controls as one stream, so a pedal left down would hold the next clip's notes) go only into a clip
    // that what was played made. Each channel's are its own.
    struct ChannelEnd
    {
        int pedal = 0, bend = 8192, pressure = 0; // the pedal's, the bend's and the channel pressure's at a part's end
    };

    struct PlayedNotes
    {
        std::vector<Played> notes {};
        std::int64_t from = 0, to = 0;
        bool looped = false;
        std::vector<PlayedControl> controls {}, carried {}, released {};
        std::array<ChannelEnd, 16> ends {}; // each MIDI channel's, by its number less 1

        bool isPlayed() const noexcept { return ! notes.empty() || ! controls.empty(); }
    };

    // Whether a control carried into a part (or a take) that starts where another ends carries on what that one let go of at
    // its end, which then needn't be let go of: the pedal still down, the bend or the pressure where it was.
    static bool carriesOn (const PlayedControl& carried, const PlayedControl& release, const PlayedNotes& endedPart) noexcept;

    // The notes played into live MIDI's track while it recorded, up to so many samples from its start, in the parts a
    // clip of them goes over, in order: those played in the punched range, in it; round a looped range, once recording has
    // gone round it, those played before the range (one held over its start ending there), then the rest folded into the
    // range (one held over its end ending there); or else all of them, where they were played. A note played up to
    // earlyNoteSeconds before the start (or the punched range's) starts there, but not for a take that goes on after a jump,
    // whose take before kept it. The start is where the pre-roll ends, if there was one: what was played in it is left out,
    // and until it is over the one part there is ends before it starts. The controls go the same way, a controller's value
    // that repeats the one before it left out.
    using PlayedEvents = std::deque<engine::Engine::PlayedEvent>;
    std::vector<PlayedNotes> collectNotes (const PlayedEvents&, std::int64_t startSample, std::int64_t startClock, std::int64_t length);
    static constexpr double earlyNoteSeconds = 0.1;
    bool afterJump = false; // it goes on from another after a jump

    // How many times the audio device had started as it started (PlaybackHost::getDeviceStarts()): one that starts again
    // meanwhile ends it.
    int deviceStarts = 0;

    // Each controller's last value on live MIDI's track as it started (by getKey()); -1 where none was played: the state a
    // take longer than the played events are kept for starts with (the take before's, after a jump or in place of one, where
    // live MIDI plays the same track still: what was held on another track let go as it left it). And brought up to now, by
    // what was played since that is still kept.
    std::array<int, numControlKeys> heldAtStart {};
    void bringHeldUpToNow();

    // What it recorded, as it ended, for place(), and for what the playlist shows until then: where it started, how long it
    // was, and its notes.
    struct Ended
    {
        std::int64_t startSample = 0, length = 0;
        std::vector<PlayedNotes> parts;
    };

    std::optional<Ended> ended;
    bool clipsPlaced = false;

    // Where it started and how long it is, while it records or once it has ended, until it is placed; none before it
    // started, or once placed.
    std::optional<std::pair<std::int64_t, std::int64_t>> getRecorded() const;
    std::vector<RecordingInProgress> getInputsInProgress() const; // getInProgress()'s inputs

    // What its clips let go of at its end, as they were placed, in the clip that holds what was played last there; and the
    // same of the take before, for one that goes on after a jump (followOn()).
    struct Seam
    {
        std::int64_t at = 0;              // where its last part ends, in the song's samples
        ClipID clip;                      // where it let go of them
        PlayedNotes end;                  // its last part's releases and its values at its end, without its notes
        std::vector<ControlValue> writes; // each release as it was written, in the same order
    };

    // Its own, set as it is placed; and the take before's, which the next one placed reads as it is placed, whenever the
    // take before was placed (at once, or once a drag ended: takes are placed in the order they ended, so the one before
    // first). What it names that was moved or deleted in between matches nothing then, and is left as it is.
    std::shared_ptr<std::optional<Seam>> seamAtEnd = std::make_shared<std::optional<Seam>>();
    std::shared_ptr<const std::optional<Seam>> seamBefore;

    // The track a take of each armed track went on where that track could no longer hold audio (placeTake(): a new one
    // below it), shared with the takes that go on from this one after a jump (followOn()) and one recorded in its place, so
    // that a recording's takes of one track all go on the one track made for them.
    std::shared_ptr<std::map<TrackID, TrackID>> madeTracks = std::make_shared<std::map<TrackID, TrackID>>();

    void placeNotes (const std::vector<PlayedNotes>&);
    void close (bool keep);

    // Where each input's sound was lost, as one message for the user ("Vocals at bar 4, beat 4 (2.0 s)"), each stretch where it
    // starts in the song, kept to what the take's clips keep (placeTake() says); empty if none was lost.
    juce::String describeLost (std::int64_t startSample) const;

    // Where a write failed, tells the session's problem report where the files end, or that no sound of it is kept.
    void tellFailedWrite (std::int64_t startSample) const;
    juce::String describeFailedWrite (std::int64_t startSample) const;

    // Where a sample of the song is, as the user reads it ("bar 4, beat 4").
    juce::String describeSample (std::int64_t) const;

    Take (const Take&) = delete;
    Take& operator= (const Take&) = delete;
};
} // namespace phazite
