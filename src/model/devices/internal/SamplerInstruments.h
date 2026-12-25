// SPDX-License-Identifier: AGPL-3.0-or-later
// The SFZ instruments a song's samplers play in their Instrument mode (docs/design/devices/sampler.md, "Instruments"). A
// sampler names its instrument's SFZ file where it is (Schema.h: samplerInstrument), never a copy: instruments are hundreds
// of megabytes that many songs share, so nothing of one goes into the project's folder, a preset's folder of sounds or a
// version, nor is swept as the project's unused audio. Putting one on a sampler, or taking it off, is an undo step;
// loading it is not, and changes nothing of the song.
//
// An instrument loads in the background (BackgroundJobs.h), the message thread waiting for nothing: its text read by
// Phazite's reader (Sfz.h: readFile()), each sound file it names found (relative to its folder, by its exact name or that
// name in another case, inside its tree: sfz::findFileInTree()) and read, its regions made the device's (mapSfzRegions()),
// then the instrument made (devices::SamplerInstrument::make()); the sampler plays nothing until it arrives, then takes it
// without a plan (SongPlayer::takeInstrument()). A recording is read whole into memory where it is short (its heads would
// keep half of it or more) or its format can't read a place again the same (an MP3); otherwise only its heads are read and
// kept, the stretch a note plays before the disk can catch up (engine::RecordingFile: from each region's start, as long as
// its highest key plays 0.4 s of it), and the rest is read from disk as it plays, by the engine's reading thread
// (engine::FileReader), within a bound of files open at once for every instrument (mostInstrumentFilesOpen).
//
// Loads are shared by the file's real path (its links resolved, compared as the file system compares names:
// makeInstrumentKey()), worked out on the load's thread: each naming begins a load, which there joins the load of the same
// real path that still runs, or that is done and whose files (its SFZ file and every file it included: their sizes and
// times, as the file system tells them: an edit that keeps a file's size within a coarse time, FAT's two seconds or some
// shares', isn't seen, until Reload) are as they were; one that failed isn't joined, and one whose files changed is read anew, for everything that
// names it (as Reload does). Meanwhile a sampler named anew plays the instrument loaded already under the path it names,
// if any, and takes the one its load ends with. An Undo or a Redo that names again what was let go of a moment ago takes
// what was kept as it is (mostKeptInstruments). The recordings aren't checked (hundreds of files): Reload reads them anew.
//
// A load nothing holds any more stops between two files it reads (its text's includes too) or two pieces of one, and frees
// what it read; closing a project waits for none, and quitting Phazite for a piece of each load still running at most. A
// project's playback session holds its samplers' loads (SamplerInstruments, below), which renders ask about before they
// start (getInstrumentsLoading()); a render of a song no session plays has loads of its own (OwnInstrumentLoads).
#pragma once

#include "devices/sampler/SamplerInstrument.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/SongValues.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/Sfz.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace phazite
{
namespace devices
{
    class Sampler;
}

namespace engine
{
    class FileReader;
}

struct DeviceValue;
struct SongState;
class BackgroundJobs;

// What a load keeps in memory at most: 1 GiB of samples for an instrument (as 32-bit floats, its first two channels), the
// recordings read whole and the heads of those read from disk together; a recording's length is unbounded. A region whose
// recording would keep more is left out, and counted as too large. And the files the instruments read from as they play
// have open at once, together: one past it closes the one read least lately (engine::OpenFiles).
inline constexpr std::int64_t mostInstrumentBytes = std::int64_t (1) << 30;
inline constexpr int mostInstrumentFilesOpen = 64;

// What a song's loads keep of the instruments no sampler names any more, so that an Undo and a Redo find them again: the
// last two let go of, and of those only as many, newest first, as hold no more than 512 MiB together (what one holds so
// far, while it still loads); one past that alone isn't kept at all, and stops loading.
inline constexpr int mostKeptInstruments = 2;
inline constexpr std::int64_t mostKeptInstrumentBytes = std::int64_t (1) << 29;

//==============================================================================
// A value one thread writes once and others read once it is there, published whole: what a load made, which its job
// writes and the message thread reads (tests/LockFreeTests.cpp races it). Never written twice.
template <typename Value>
class WrittenOnce
{
public:
    void write (Value value) noexcept
    {
        jassert (! there.load (std::memory_order_relaxed));
        written = std::move (value);
        there.store (true, std::memory_order_release);
    }

    const Value* read() const noexcept { return there.load (std::memory_order_acquire) ? &written : nullptr; }

private:
    Value written {};
    std::atomic<bool> there { false };
};

//==============================================================================
// The names in a folder's listing, by name and by name in lower case, for finding the one a path's piece names (one look
// in each index, however long the listing): the entry of exactly that name; else the one entry whose name is the same in
// another case; none where there is no such entry, and alike where two or more are (each of which the piece names as
// well as the other: the region is left out). A pure function of the names, the same on every system.
class FolderNames
{
public:
    explicit FolderNames (const std::vector<juce::String>& names);

    struct Found
    {
        enum class Kind
        {
            one,
            none,
            alike
        };

        Kind kind = Kind::none;
        juce::String name {};
    };

    Found find (const juce::String& piece) const;

private:
    std::set<juce::String> exact;
    std::map<juce::String, std::vector<juce::String>> byLowered;
};

// Why a sound file that an instrument's region plays is left out, if it is (InstrumentInfo::LeftOutLoading).
enum class SoundProblem
{
    none,
    notFound,
    notSound,
    tooLarge,
    outsideFolder,
    namesAlike
};

// A sound file a region names found (sfz::Instrument::samples' path, from the SFZ file's folder): by its exact name, or,
// piece by piece, the entry of each folder whose name is that piece (FolderNames: its own name, else the one in another
// case; an instrument made on Windows names "Samples\C4.WAV" for "samples/c4.wav", as players find it), each folder
// listed once a load and indexed by name (one look a piece, however long the folder); then only where the reader's rule
// for its includes takes it (sfz::findFileInTree(): a regular file inside the instrument's tree). A folder is listed only
// where that rule puts it inside the tree (sfz::findPathInTree()), its links resolved by name before it is asked of.
class SoundFinder
{
public:
    explicit SoundFinder (const juce::File& sfz);

    std::pair<std::optional<juce::File>, SoundProblem> find (const std::string& path);

private:
    // A folder's entries, its files' names and its folders' apart; a link's (never followed here) in both, which the
    // reader's rule then judges.
    struct Listing
    {
        FolderNames files, folders;
    };

    const juce::File main;
    std::map<juce::String, std::unique_ptr<Listing>> listings; // by the path from the main file's folder

    const Listing* list (const juce::String& relative);
};

// What loads are shared by: an instrument's file by its real path (its links resolved, as the system names it), compared
// as the file system compares names: in any case where it ignores case (Windows, macOS), exactly elsewhere. A pure function
// of the path; the system's way is fileNamesIgnoreCase.
juce::String makeInstrumentKey (const juce::String& realPath, bool namesIgnoreCase);
#if JUCE_WINDOWS || JUCE_MAC
inline constexpr bool fileNamesIgnoreCase = true;
#else
inline constexpr bool fileNamesIgnoreCase = false;
#endif

//==============================================================================
// The folder that a song's instruments are named from: its project file's, or none for a song without a file.
juce::File getSongFolder (const Song&);

// An instrument's name as the user reads it: its file's, without the marks that would hide or reorder it
// (sfz::makeShowable()).
juce::String showInstrumentName (const juce::File&);

// An instrument's SFZ file as a song or a preset names it, and the file a name names: the one pair of functions every
// reader and writer of the name goes through. Within the packs' folder by its pack's form ("pack:Phazite Grand
// Piano/Grand Piano.sfz": SamplerInstrumentModel.h, getPacksFolder()), read back from this computer's packs' folder and
// judged by its text alone (isPackInstrumentPath()); else within a folder (the project's, or a preset's) relative to it;
// else "~/" and the rest for one under the user's home folder; else its full path (WholeFile.h: writeSongPath()); and
// back, judged by where it leads as readSongPath() judges it (never a network path). Empty, and none, for a file whose
// name doesn't end in ".sfz" (in any case), and none for the pack's form while no packs' folder is set. Any thread;
// neither asks the disk.
juce::String writeInstrumentPath (const juce::File&, const juce::File& folder);
juce::File readInstrumentPath (const juce::String& path, const juce::File& folder);

// A device's instrument, as a sampler's value names it (none for any other device, or a sampler that names none), with
// the song's folder.
juce::File findSamplerInstrument (const Song&, const DeviceValue&);
juce::File findSamplerInstrument (const Song&, DeviceID);

// Puts an instrument on a sampler, as one undo step named after it ("Put Grand Piano on the Sampler", its name shown as
// sfz::makeShowable() shows it, as everywhere it is shown): the sampler names its file and plays in Instrument mode; the
// sample it had stays named, so that another mode plays it again. Its load begins in the background. False, changing
// nothing, for a device that isn't a sampler, a file that isn't an instrument's (isInstrumentFile()), or one the song
// couldn't name back (readInstrumentPath(): a network path); whether the file is there is the load's to find.
bool setSamplerInstrument (Song&, DeviceID, const juce::File&);

// Takes a sampler's instrument off, as one undo step ("Take the Instrument off the Sampler"): Instrument mode plays nothing.
// Nothing for one that names none.
void clearSamplerInstrument (Song&, DeviceID);

// Loads a sampler's instrument again from its files, as they are now (one changed on the disk: nothing watches them), for
// every sampler, in any song, that names it; they play what they had until the new load arrives. Not an undo step, and no
// change of the song. Nothing without a playback session.
void reloadSamplerInstrument (Song&, DeviceID);

// What a sampler's instrument is, and how far its load is (SamplerInstrumentModel.h), through the song's session: none
// for a device that isn't a sampler, or names no instrument; named but not loading, without a session.
InstrumentInfo getInstrumentInfo (const Song&, DeviceID);

// Its counts that move as it plays (SamplerInstrumentModel.h), alone, of the load the session holds for the sampler now:
// zero for none loaded, or without a session.
InstrumentPlayCounts getInstrumentPlayCounts (const Song&, DeviceID);

// The instruments the song's samplers name that still load, by name, each once (none without a session).
juce::StringArray getInstrumentsLoading (const Song&);

// The instrument a sampler's SOUNDS name (its path as saved: getDeviceSound()), into the sampler, as what plays the song gives it its sounds
// (SongPlayer::loadSounds()): the one loaded already, from whichever load holds it (a session's, or a render's own:
// OwnInstrumentLoads); none while it loads (the sampler plays nothing until it arrives: SongPlayer::takeInstrument()), and
// none for none. Where readNow, one not loaded yet is read here and now, on the caller's thread: the fuzzer's alone; never
// what plays a song (SongPlayer), whose message thread reads no recording. It plays as a render does
// (makeRenderInstrument()).
void loadSamplerInstrument (devices::Sampler&, const Song&, const juce::String& instrumentPath, bool readNow);

// The instrument loaded already under the path a sampler's SOUNDS name, as loadSamplerInstrument() finds it, shared with every
// sampler that plays it live; none while it loads.
std::shared_ptr<const devices::SamplerInstrument> findLoadedInstrument (const Song&, const juce::String& instrumentPath, bool readNow);

// An instrument as a render plays it: its recordings read from disk each a copy of its own, which reads a place as a voice
// asks for it, on the render's thread, so that a render never misses a read (engine::RecordingFile::makeForRender()); the
// same instrument where none is read from disk. Any thread but the audio thread.
std::shared_ptr<const devices::SamplerInstrument> makeRenderInstrument (const std::shared_ptr<const devices::SamplerInstrument>&);

// An instrument played live from now on: its recordings read from disk by the reader given, the engine's (PlaybackHost's),
// their chunks let go of by the count of blocks played given (engine::RecordingFile::playLive()). Message thread, as what
// plays the song gives a sampler its instrument (SongPlayer::giveInstrument()); once for each, a second call doing nothing.
void playInstrumentLive (const devices::SamplerInstrument&, engine::FileReader&, const std::atomic<std::uint64_t>& blocks);

// A render's instrument (makeRenderInstrument()) lets go of what it read and no voice reads now: between a render's parts,
// on its thread, so that a long render keeps no more than its voices read.
void letGoOfUnreadRecordings (const devices::SamplerInstrument&);

// A song written into another folder by Save As (Project::saveCopyAs()), as its copy names its instruments: one that lay
// inside the old project's folder but outside the folders the copy takes along (the copied, each a folder of it) named by
// its whole path (writeInstrumentPath() against the new folder), as the copy doesn't take it; every other as it was. Pure.
SongState nameInstrumentsForCopy (SongState, const juce::File& fromFolder, const juce::File& toFolder,
                                  const juce::Array<juce::File>& copied);

// The sound files an instrument's text names, found as its load finds them (its tree, any case), for Clean Up, which never
// offers them as the project's unused audio; none where its text can't be read (or once stopped). Each is spelt from the
// instrument's folder as the file given spells it (its way from there as the load found it), not as the load's rule spells
// the folder (where its links lead, its long names): Clean Up compares them with what it lists of a folder named so. Any
// thread: it reads the text, and lists the folders on the way, but opens no sound file.
std::optional<std::vector<juce::File>> findInstrumentRecordings (const juce::File& instrument, const std::function<bool()>& stopped);

//==============================================================================
// From the reader's regions to the device's (one pure function): each region of the reader (Sfz.h) as the device plays
// it (devices/sampler/SamplerInstrument.h), field by field, with what the load learnt of each sound file from the file
// itself, by the reader's index of it:
struct RecordingFacts
{
    int source = -1;                                           // its place among the instrument's sources; -1: left out
    std::int64_t length = 0;                                   // its samples
    std::optional<int> rootKey {};                             // the note its own data name (a WAV's MidiUnityNote)
    std::optional<std::pair<std::int64_t, std::int64_t>> loop; // its own loop: its first sample, and one past its last
};

// The regions made, and those left out here, each counted once: their recording left out (by the load), or a start at or
// past their recording's end.
struct MappedRegions
{
    std::vector<devices::SamplerInstrument::Region> regions {};
    int recordingLeftOut = 0, startPastEnd = 0;
};

// Keys, velocities, key tracking, volume, pan, start, the envelope's times, the round robin, the chances and the trigger one
// to one; tune as it is (make() keeps it within the device's range); percents (sustain, velocity tracking) made 0 to 1;
// the end, one past the last sample played already, or the recording's end; the root from the file where the region says
// so (pitch_keycenter=sample: its MidiUnityNote, else 60); a region that gives no loop_mode loops continuously where its
// file has a loop of its own, and not otherwise (SFZ's rule); a loop mode whose region gives no points takes the file's,
// and without those the whole recording; one_shot as the device's oneShot; the groups that a region's off_by names and
// some region is in numbered from 1 in their order (the device's numbers), "no group" and every other group 0, an off_by
// naming no group a region is in 0; the pedal's either as any.
MappedRegions mapSfzRegions (const std::vector<sfz::Region>&, const std::vector<RecordingFacts>& bySample);

//==============================================================================
// The loads of the instruments a song's samplers name, for its playback session (PlaybackSession.h), which owns one and
// polls it at its timer's ticks (poll()): each begun as a sampler names its file (at the tick after the devices change, and
// at once where a render or the window asks), shared with every sampler and song that names the same real path (above),
// let go of once none does (the newest kept a while, within mostKeptInstruments and mostKeptInstrumentBytes, so that an Undo
// and a Redo don't read an instrument again), and moved on from where another read the same files anew (a Reload, files
// changed) or its jobs went. What arrives goes to the session's player at the tick after its load ended (arrived), and a load that ends
// without some of its recordings, or that couldn't read its text, is told once for each instrument while Phazite runs
// (problem: reloadSamplerInstrument() tells it again). Message thread.
class SamplerInstruments final : private SongValues::Listener
{
public:
    using Arrived = std::function<void (const juce::File& instrument, std::shared_ptr<const devices::SamplerInstrument>)>;
    using Problem = std::function<void (const juce::String& title, const juce::String& message)>;

    // Its loads run on the jobs given (PlaybackHost's), which outlive it.
    SamplerInstruments (Song&, BackgroundJobs&, Arrived, Problem);
    ~SamplerInstruments() override;

    // Begins the loads of what the song names now that have none, and lets go of what it no longer names.
    void sync();

    // At a tick of the session's timer: a sync() if the devices changed since, the loads that ended since handed on, and a
    // load whose recordings failed on the disk as they played told (once). Nothing else, while nothing changes or loads.
    void poll();

    // The instruments still loading, by name, each once (after a sync()); and those that couldn't be read, each once, in the
    // words a render says it with ("Grand couldn't be read: the file isn't there").
    juce::StringArray getLoading();
    juce::StringArray describeFailed();

    // A sampler's instrument (getInstrumentInfo()), and its load begun anew (reloadSamplerInstrument()): its files read again
    // for every sampler and song that names them.
    InstrumentInfo getInfo (DeviceID);
    InstrumentPlayCounts getPlayCounts (DeviceID) const;
    void reload (DeviceID);

    struct Load; // shared by every sampler, here and in other songs, that names its file

private:
    // A sampler's instrument: the file it names (which a load shared through a link may name by another path), its load.
    struct Named
    {
        juce::File file;
        std::shared_ptr<Load> load;
    };

    Song& song;
    BackgroundJobs& jobs;
    Arrived arrived;
    Problem problem;
    std::map<DeviceID, Named> loads;            // each sampler's that names one
    std::vector<std::shared_ptr<Load>> letGo;   // those kept a while, newest last (mostKeptInstruments)
    std::vector<std::shared_ptr<Load>> waiting; // those taken since, whose end poll() hands on

    // A load read anew (a Reload, files changed), and the done one it replaces, held until it lands, beyond any bound.
    std::vector<std::pair<std::shared_ptr<Load>, std::shared_ptr<Load>>> bridged;
    bool devicesMoved = false;
    std::uint64_t seenStale = 0; // the loads superseded or abandoned anywhere, as last seen

    std::shared_ptr<Load> findOrStart (const juce::File&);
    void ended (const std::shared_ptr<Load>&);
    void replaceStale(); // what holds a load superseded or abandoned takes the newer, or one begun anew
    void trimLetGo();    // what is kept, within its bounds
    void pruneWaiting(); // only what is named or kept waits (endBridges() first)
    void endBridges();   // what was replaced let go of once what replaced it landed, or is named no more
    void tellFailures(); // a load whose recordings failed on the disk as they played, told once for each load

    void devicesChanged (const std::vector<SongValues::DeviceChange>&, const std::vector<DevicePlace>&, const SongDevices&) override
    {
        devicesMoved = true;
    }

    JUCE_DECLARE_NON_COPYABLE (SamplerInstruments)
};

//==============================================================================
// The loads of a song no session plays (an old version's, which an export renders: model/project/), on a thread of their
// own, for as long as this lives: what plays the song then finds its instruments (loadSamplerInstrument()), which a render
// waits for (whenLoaded()) as it waits for its own plug-ins, so that the message thread reads no recording. Message thread.
class OwnInstrumentLoads final : private juce::Timer
{
public:
    explicit OwnInstrumentLoads (Song&);
    ~OwnInstrumentLoads() override;

    // Calls back once none of the song's instruments loads (at once where none does), on the message thread, unless this
    // has gone first.
    void whenLoaded (std::function<void()>);

    // Those that couldn't be read, in a render's words (SamplerInstruments::describeFailed()).
    juce::StringArray describeFailed();

private:
    std::unique_ptr<BackgroundJobs> jobs; // made first, gone last
    std::unique_ptr<SamplerInstruments> loads;
    std::function<void()> then;

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE (OwnInstrumentLoads)
};

//==============================================================================
// For tests: what a load calls on its thread before it reads each file (its SFZ file, then each sound file), where a test
// can hold it back; then left set until set again (nullptr: none), which waits for the calls under way to return, so
// that what a hook captured may go after it: never set it from inside a hook, or while one is held back without being
// let go of. And how many files loads have read since Phazite
// started (an SFZ file's text, a sound file), and how many loads are alive (begun and not yet freed, what they read with
// them).
void setInstrumentReadHook (std::function<void (const juce::File&)>);

// For tests: what a load calls on its thread as it looks for a load of its file's real path to share or supersede, holding
// itself (so that what let go of it meanwhile leaves it to this look), before it takes the registry of those loads; set and
// held as the read hook is.
void setInstrumentShareHook (std::function<void (const juce::File&)>);
std::uint64_t countInstrumentFilesRead() noexcept;
int countInstrumentLoadsAlive() noexcept;

// For tests: how many loads' jobs wait or run, each counted until it has ended (the last move of
// getInstrumentLoadsVersion() that is its own made) or was dropped unrun. A view that asked as a load ended may have read
// the version before the load's last move and the load after it, and so asks once more at its next tick: a test that counts
// what a view asks at rest waits for this to be 0 and for one tick more first.
int countInstrumentLoadJobs() noexcept;

// For tests: the bytes of let-go instruments kept (mostKeptInstrumentBytes until set; reset by giving it again).
void setKeptInstrumentBytes (std::int64_t) noexcept;

// For tests: what a load keeps at most (mostInstrumentBytes until set; reset by giving it again); every recording read
// whole, as if short, for loads begun after (false again: as the rule reads them); what the reading of a recording from disk
// as it plays calls on the thread that reads (the engine's reading thread, a render's; not a load's) before each read, where a test can hold it back (nullptr: none),
// set once no call of the one it replaces is under way or can begin (it waits for those under way: never set it from
// inside the hook, nor while it holds a call back without letting it go);
// the instruments' files open now and most open at once; and the samples read from them as they played or loaded, since
// Phazite started.
void setMostInstrumentBytes (std::int64_t) noexcept;
void setInstrumentsReadWhole (bool) noexcept;
void setRecordingReadHook (std::function<void (const juce::File&)>);
int countInstrumentFilesOpen();
int getMostInstrumentFilesOpen() noexcept;
std::int64_t countInstrumentSamplesRead() noexcept;
} // namespace phazite
