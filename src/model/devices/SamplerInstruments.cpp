// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SamplerInstruments.h"
#include "devices/core/SampleSource.h"
#include "devices/sampler/Sampler.h"
#include "engine/audio/RecordingFile.h"
#include "internal/Parameters.h"
#include "internal/SamplerSound.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h"
#include "model/playback/internal/PlaybackHost.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/playback/internal/SongPlayer.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-devices.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <system_error>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::devices;

//==============================================================================
// A load: its file, how far it is, and what came of it once done, which its job writes once (WrittenOnce): what it made, or
// the load it joined (one of the same real path running or loaded already, its files unchanged); shared by the job and by
// every sampler that names the file, through the handle (Load), whose going cancels it.
struct SamplerInstruments::Load
{
    // Why a sound file a region plays was left out, if it was (InstrumentInfo::LeftOutLoading).
    enum class Reason
    {
        none,
        notFound,
        notSound,
        tooLarge,
        outsideFolder,
        namesAlike
    };

    // What a load made: fixed once made, but for what its recordings read from disk count as they play (counts) and
    // whether a failure of theirs was told (failureTold).
    struct Result
    {
        std::shared_ptr<const devices::SamplerInstrument> instrument; // nullptr where its text couldn't be read
        sfz::Instrument read;                                         // the reader's lists and problem (its regions let go of)
        int soundFiles = 0, soundFilesLeftOut = 0;
        std::int64_t bytes = 0;       // what it keeps in memory: its recordings' heads, and those read whole
        int recordingsOnDisk = 0;     // its recordings read from disk as they play
        std::int64_t bytesOnDisk = 0; // the sizes of their files, taken as it loads
        std::shared_ptr<engine::RecordingFile::Counts> counts = std::make_shared<engine::RecordingFile::Counts>();
        mutable std::atomic<bool> failureTold { false };
        InstrumentInfo::LeftOutLoading leftOutLoading;
        std::vector<juce::String> notFound;
        int notFoundCount = 0;

        // The files its text was read from (sfz::Instrument::files) as they were then, which a new naming checks.
        struct Stamp
        {
            juce::File file;
            std::int64_t size = 0;
            juce::Time modified;
        };

        std::vector<Stamp> stamps;
    };

    struct Outcome
    {
        std::shared_ptr<const Result> result; // what it made itself
        std::shared_ptr<Load> joined;         // or the load it joined, whose result is its own
    };

    struct State
    {
        State (juce::File f, bool fresh);
        ~State();

        const juce::File file;
        const bool fresh;                       // a Reload's: reads anew, joins none begun before it
        const std::uint64_t number;             // in the order loads begin (loadsBegun): of two, the later is the newer read
        std::atomic<bool> cancelled { false };  // let go of: it stops
        std::atomic<bool> abandoned { false };  // stopped by its jobs' going, never to end: what holds it begins anew
        std::atomic<bool> superseded { false }; // another load of its real path read it anew since (newer)
        std::atomic<int> filesDone { 0 }, filesInAll { 1 };
        std::atomic<std::int64_t> bytes { 0 }; // what it holds so far of recordings
        WrittenOnce<Outcome> outcome;
        std::weak_ptr<Load> newer; // under the registry's lock (getRegistry())
    };

    Load (const juce::File& file, bool fresh)
        : state (std::make_shared<State> (file, fresh))
    {
    }

    ~Load() { state->cancelled.store (true); }

    std::shared_ptr<State> state;

    JUCE_DECLARE_NON_COPYABLE (Load)
};

namespace
{
    using Load = SamplerInstruments::Load;
    using Region = devices::SamplerInstrument::Region;

    std::atomic<std::uint64_t> filesRead { 0 }, loadsVersion { 0 }, loadsBegun { 0 };
    std::atomic<int> loadsAlive { 0 }, loadJobsLeft { 0 };

    // A load's job counted from its start until it has ended and what it held is gone, or until it was dropped unrun: held
    // by the job itself (countInstrumentLoadJobs()).
    struct LoadJobCount
    {
        LoadJobCount() noexcept { ++loadJobsLeft; }
        ~LoadJobCount() { --loadJobsLeft; }
        JUCE_DECLARE_NON_COPYABLE (LoadJobCount)
    };

    constexpr int mostNamesListed = 100; // the files not found an info names
    constexpr int readPiece = 1 << 16;   // the samples read at once, between which a load looks whether it should stop
    constexpr auto instrumentMode = (float) static_cast<int> (devices::Sampler::Mode::instrument); // the "mode" parameter's value

    // The tests' hook (setInstrumentReadHook()), set on the message thread and called on a load's, which holds it for as
    // long as the call lasts: setting another waits for the calls under way, so that what a hook captured may go once
    // another is set (or none).
    std::shared_mutex hookLock;

    std::function<void (const juce::File&)>& getHook()
    {
        static std::function<void (const juce::File&)> hook;
        return hook;
    }

    void callHook (const juce::File& file)
    {
        const std::shared_lock held (hookLock);

        if (const auto& hook = getHook(); hook != nullptr)
            hook (file);
    }

    // The tests' other hook (setInstrumentShareHook()), as the read hook is held.
    std::function<void (const juce::File&)>& getShareHook()
    {
        static std::function<void (const juce::File&)> hook;
        return hook;
    }

    void callShareHook (const juce::File& file)
    {
        const std::shared_lock held (hookLock);

        if (const auto& hook = getShareHook(); hook != nullptr)
            hook (file);
    }

    std::atomic<std::int64_t> keptBytes { mostKeptInstrumentBytes }; // setKeptInstrumentBytes()
    std::atomic<std::int64_t> mostBytes { mostInstrumentBytes };     // setMostInstrumentBytes()
    std::atomic<bool> readWhole { false };                           // setInstrumentsReadWhole()
    std::atomic<std::uint64_t> staleChanges { 0 }; // loads superseded or abandoned since Phazite started (SamplerInstruments::poll())

    // The tests' hook on what recordings read from disk as they play (setRecordingReadHook()), set on the message thread
    // and called on the threads that read (the engine's reading thread, a render's; never the audio thread), each call
    // under a shared hold of its lock for as long as it lasts, so that a setter, which holds it alone, waits for the calls
    // under way, and none of the hook it replaced begins after it.
    std::shared_mutex recordingHookLock;

    std::function<void (const juce::File&)>& getRecordingHook()
    {
        static std::function<void (const juce::File&)> hook;
        return hook;
    }

    // The files every instrument's recordings hold open as they play, all together.
    const std::shared_ptr<engine::OpenFiles>& getInstrumentFiles()
    {
        static const auto files = std::make_shared<engine::OpenFiles> (mostInstrumentFilesOpen);
        return files;
    }

    // A recording's file as the engine reads it: its first two channels (as the sampler plays them), read as the song's
    // player reads an audio clip's file (makeSampleReader(): which formats give a place read again the same). One opened
    // again as it plays calls the tests' hook before each read.
    class RecordingReader final : public engine::SampleReader
    {
    public:
        RecordingReader (std::unique_ptr<juce::AudioFormatReader> formatReader, juce::File recording, bool asItPlays)
            : reader (makeSampleReader (std::move (formatReader))),
              file (std::move (recording)),
              playing (asItPlays)
        {
        }

        int getNumChannels() const override { return juce::jlimit (1, 2, reader->getNumChannels()); }
        double getSampleRate() const override { return reader->getSampleRate(); }
        std::int64_t getLength() const override { return reader->getLength(); }
        bool readsAgainTheSame() const override { return reader->readsAgainTheSame(); }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
        {
            if (playing)
            {
                const std::shared_lock held (recordingHookLock);

                if (const auto& hook = getRecordingHook(); hook != nullptr)
                    hook (file);
            }

            return reader->read (buffer, start, numSamples);
        }

    private:
        const std::unique_ptr<engine::SampleReader> reader;
        const juce::File file;
        const bool playing;
    };

    // The loads of each file named, by its key (makeInstrumentKey() of the path named), each while anything holds it
    // (named, kept, or held while a Reload loads: bridged), the newest last: what loadSamplerInstrument() finds a
    // sampler's instrument in, the newest done (so that one named anew plays what is loaded already until its own load
    // ends, and one done is found before the tick that hands it on). Message thread.
    std::map<juce::String, std::vector<std::weak_ptr<Load>>>& getLoadsByFile()
    {
        static std::map<juce::String, std::vector<std::weak_ptr<Load>>> loads;
        return loads;
    }

    void rememberLoad (const juce::String& key, const std::shared_ptr<Load>& load)
    {
        auto& byFile = getLoadsByFile();
        std::erase_if (byFile,
                       [] (auto& entry)
                       {
                           std::erase_if (entry.second, [] (const std::weak_ptr<Load>& held) { return held.expired(); });
                           return entry.second.empty();
                       });

        auto& loads = byFile[key];
        std::erase_if (loads, [&load] (const std::weak_ptr<Load>& held) { return held.lock() == load; });
        loads.push_back (load);
    }

    // The load of each real path (makeInstrumentKey() of it) that a new one joins, or reads anew past (registerLoad()),
    // shared by the loads' jobs, which take its lock (as a load is superseded too).
    struct Registry
    {
        std::mutex lock;
        std::map<juce::String, std::weak_ptr<Load>> byRealPath;
    };

    Registry& getRegistry()
    {
        static Registry registry;
        return registry;
    }

    // The instruments whose notice was told while Phazite runs, by their files' full paths. Message thread.
    std::set<juce::String>& getToldInstruments()
    {
        static std::set<juce::String> told;
        return told;
    }

    juce::File getSongFolder (const Song& song)
    {
        return song.getFile() != juce::File() ? song.getFile().getParentDirectory() : juce::File();
    }

    juce::String toText (const std::string& utf8)
    {
        return juce::String::fromUTF8 (utf8.data(), (int) utf8.size());
    }

    // An instrument's name as the user reads it: its file's, without the marks that would hide or reorder it
    // (sfz::makeShowable()).
    juce::String showName (const juce::File& file)
    {
        return toText (sfz::makeShowable (file.getFileNameWithoutExtension().toStdString()));
    }

    // A file's path as the file system takes it, and a name it gives back as text.
    std::filesystem::path toPath (const juce::File& file)
    {
#if JUCE_WINDOWS
        return std::filesystem::path (file.getFullPathName().toWideCharPointer());
#else
        const auto* utf8 = file.getFullPathName().toRawUTF8();
        return std::filesystem::path (std::u8string (reinterpret_cast<const char8_t*> (utf8)));
#endif
    }

    juce::String toName (const std::filesystem::path& path)
    {
#if JUCE_WINDOWS
        return juce::String (path.wstring().c_str());
#else
        const auto text = path.u8string();
        return juce::String::fromUTF8 (reinterpret_cast<const char*> (text.data()), (int) text.size());
#endif
    }

    juce::String makeFileKey (const juce::File& file)
    {
        return makeInstrumentKey (file.getFullPathName(), fileNamesIgnoreCase);
    }

    // The load whose result is a load's: itself, or the one it joined (which joined none: one level at most).
    const Load& follow (const Load& load)
    {
        if (const auto* outcome = load.state->outcome.read(); outcome != nullptr && outcome->joined != nullptr)
            return *outcome->joined;

        return load;
    }

    // A load of a file that is done, with what it made; nullptr for one that isn't.
    std::shared_ptr<const Load::Result> findResult (const Load& load)
    {
        const auto* outcome = follow (load).state->outcome.read();
        return outcome != nullptr ? outcome->result : nullptr;
    }

    bool succeeded (const Load::Result& result)
    {
        return result.read.problem == sfz::Problem::none && result.instrument != nullptr;
    }

    // A load that will never end, its jobs gone (the jobs of a render that went): what names it begins anew.
    bool isAbandoned (const Load& load)
    {
        return follow (load).state->abandoned.load();
    }

    // What a load holds in memory so far, or the one it joined holds.
    std::int64_t getHeldBytes (const Load& load)
    {
        return follow (load).state->bytes.load();
    }

    // The newest load of a load's real path where another read it anew since (a Reload, or files changed): what everything
    // that holds the load takes instead; nullptr for one that wasn't, or whose newer has gone (begun anew: replace()).
    std::shared_ptr<Load> findNewer (const Load& load, bool& superseded)
    {
        const auto* at = &follow (load);
        std::shared_ptr<Load> newest;
        superseded = false;
        const std::scoped_lock held (getRegistry().lock);

        for (int step = 0; step < 64 && at->state->superseded.load(); ++step)
        {
            superseded = true;
            newest = at->state->newer.lock();

            if (newest == nullptr)
                return nullptr;

            at = newest.get();

            if (const auto* outcome = at->state->outcome.read(); outcome != nullptr && outcome->joined != nullptr)
                at = outcome->joined.get();
        }

        return newest;
    }

    // A load made the one of its real path that new ones join, superseding the one before (which everything that holds it
    // leaves for this one: SamplerInstruments::poll()). Under the registry's lock.
    void registerLoad (Registry& registry, const juce::String& key, const std::shared_ptr<Load>& load)
    {
        if (const auto before = registry.byRealPath[key].lock(); before != nullptr && before != load)
        {
            before->state->newer = load;
            before->state->superseded.store (true);
            ++staleChanges;
        }

        registry.byRealPath[key] = load;
        std::erase_if (registry.byRealPath, [] (const auto& entry) { return entry.second.expired(); });
    }

    // Whether the files a load's text was read from are as they were, asked of the disk: their sizes and times alone (an
    // edit that keeps a size within a coarse time, FAT's two seconds, isn't seen: Reload reads anew).
    bool areFilesUnchanged (const Load::Result& result)
    {
        return std::all_of (result.stamps.begin(), result.stamps.end(), [] (const Load::Result::Stamp& stamp)
                            { return stamp.file.getSize() == stamp.size && stamp.file.getLastModificationTime() == stamp.modified; });
    }

    //==============================================================================
    // A sound file a region names found (sfz::Instrument::samples' path, from the SFZ file's folder): by its exact name, or,
    // piece by piece, the entry of each folder whose name is that piece (FolderNames: its own name, else the one in another
    // case; an instrument made on Windows names "Samples\C4.WAV" for "samples/c4.wav", as players find it), each folder
    // listed once a load and indexed by name (one look a piece, however long the folder); then only where the reader's rule
    // for its includes takes it (sfz::findFileInTree(): a regular file inside the instrument's tree). A folder is listed only
    // where that rule puts it inside the tree (sfz::findPathInTree()), its links resolved by name before it is asked of.
    class SoundFinder
    {
    public:
        explicit SoundFinder (const juce::File& sfz)
            : main (sfz)
        {
        }

        std::pair<std::optional<juce::File>, Load::Reason> find (const std::string& path)
        {
            if (auto exact = sfz::findFileInTree (main, path))
                return { std::move (exact), Load::Reason::none };

            const auto pieces = juce::StringArray::fromTokens (toText (path), "/", "");
            juce::String relative;

            for (int i = 0; i < pieces.size(); ++i)
            {
                const auto& piece = pieces[i];
                const auto last = i == pieces.size() - 1;

                if (piece.isEmpty() || piece == ".")
                    continue;

                if (piece == "..")
                {
                    relative += "../";
                    continue;
                }

                const auto* listing = list (relative);

                if (listing == nullptr)
                    return { std::nullopt, Load::Reason::outsideFolder };

                const auto found = (last ? listing->files : listing->folders).find (piece);

                if (found.kind == FolderNames::Found::Kind::alike)
                    return { std::nullopt, Load::Reason::namesAlike };

                if (found.kind == FolderNames::Found::Kind::none)
                    return { std::nullopt, Load::Reason::notFound };

                relative += found.name + (last ? "" : "/");
            }

            if (auto found = sfz::findFileInTree (main, relative.toStdString()))
                return { std::move (found), Load::Reason::none };

            return { std::nullopt, Load::Reason::outsideFolder };
        }

    private:
        // A folder's entries, its files' names and its folders' apart; a link's (never followed here) in both, which the
        // reader's rule then judges.
        struct Listing
        {
            FolderNames files, folders;
        };

        const juce::File main;
        std::map<juce::String, std::unique_ptr<Listing>> listings; // by the path from the main file's folder

        const Listing* list (const juce::String& relative)
        {
            if (const auto found = listings.find (relative); found != listings.end())
                return found->second.get();

            auto& listing = listings[relative];
            const auto folder = sfz::findPathInTree (main, relative.trimCharactersAtEnd ("/").toStdString());

            if (! folder.has_value())
                return nullptr;

            std::vector<juce::String> files, folders;
            std::error_code error;

            for (std::filesystem::directory_iterator entries (toPath (*folder), error), end; ! error && entries != end;
                 entries.increment (error))
            {
                const auto kind = entries->symlink_status (error).type();

                if (error)
                    break;

                // A link or a junction (whatever else it is: never asked) in both.
                const auto name = toName (entries->path().filename());

                if (kind != std::filesystem::file_type::regular)
                    folders.push_back (name);

                if (kind != std::filesystem::file_type::directory)
                    files.push_back (name);
            }

            listing = std::make_unique<Listing> (Listing { FolderNames (files), FolderNames (folders) });
            return listing.get();
        }
    };

    // What a recording's own data say of how it plays, as the sampler reads them from a file put on it (SamplerSound.h:
    // readSampleSettings()): its root key and its loop.
    void readOwnFacts (const juce::AudioFormatReader& reader, std::int64_t length, RecordingFacts& facts)
    {
        const auto& data = reader.metadataValues;
        facts.length = length;

        if (const auto unity = data.getValue ("MidiUnityNote", "").getIntValue(); // not user text: WAV metadata
            data.containsKey ("MidiUnityNote") && juce::isPositiveAndBelow (unity, 128))
            facts.rootKey = unity;

        if (data.getValue ("NumSampleLoops", "0").getIntValue() > 0) // not user text: WAV metadata
        {
            const auto loopFrom = data.getValue ("Loop0Start", "-1").getLargeIntValue(); // not user text: WAV metadata
            const auto loopTo =
                data.getValue ("Loop0End", "-1").getLargeIntValue() + 1; // not user text: WAV metadata; its last sample, inclusive

            if (loopFrom >= 0 && loopTo > loopFrom && loopTo <= length)
                facts.loop = std::pair<std::int64_t, std::int64_t> { loopFrom, loopTo };
        }
    }

    // The heads a recording keeps for the regions that play it (engine/audio/RecordingFile.h): from where each starts, as
    // long as the fastest it plays it at asks (its keys above its root, its key tracking and tune; its root its file's where
    // it says so), no further than its end. A region that starts past the recording's end keeps none (it is left out).
    std::vector<engine::RecordingFile::Head> findHeads (const std::vector<const sfz::Region*>& regions, const RecordingFacts& facts,
                                                        double sampleRate)
    {
        std::vector<engine::RecordingFile::Head> heads;

        for (const auto* region : regions)
        {
            if (region->start < 0 || region->start >= facts.length)
                continue;

            const auto root = region->rootFromFile ? facts.rootKey.value_or (60) : region->root;
            const auto speed = engine::RecordingFile::getSpeedOf (root, region->loKey, region->hiKey, region->keyTrack, region->tune);
            const auto end = std::clamp<std::int64_t> (region->end.value_or (facts.length), region->start + 1, facts.length);
            heads.push_back ({ region->start, std::min (engine::RecordingFile::getHeadLength (sampleRate, speed), end - region->start) });
        }

        return heads;
    }

    // How many of a recording's samples its heads keep: whole chunks, each once.
    std::int64_t countKept (const std::vector<engine::RecordingFile::Head>& heads, std::int64_t length)
    {
        constexpr auto chunk = (std::int64_t) engine::RecordingFile::chunkSamples;
        std::set<std::int64_t> chunks;

        for (const auto& head : heads)
            for (auto at = head.start / chunk; at * chunk < std::min (length, head.start + std::max<std::int64_t> (1, head.length)); ++at)
                chunks.insert (at);

        std::int64_t kept = 0;

        for (const auto index : chunks)
            kept += std::min (chunk, length - index * chunk);

        return kept;
    }

    // A sound file the regions given play, its first two channels, with what it says of how it plays (readOwnFacts()): read
    // from disk as it plays, its heads read now (findHeads()), where they keep less than half of it and its format gives
    // the same samples for a place read again; otherwise read whole into memory. None, with why, for one that isn't a sound
    // Phazite reads, or whose samples kept would take the instrument past what it keeps in memory (mostInstrumentBytes).
    // What it keeps, and what it reads from disk, counted into the load's result. Stops, with none, once asked to.
    std::shared_ptr<devices::SampleSource> readRecording (const juce::File& file, const std::vector<const sfz::Region*>& regions,
                                                          RecordingFacts& facts, Load::Reason& reason, Load::Result& result,
                                                          const std::function<bool()>& stopped)
    {
        auto reader = makeAudioReader (file);

        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            reason = Load::Reason::notSound;
            return nullptr;
        }

        const auto channels = juce::jlimit (1, 2, (int) reader->numChannels);
        const auto length = (std::int64_t) reader->lengthInSamples;
        const auto rate = reader->sampleRate;
        const auto bytesOf = [channels] (std::int64_t samples)
        { return (std::int64_t) channels * samples * (std::int64_t) sizeof (float); };
        readOwnFacts (*reader, length, facts);

        auto recording = std::make_unique<RecordingReader> (std::move (reader), file, false);
        const auto heads = findHeads (regions, facts, rate);
        const auto kept = countKept (heads, length);
        const auto fromDisk = ! readWhole.load() && recording->readsAgainTheSame() && kept * 2 < length;

        if (result.bytes + bytesOf (fromDisk ? kept : length) > mostBytes.load())
        {
            reason = Load::Reason::tooLarge;
            return nullptr;
        }

        try
        {
            if (fromDisk)
            {
                const auto reopen = [file]() -> std::unique_ptr<engine::SampleReader>
                {
                    auto opened = makeAudioReader (file);
                    return opened != nullptr ? std::make_unique<RecordingReader> (std::move (opened), file, true) : nullptr;
                };

                auto made =
                    engine::RecordingFile::make (std::move (recording), reopen, getInstrumentFiles(), result.counts, heads, stopped);

                if (made == nullptr)
                {
                    reason = Load::Reason::notSound;
                    return nullptr;
                }

                result.bytes += made->getBytesKept();
                result.bytesOnDisk += std::max<std::int64_t> (0, file.getSize()); // its file's size, as the disk holds it
                ++result.recordingsOnDisk;
                return made;
            }

            juce::AudioBuffer<float> audio (channels, (int) length);

            for (std::int64_t at = 0; at < length; at += readPiece)
            {
                if (stopped())
                    return nullptr;

                const auto count = (int) std::min<std::int64_t> (readPiece, length - at);
                juce::AudioBuffer<float> piece (audio.getArrayOfWritePointers(), channels, (int) at, count);

                if (! recording->read (piece, at, count))
                {
                    reason = Load::Reason::notSound;
                    return nullptr;
                }
            }

            clearWhatIsNotSound (audio); // as the sampler's own sound is (SamplerSound.h: readSampleSound())
            result.bytes += bytesOf (length);
            return std::make_shared<devices::SamplesInMemory> (std::move (audio), rate);
        }
        catch (const std::bad_alloc&)
        {
            reason = Load::Reason::tooLarge;
            return nullptr;
        }
    }

    // A region left out for its recording's reason, counted.
    void countLeftOut (InstrumentInfo::LeftOutLoading& counts, Load::Reason reason)
    {
        switch (reason)
        {
            case Load::Reason::notFound:
                ++counts.notFound;
                break;
            case Load::Reason::notSound:
                ++counts.notSound;
                break;
            case Load::Reason::tooLarge:
                ++counts.tooLarge;
                break;
            case Load::Reason::outsideFolder:
                ++counts.outsideFolder;
                break;
            case Load::Reason::namesAlike:
                ++counts.namesAlike;
                break;
            case Load::Reason::none:
                break;
        }
    }

    // Where a load (self, on its job) shares one of its file's real path: none where it should read the files itself, which
    // makes it the one later loads share; else the load it joins, running or done (its files then checked unchanged on the
    // way: areFilesUnchanged()). A Reload's reads anew, and so does one past a load that failed or will never end, unless
    // the load it finds began after it: that one it joins, unless that will never end (and, done, as any done load).
    std::shared_ptr<Load> findShared (const Load::State& state, const std::weak_ptr<Load>& self)
    {
        const auto me = self.lock();

        if (me == nullptr)
            return nullptr;

        callShareHook (state.file);

        std::error_code error;
        const auto real = std::filesystem::weakly_canonical (toPath (state.file), error);
        const auto key = makeInstrumentKey (error ? state.file.getFullPathName() : toName (real), fileNamesIgnoreCase);
        auto& registry = getRegistry();
        std::shared_ptr<Load> done;

        {
            const std::scoped_lock held (registry.lock);
            const auto current = registry.byRealPath[key].lock();

            // One begun after this one got here first (two loads' jobs run at once, and this one's turn came later): that
            // is the newer read, which this one joins while it runs, a Reload's too, rather than superseding it. Else a
            // Reload pressed again while the first one's load had yet to get here made the first one's, let go of
            // meanwhile, supersede the second's as it went: what held the second then began a third, which read every file
            // again. Done, it is joined as any done load is, its files checked unchanged since (below); failed, its failure
            // is the later read.
            if (current != nullptr && current != me && current->state->number > state.number && ! current->state->abandoned.load())
            {
                const auto* outcome = current->state->outcome.read();

                if (outcome == nullptr || outcome->result == nullptr || ! succeeded (*outcome->result))
                    return current;

                done = current;
            }

            if (done == nullptr && ! state.fresh && current != nullptr && current != me && ! current->state->abandoned.load()
                && ! current->state->superseded.load())
            {
                const auto* outcome = current->state->outcome.read();

                if (outcome == nullptr)
                    return current; // still loading: joined, and arrives with it

                if (outcome->result != nullptr && succeeded (*outcome->result))
                    done = current;
            }

            if (done == nullptr)
            {
                registerLoad (registry, key, me);
                return nullptr;
            }
        }

        // Loaded already: the same files, or read anew past it, for everything that names it.
        if (areFilesUnchanged (*done->state->outcome.read()->result))
            return done;

        const std::scoped_lock held (registry.lock);
        registerLoad (registry, key, me);
        return nullptr;
    }

    // A load's work, on its job's thread or, for a player whose maker reads now, the caller's: its file's load shared where
    // one of its real path runs or is done (findShared(); a job's alone), else the text read, each sound file found and
    // read, the instrument made. Stops between two files it reads (an include too), or two pieces of one, once its load is
    // let go of or the jobs go (shouldStop), what it read freed with it. True once it has written what came of it.
    bool runLoad (Load::State& state, const std::weak_ptr<Load>& self, const BackgroundJobs::ShouldStop* shouldStop)
    {
        const std::function<bool()> stopped = [&state, shouldStop]
        { return state.cancelled.load() || (shouldStop != nullptr && (*shouldStop)()); };
        auto result = std::make_shared<Load::Result>();

        const auto finish = [&state, &result]
        {
            state.outcome.write ({ std::move (result), nullptr });
            ++loadsVersion;
            return true;
        };

        const auto stop = [&state, shouldStop]
        {
            // Its jobs going, not its handle: what still holds it begins anew (SamplerInstruments::poll()).
            if (! state.cancelled.load() && shouldStop != nullptr && (*shouldStop)())
            {
                state.abandoned.store (true);
                ++staleChanges;
            }

            ++loadsVersion;
            return false;
        };

        if (auto shared = findShared (state, self))
        {
            state.outcome.write ({ nullptr, std::move (shared) });
            ++loadsVersion;
            return true;
        }

        callHook (state.file);

        if (stopped())
            return stop();

        ++filesRead;
        result->read = sfz::readFile (state.file, {}, stopped);

        if (result->read.problem == sfz::Problem::stopped)
            return stop();

        for (const auto& file : result->read.files)
            result->stamps.push_back ({ file, file.getSize(), file.getLastModificationTime() });

        if (result->read.problem != sfz::Problem::none)
            return finish();

        const auto& samples = result->read.samples;
        result->soundFiles = (int) samples.size();
        state.filesInAll.store (1 + (int) samples.size());
        state.filesDone.store (1);
        ++loadsVersion;

        std::vector<std::shared_ptr<devices::SampleSource>> sources;
        std::vector<RecordingFacts> facts (samples.size());
        std::vector<Load::Reason> reasons (samples.size(), Load::Reason::none);
        std::vector<std::vector<const sfz::Region*>> regionsOf (samples.size()); // each sound file's, which say what it keeps
        SoundFinder finder (state.file);

        for (const auto& region : result->read.regions)
            if (juce::isPositiveAndBelow (region.sample, (int) samples.size()))
                regionsOf[(size_t) region.sample].push_back (&region);

        for (size_t i = 0; i < samples.size(); ++i)
        {
            if (stopped())
                return stop();

            auto [found, reason] = finder.find (samples[i]);

            if (found.has_value())
            {
                callHook (*found);

                if (stopped())
                    return stop();

                ++filesRead;

                if (auto recording = readRecording (*found, regionsOf[i], facts[i], reason, *result, stopped))
                {
                    facts[i].source = (int) sources.size();
                    sources.push_back (std::move (recording));
                }
                else if (stopped())
                {
                    return stop();
                }
            }

            reasons[i] = reason;

            if (reason != Load::Reason::none)
                ++result->soundFilesLeftOut;

            if (reason == Load::Reason::notFound)
            {
                if (result->notFoundCount++ < mostNamesListed)
                    result->notFound.push_back (toText (sfz::makeShowable (samples[i])));
            }

            state.bytes.store (result->bytes);
            state.filesDone.fetch_add (1);
            ++loadsVersion;
        }

        auto mapped = mapSfzRegions (result->read.regions, facts);

        for (const auto& region : result->read.regions)
            if (juce::isPositiveAndBelow (region.sample, (int) reasons.size()))
                countLeftOut (result->leftOutLoading, reasons[(size_t) region.sample]);

        result->leftOutLoading.startPastEnd = mapped.startPastEnd;
        result->instrument = devices::SamplerInstrument::make (std::move (sources), std::move (mapped.regions));

        // The reader's limits are the device's, so that it never refuses what the reader made.
        if (result->instrument == nullptr)
        {
            auto failed = std::make_shared<Load::Result>();
            failed->read.problem = sfz::Problem::tooLarge;
            result = std::move (failed);
        }

        result->read.regions = {}; // what the instrument holds now
        return finish();
    }

    // A load begun for a file, on the jobs given: its state shared with its job, which marks it done (what holds it polls),
    // and frees what it read where it was let go of meanwhile. Fresh: a Reload's, which reads the files anew.
    std::shared_ptr<Load> startLoad (const juce::File& file, BackgroundJobs& jobs, bool fresh)
    {
        auto load = std::make_shared<Load> (file, fresh);
        ++loadsVersion;
        jobs.add ([state = load->state, self = std::weak_ptr<Load> (load), counted = std::make_shared<LoadJobCount>()] (
                      const BackgroundJobs::ShouldStop& shouldStop) { runLoad (*state, self, &shouldStop); });
        return load;
    }

    // The instrument the newest load of the file that is done holds, from whichever song's: none while none is done.
    std::shared_ptr<const devices::SamplerInstrument> findLoaded (const juce::File& file)
    {
        if (const auto found = getLoadsByFile().find (makeFileKey (file)); found != getLoadsByFile().end())
            for (auto held = found->second.rbegin(); held != found->second.rend(); ++held)
                if (const auto load = held->lock())
                    if (const auto result = findResult (*load))
                        return result->instrument;

        return nullptr;
    }

    //==============================================================================
    // The words a load tells the user, in one place: once it ended without some of its recordings, or couldn't read its
    // text. None for one that left nothing out.
    juce::String describeProblem (const sfz::Instrument& read)
    {
        namespace problems = words::instruments::problems;

        // The problem, and where in the file it is, where the reader says.
        const auto where = [&read] (juce::String problem)
        {
            if (read.problemLine <= 0)
                return problem;

            const auto line = juce::String (read.problemLine);
            const auto place = read.problemFile.empty() ? juce::String (words::instruments::atLine (line))
                                                        : juce::String (words::instruments::atLineOf (line, toText (read.problemFile)));
            return juce::String (words::instruments::atPlace (problem, place));
        };

        switch (read.problem)
        {
            case sfz::Problem::tooLarge:
                return problems::tooLarge;
            case sfz::Problem::notText:
                return problems::notText;
            case sfz::Problem::includeRefused:
                return where (problems::includeRefused);
            case sfz::Problem::fileMissing:
                return read.problemInclude.empty() ? juce::String (problems::fileMissing)
                                                   : where (problems::includeMissing (toText (read.problemInclude)));
            case sfz::Problem::includeLoop:
                return where (problems::includeLoop);
            case sfz::Problem::includesTooDeep:
                return where (problems::includesTooDeep);
            case sfz::Problem::stopped: // a load let go of, which tells nothing
            case sfz::Problem::none:
                break;
        }

        return {};
    }

    std::optional<std::pair<juce::String, juce::String>> describeNotice (const juce::File& file, const Load::Result& result)
    {
        const auto name = showName (file);

        // In a pack this computer hasn't installed: the pack, which the Project view offers to download.
        if (const auto packs = getPacksFolder();
            result.read.problem == sfz::Problem::fileMissing && result.read.problemInclude.empty() && packs != juce::File())
            if (const auto pack = findInstrumentPack (writeInstrumentPath (file, {}));
                pack.isNotEmpty() && ! packs.getChildFile (pack).isDirectory())
                return std::pair { juce::String (words::instruments::packMissing),
                                   juce::String (words::instruments::packMissingWhy (name, pack)) };

        if (result.read.problem != sfz::Problem::none)
            return std::pair { juce::String (words::instruments::cantRead),
                               juce::String (words::instruments::cantReadWhy (name, describeProblem (result.read))) };

        if (result.soundFilesLeftOut > 0)
            return std::pair { juce::String (words::instruments::leftOut),
                               juce::String (words::instruments::leftOutWhy (name, juce::String (result.soundFilesLeftOut),
                                                                             juce::String (result.soundFiles))) };

        return std::nullopt;
    }
} // namespace

SamplerInstruments::Load::State::State (juce::File f, bool isFresh)
    : file (std::move (f)),
      fresh (isFresh),
      number (++loadsBegun)
{
    ++loadsAlive;
}

SamplerInstruments::Load::State::~State()
{
    --loadsAlive;
    ++loadsVersion;
}

//==============================================================================
namespace
{
    // The packs' folder the app set (setPacksFolder()), under its lock: instruments' names are read and written on any thread.
    std::mutex packsLock;
    juce::File packsFolder;

    constexpr const char* packPrefix = "pack:"; // not user text: how a saved name says its instrument is a pack's

    // The pieces of a name in the pack's form after "pack:", where the judge takes it (isPackInstrumentPath()).
    std::optional<juce::StringArray> splitPackPath (const juce::String& path)
    {
        if (! path.startsWith (packPrefix))
            return std::nullopt;

        const auto rest = path.substring (juce::String (packPrefix).length());
        juce::StringArray pieces;

        for (auto start = 0;;)
        {
            const auto slash = rest.indexOfChar (start, '/');
            pieces.add (rest.substring (start, slash < 0 ? rest.length() : slash));

            if (slash < 0)
                break;

            start = slash + 1;
        }

        const auto isRefused = [] (const juce::String& piece)
        {
            if (piece.isEmpty() || piece.containsOnly (". ") || piece.startsWithChar ('~') || piece.containsAnyOf ("\\:"))
                return true;

            for (const auto character : piece)
                if (character < 32 || character == 127)
                    return true;

            return false;
        };

        if (pieces.size() < 2 || std::any_of (pieces.begin(), pieces.end(), isRefused))
            return std::nullopt;

        return pieces;
    }
} // namespace

void setPacksFolder (const juce::File& folder)
{
    const std::scoped_lock lock (packsLock);
    packsFolder = folder;
}

juce::File getPacksFolder()
{
    const std::scoped_lock lock (packsLock);
    return packsFolder;
}

bool isPackInstrumentPath (const juce::String& path)
{
    return splitPackPath (path).has_value();
}

juce::String findInstrumentInPack (const juce::String& path)
{
    auto pieces = splitPackPath (path);

    if (! pieces.has_value())
        return {};

    pieces->remove (0);
    return pieces->joinIntoString ("/");
}

bool isInPackForm (const juce::String& path)
{
    return path.startsWithIgnoreCase (packPrefix);
}

juce::String findInstrumentPack (const juce::String& path)
{
    const auto pieces = splitPackPath (path);
    return pieces.has_value() ? (*pieces)[0] : juce::String();
}

juce::String writeInstrumentPath (const juce::File& file, const juce::File& folder)
{
    if (! isInstrumentFile (file))
        return {};

    // In a pack: by the pack's form, which another computer reads from its own packs' folder.
    if (const auto packs = getPacksFolder(); packs != juce::File() && file.isAChildOf (packs))
        if (const auto path = packPrefix + file.getRelativePathFrom (packs).replaceCharacter ('\\', '/'); isPackInstrumentPath (path))
            return path;

    return writeSongPath (file, folder);
}

juce::File readInstrumentPath (const juce::String& path, const juce::File& folder)
{
    if (! path.endsWithIgnoreCase (".sfz"))
        return {};

    // The pack's form: within this computer's packs' folder, or none.
    if (isInPackForm (path))
    {
        const auto packs = getPacksFolder();

        if (packs == juce::File() || ! isPackInstrumentPath (path))
            return {};

        const auto file = packs.getChildFile (path.substring (juce::String (packPrefix).length()));
        return file.isAChildOf (packs) && isInstrumentFile (file) ? file : juce::File();
    }

    const auto file = readSongPath (path, folder);
    return isInstrumentFile (file) ? file : juce::File();
}

bool isInstrumentFile (const juce::File& file)
{
    return file != juce::File() && getFileKind (file) == FileKind::instrument;
}

juce::File findSamplerInstrument (const Song& song, const DeviceValue& device)
{
    return isSampler (device) ? readInstrumentPath (getDeviceSound (device, schema::samplerInstrument), getSongFolder (song))
                              : juce::File();
}

juce::File findSamplerInstrument (const Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);
    return device != nullptr ? findSamplerInstrument (song, *device) : juce::File();
}

bool setSamplerInstrument (Song& song, DeviceID id, const juce::File& file)
{
    const auto folder = getSongFolder (song);
    const auto path = writeInstrumentPath (file, folder);

    // Only a file the song can name back (never a network path: readInstrumentPath()).
    if (! isSampler (song, id) || path.isEmpty() || readInstrumentPath (path, folder) != file)
        return false;

    const UndoStep step (song, words::steps::putOnSampler (showName (file)));
    setDeviceSound (song, id, schema::samplerInstrument, path);
    setValueSetByHand (song, { id, "mode" }, instrumentMode);
    return true;
}

void clearSamplerInstrument (Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);

    if (device == nullptr || ! isSampler (*device) || getDeviceSound (*device, schema::samplerInstrument).isEmpty())
        return;

    const UndoStep step (song, words::steps::takeInstrumentOff);
    setDeviceSound (song, id, schema::samplerInstrument, {});
}

void reloadSamplerInstrument (Song& song, DeviceID id)
{
    if (auto* session = findSession (song))
        session->getInstruments().reload (id);
}

InstrumentPlayCounts getInstrumentPlayCounts (const Song& song, DeviceID id)
{
    if (auto* session = findSession (song))
        return session->getInstruments().getPlayCounts (id);

    return {};
}

InstrumentInfo getInstrumentInfo (const Song& song, DeviceID id)
{
    if (auto* session = findSession (song))
        return session->getInstruments().getInfo (id);

    InstrumentInfo info;

    if (const auto file = findSamplerInstrument (song, id); file != juce::File())
    {
        info.file = file;
        info.name = showName (file);
    }

    return info;
}

juce::StringArray getInstrumentsLoading (const Song& song)
{
    auto* session = findSession (song);
    return session != nullptr ? session->getInstruments().getLoading() : juce::StringArray();
}

juce::StringArray getInstrumentsLoading (const ProjectContext& context)
{
    const auto* song = findSong (context);
    return song != nullptr ? getInstrumentsLoading (*song) : juce::StringArray();
}

std::uint64_t getInstrumentLoadsVersion() noexcept
{
    return loadsVersion.load();
}

std::shared_ptr<const devices::SamplerInstrument> findLoadedInstrument (const Song& song, const juce::String& instrumentPath, bool readNow)
{
    const auto file = readInstrumentPath (instrumentPath, getSongFolder (song));

    if (file == juce::File())
        return nullptr;

    if (auto loaded = findLoaded (file))
        return loaded;

    if (readNow)
    {
        const Load load (file, false);

        if (runLoad (*load.state, {}, nullptr))
            if (const auto result = findResult (load))
                return result->instrument;
    }

    return nullptr;
}

void loadSamplerInstrument (devices::Sampler& sampler, const Song& song, const juce::String& instrumentPath, bool readNow)
{
    sampler.setInstrument (makeRenderInstrument (findLoadedInstrument (song, instrumentPath, readNow)));
}

std::shared_ptr<const devices::SamplerInstrument> makeRenderInstrument (const std::shared_ptr<const devices::SamplerInstrument>& instrument)
{
    if (instrument == nullptr)
        return nullptr;

    std::vector<std::shared_ptr<devices::SampleSource>> sources;
    auto copied = false;

    for (const auto& source : instrument->getSources())
    {
        if (const auto* recording = dynamic_cast<const engine::RecordingFile*> (source.get()))
        {
            sources.push_back (recording->makeForRender());
            copied = true;
        }
        else
        {
            sources.push_back (source);
        }
    }

    if (! copied)
        return instrument;

    const auto regions = instrument->getRegions();
    return devices::SamplerInstrument::make (std::move (sources), { regions.begin(), regions.end() });
}

void playInstrumentLive (const devices::SamplerInstrument& instrument, engine::FileReader& reader, const std::atomic<std::uint64_t>& blocks)
{
    for (const auto& source : instrument.getSources())
        if (auto* recording = dynamic_cast<engine::RecordingFile*> (source.get()))
            recording->playLive (reader, blocks);
}

void letGoOfUnreadRecordings (const devices::SamplerInstrument& instrument)
{
    for (const auto& source : instrument.getSources())
        if (auto* recording = dynamic_cast<engine::RecordingFile*> (source.get()))
            recording->letGoOfUnread();
}

DeviceID addInstrumentTrack (ProjectContext& context, const juce::File& file, TrackID target)
{
    auto* song = findSong (context);
    const auto folder = song != nullptr ? getSongFolder (*song) : juce::File();
    const auto path = song != nullptr ? writeInstrumentPath (file, folder) : juce::String();

    if (path.isEmpty() || readInstrumentPath (path, folder) != file || (target.isValid() && ! hasTrack (*song, target)))
        return {};

    const auto name = showName (file);
    const UndoStep step (*song, words::steps::addDevice (name));
    auto made = makeOwnDevice (*song, devices::Sampler::typeID, { { "mode", instrumentMode } });
    auto& device = made.devices.front();
    device.sounds =
        device.sounds.set ((std::uint16_t) findSoundIndex (std::string_view (devices::Sampler::typeID), schema::samplerInstrument), path);
    const auto placed = placeDevice (*song, target, std::move (made), &getSelection (context));

    // A new track, made for it, named after it as an instrument preset's is, and coloured by what its name says.
    if (const auto track = placed.isValid() ? getDeviceChannel (*song, placed) : TrackID(); track.isValid() && track != target)
    {
        setTrackName (*song, track, name);

        if (const auto colour = getColourForName (name))
            setTrackColour (*song, track, *colour);
    }

    return placed;
}

//==============================================================================
MappedRegions mapSfzRegions (const std::vector<sfz::Region>& regions, const std::vector<RecordingFacts>& bySample)
{
    using Instrument = devices::SamplerInstrument;

    // The groups that matter: those a region's off_by names and some region is in, numbered from 1 in their order.
    std::set<std::int64_t> named, held;

    for (const auto& region : regions)
    {
        if (region.offBy.has_value())
            named.insert (*region.offBy);

        if (region.group.has_value())
            held.insert (*region.group);
    }

    std::map<std::int64_t, std::uint32_t> numbers;

    for (const auto group : named)
        if (held.contains (group))
            numbers.emplace (group, (std::uint32_t) numbers.size() + 1);

    const auto numberOf = [&numbers] (const std::optional<std::int64_t>& group) -> std::uint32_t
    {
        if (! group.has_value())
            return 0;

        const auto found = numbers.find (*group);
        return found != numbers.end() ? found->second : 0;
    };

    MappedRegions mapped;
    mapped.regions.reserve (regions.size());

    for (const auto& from : regions)
    {
        if (! juce::isPositiveAndBelow (from.sample, (int) bySample.size()) || bySample[(size_t) from.sample].source < 0)
        {
            ++mapped.recordingLeftOut;
            continue;
        }

        const auto& facts = bySample[(size_t) from.sample];

        if (from.start >= facts.length)
        {
            ++mapped.startPastEnd;
            continue;
        }

        Region to;
        to.source = facts.source;
        to.lowKey = from.loKey;
        to.highKey = from.hiKey;
        to.lowVelocity = from.loVelocity;
        to.highVelocity = from.hiVelocity;
        to.rootKey = from.rootFromFile ? facts.rootKey.value_or (60) : from.root;
        to.keyTracking = (float) from.keyTrack;
        to.tune = (float) from.tune;
        to.volume = (float) from.volume;
        to.pan = (float) from.pan;
        to.start = from.start;
        to.end = from.end.value_or (Region::toTheEnd);

        // The loop: the region's mode, else continuous where the file loops and none where it doesn't; its points the
        // region's, else the file's, else the whole recording.
        switch (from.loopMode.value_or (facts.loop.has_value() ? sfz::LoopMode::continuous : sfz::LoopMode::none))
        {
            case sfz::LoopMode::none:
                to.loop = Instrument::Loop::none;
                break;
            case sfz::LoopMode::oneShot:
                to.oneShot = true;
                break;
            case sfz::LoopMode::continuous:
                to.loop = Instrument::Loop::continuous;
                break;
            case sfz::LoopMode::sustain:
                to.loop = Instrument::Loop::whileHeld;
                break;
        }

        if (to.loop != Instrument::Loop::none)
        {
            to.loopStart = from.loopStart.value_or (facts.loop.has_value() ? facts.loop->first : 0);
            to.loopEnd = from.loopEnd.value_or (facts.loop.has_value() ? facts.loop->second : facts.length);
        }

        to.delay = (float) from.envelope.delay;
        to.attack = (float) from.envelope.attack;
        to.hold = (float) from.envelope.hold;
        to.decay = (float) from.envelope.decay;
        to.sustain = (float) (from.envelope.sustain / 100.0);
        to.release = (float) from.envelope.release;
        to.velocityAmount = (float) (from.velocityTrack / 100.0);
        to.trigger = from.trigger == sfz::Trigger::release ? Instrument::Trigger::keyUp : Instrument::Trigger::keyDown;
        to.decayPerSecond = (float) from.releaseDecay;
        to.sequenceLength = from.sequenceLength;
        to.sequencePosition = from.sequencePosition;
        to.lowChance = (float) from.loRandom;
        to.highChance = (float) from.hiRandom;
        to.group = numberOf (from.group);
        to.offBy = numberOf (from.offBy);

        switch (from.pedal)
        {
            case sfz::Pedal::either:
                to.pedal = Instrument::Pedal::any;
                break;
            case sfz::Pedal::down:
                to.pedal = Instrument::Pedal::down;
                break;
            case sfz::Pedal::up:
                to.pedal = Instrument::Pedal::up;
                break;
        }

        mapped.regions.push_back (to);
    }

    return mapped;
}

//==============================================================================
SamplerInstruments::SamplerInstruments (Song& s, BackgroundJobs& j, Arrived whenArrived, Problem whenProblem)
    : song (s),
      jobs (j),
      arrived (std::move (whenArrived)),
      problem (std::move (whenProblem))
{
    song.getValues()->addListener (this);
    sync();
}

SamplerInstruments::~SamplerInstruments()
{
    // What it holds is let go of: a load no other song holds stops, and nothing waits for it.
    song.getValues()->removeListener (this);
}

std::shared_ptr<Load> SamplerInstruments::findOrStart (const juce::File& file)
{
    // What was let go of a moment ago (an Undo, a Redo) as it is; every other naming a load of its own, which shares the
    // load of its real path in its job (findShared(): joined where it runs, and where it is done once its files are found
    // unchanged).
    for (const auto& load : letGo)
    {
        auto superseded = false;
        findNewer (*load, superseded);

        if (! superseded && ! isAbandoned (*load) && load->state->file == file)
            return load;
    }

    return startLoad (file, jobs, false);
}

void SamplerInstruments::sync()
{
    devicesMoved = false;
    std::map<DeviceID, Named> next;
    const auto folder = getSongFolder (song);
    const auto songDevices = getDevicesValue (song); // kept whole while it is walked

    for (const auto& entry : songDevices.devices)
    {
        const auto& device = entry.second;

        if (! isSampler (device))
            continue;

        const auto file = readInstrumentPath (getDeviceSound (device, schema::samplerInstrument), folder);

        if (file == juce::File())
            continue;

        if (const auto held = loads.find (device.id); held != loads.end() && held->second.file == file)
        {
            next[device.id] = held->second;
        }
        else
        {
            // Handed to its sampler at the next tick, done or not: one that ended between the player's look for it and now
            // reaches the sampler so too.
            auto load = findOrStart (file);

            if (std::find (waiting.begin(), waiting.end(), load) == waiting.end())
                waiting.push_back (load);

            rememberLoad (makeFileKey (file), load);
            next[device.id] = { file, std::move (load) };
        }
    }

    const auto isNamed = [&next] (const std::shared_ptr<Load>& load)
    { return std::any_of (next.begin(), next.end(), [&load] (const auto& entry) { return entry.second.load == load; }); };

    // What no sampler names any more, the newest kept a while (trimLetGo()).
    for (const auto& entry : loads)
        if (! isNamed (entry.second.load) && std::find (letGo.begin(), letGo.end(), entry.second.load) == letGo.end())
            letGo.push_back (entry.second.load);

    std::erase_if (letGo, isNamed);
    loads = std::move (next);
    trimLetGo();
    pruneWaiting();
}

void SamplerInstruments::poll()
{
    if (devicesMoved)
        sync();

    // Loads read anew since by another (a Reload, files changed), or whose jobs went: what holds them moves on.
    if (const auto changes = staleChanges.load(); changes != seenStale)
    {
        seenStale = changes;
        replaceStale();
    }

    // What is kept grows while it still loads.
    if (! letGo.empty())
        trimLetGo();

    if (! bridged.empty())
        endBridges();

    tellFailures();

    if (waiting.empty())
        return;

    std::vector<std::shared_ptr<Load>> done;

    std::erase_if (waiting,
                   [&done] (const std::shared_ptr<Load>& load)
                   {
                       if (findResult (*load) == nullptr)
                           return false;

                       done.push_back (load);
                       return true;
                   });

    for (const auto& load : done)
        ended (load);
}

void SamplerInstruments::tellFailures()
{
    // A recording whose file failed as it played, told once for each load's instrument (a Reload's is another), by what
    // tells.
    if (problem == nullptr)
        return;

    for (const auto& entry : loads)
    {
        const auto result = findResult (*entry.second.load);

        if (result != nullptr && result->counts->failed.load() > 0 && ! result->failureTold.exchange (true))
            problem (juce::String (words::instruments::cantReadPlaying),
                     juce::String (words::instruments::cantReadPlayingWhy (showName (entry.second.file))));
    }
}

void SamplerInstruments::replaceStale()
{
    std::map<Load*, std::shared_ptr<Load>> replaced;

    for (auto& entry : loads)
    {
        auto& load = entry.second.load;

        if (const auto found = replaced.find (load.get()); found != replaced.end())
        {
            load = found->second;
            rememberLoad (makeFileKey (entry.second.file), load);
            continue;
        }

        auto superseded = false;
        auto newer = findNewer (*load, superseded);

        if (! superseded && ! isAbandoned (*load))
            continue;

        // The newer load of its real path, or one begun anew where that has gone or the jobs it ran on went. The one it
        // held, done, is held while the newer loads, however large (what a plan made meanwhile finds: bridged).
        if (newer == nullptr || isAbandoned (*newer))
            newer = startLoad (entry.second.file, jobs, false);

        for (auto& bridge : bridged)
            if (bridge.first == load)
                bridge.first = newer;

        if (! isAbandoned (*load) && findResult (*load) != nullptr)
            bridged.emplace_back (newer, load);

        replaced[load.get()] = newer;

        if (std::find (waiting.begin(), waiting.end(), newer) == waiting.end())
            waiting.push_back (newer);

        load = std::move (newer);
        rememberLoad (makeFileKey (entry.second.file), load);
    }

    trimLetGo();
    pruneWaiting();
}

void SamplerInstruments::trimLetGo()
{
    // Gone: one superseded once its newer is done, one that will never end. Then the newest kept, as many as fit the bound
    // together (none for a bound of 0), the rest let go of (which stops one still loading).
    std::erase_if (letGo,
                   [] (const std::shared_ptr<Load>& load)
                   {
                       auto superseded = false;
                       const auto newer = findNewer (*load, superseded);
                       return isAbandoned (*load) || (superseded && (newer == nullptr || findResult (*newer) != nullptr));
                   });

    const auto bound = keptBytes.load();
    std::int64_t total = 0;
    auto kept = 0;
    auto cut = letGo.size(); // the newest are last: kept from the back

    while (cut > 0 && kept < mostKeptInstruments && bound > 0)
    {
        const auto bytes = getHeldBytes (*letGo[cut - 1]);

        if (total + bytes > bound)
            break;

        total += bytes;
        ++kept;
        --cut;
    }

    if (cut > 0)
    {
        letGo.erase (letGo.begin(), letGo.begin() + (std::ptrdiff_t) cut);
        pruneWaiting();
    }
}

void SamplerInstruments::pruneWaiting()
{
    // Only what a sampler names or what is kept waits, and a load replaced is held only while what replaced it is named:
    // one let go of whole stops (nothing else holding it).
    endBridges();

    std::erase_if (waiting,
                   [this] (const std::shared_ptr<Load>& load)
                   {
                       return std::find (letGo.begin(), letGo.end(), load) == letGo.end()
                              && std::none_of (loads.begin(), loads.end(),
                                               [&load] (const auto& entry) { return entry.second.load == load; });
                   });
}

void SamplerInstruments::endBridges()
{
    // Landed (done, or failed), or no sampler names what replaced it any more: what it replaced goes (a plan made since
    // finds the newer, or nothing to find).
    std::erase_if (bridged,
                   [this] (const auto& bridge)
                   {
                       return findResult (*bridge.first) != nullptr
                              || std::none_of (loads.begin(), loads.end(),
                                               [&bridge] (const auto& entry) { return entry.second.load == bridge.first; });
                   });
}

juce::StringArray SamplerInstruments::getLoading()
{
    sync();
    juce::StringArray loading;

    for (const auto& entry : loads)
        if (findResult (*entry.second.load) == nullptr)
            loading.addIfNotAlreadyThere (showName (entry.second.file));

    return loading;
}

juce::StringArray SamplerInstruments::describeFailed()
{
    sync();
    juce::StringArray failed;

    for (const auto& entry : loads)
        if (const auto result = findResult (*entry.second.load); result != nullptr && ! succeeded (*result))
            failed.addIfNotAlreadyThere (
                juce::String (words::instruments::fileCantRead (showName (entry.second.file), describeProblem (result->read))));

    return failed;
}

InstrumentInfo SamplerInstruments::getInfo (DeviceID id)
{
    InstrumentInfo info;
    const auto file = findSamplerInstrument (song, id);

    if (file == juce::File())
        return info;

    info.file = file;
    info.name = showName (file);
    auto found = loads.find (id);

    if (found == loads.end() || found->second.file != file)
    {
        sync(); // named a moment ago
        found = loads.find (id);
    }

    if (found == loads.end())
        return info;

    const auto& state = *follow (*found->second.load).state;
    const auto result = findResult (*found->second.load);

    if (result == nullptr)
    {
        info.state = InstrumentInfo::State::loading;
        info.filesDone = state.filesDone.load();
        info.filesInAll = state.filesInAll.load();
        return info;
    }

    const auto& read = result->read;
    info.filesDone = info.filesInAll = 1 + result->soundFiles;
    info.unread.assign (read.unread.begin(), read.unread.end());
    info.unreadOthers = read.unreadOthers;
    info.readAtStart.assign (read.readAtStart.begin(), read.readAtStart.end());
    info.readAtStartOthers = read.readAtStartOthers;
    info.leftOut = read.leftOut;
    info.leftOutLoading = result->leftOutLoading;
    info.notFound = result->notFound;
    info.notFoundCount = result->notFoundCount;
    info.bytes = result->bytes;

    if (! succeeded (*result))
    {
        info.state = InstrumentInfo::State::failed;
        info.problem = read.problem;
        info.problemLine = read.problemLine;
        info.problemFile = toText (read.problemFile);
        info.problemInclude = toText (read.problemInclude);
        return info;
    }

    info.state = InstrumentInfo::State::loaded;
    info.recordings = (int) result->instrument->getSources().size();
    info.recordingsOnDisk = result->recordingsOnDisk;
    info.bytesOnDisk = result->bytesOnDisk;
    info.notesCutShort = result->counts->late.load();
    info.recordingsUnreadable = result->counts->failed.load();
    info.bytesReading = std::max<std::int64_t> (0, result->counts->bytesReading.load (std::memory_order_relaxed));

    for (const auto& region : result->instrument->getRegions())
        info.regions.push_back ({ .lowKey = region.lowKey,
                                  .highKey = region.highKey,
                                  .lowVelocity = region.lowVelocity,
                                  .highVelocity = region.highVelocity,
                                  .trigger = region.trigger,
                                  .pedal = region.pedal });

    return info;
}

InstrumentPlayCounts SamplerInstruments::getPlayCounts (DeviceID id) const
{
    // The load held for it as it is (no sync(): a sampler that names another file moved the loads' version, which its view
    // asks getInfo() for first).
    const auto found = loads.find (id);

    if (found == loads.end())
        return {};

    const auto result = findResult (*found->second.load);

    if (result == nullptr || ! succeeded (*result))
        return {};

    return { .notesCutShort = result->counts->late.load(), .recordingsUnreadable = result->counts->failed.load() };
}

void SamplerInstruments::reload (DeviceID id)
{
    sync();
    const auto found = loads.find (id);

    if (found == loads.end())
        return;

    // Read anew, for every sampler and song that names it (the load of its real path superseded: replaceStale()); every
    // sampler plays what it had until the new one arrives (the one before held meanwhile where it is done, however large,
    // which a plan made meanwhile finds: bridged; one still running is let go of, and stops).
    const auto before = found->second.load;
    const auto file = found->second.file;
    getToldInstruments().erase (file.getFullPathName());
    const auto load = startLoad (file, jobs, true);
    rememberLoad (makeFileKey (file), load);
    waiting.push_back (load);

    for (auto& entry : loads)
        if (entry.second.load == before)
            entry.second.load = load;

    std::erase (letGo, before);

    // What a Reload still loading held is held until this one lands instead.
    for (auto& bridge : bridged)
        if (bridge.first == before)
            bridge.first = load;

    if (findResult (*before) != nullptr)
        bridged.emplace_back (load, before);

    trimLetGo();
    pruneWaiting();
}

void SamplerInstruments::ended (const std::shared_ptr<Load>& load)
{
    const auto result = findResult (*load);

    if (result == nullptr)
        return;

    // The files its samplers name it by (a link's another path), each told.
    std::vector<juce::File> files;

    for (const auto& entry : loads)
        if (entry.second.load == load && std::find (files.begin(), files.end(), entry.second.file) == files.end())
            files.push_back (entry.second.file);

    for (const auto& file : files)
    {
        if (arrived != nullptr)
            arrived (file, result->instrument);

        // Told once while Phazite runs, not at every Undo that brings it back.
        if (const auto notice = describeNotice (file, *result))
            if (problem != nullptr && getToldInstruments().insert (file.getFullPathName()).second)
                problem (notice->first, notice->second);
    }
}

//==============================================================================
OwnInstrumentLoads::OwnInstrumentLoads (Song& song)
    : jobs (std::make_unique<BackgroundJobs> ("Phazite instrument loads", 1, juce::Thread::Priority::normal)),
      loads (std::make_unique<SamplerInstruments> (song, *jobs, nullptr, nullptr))
{
}

OwnInstrumentLoads::~OwnInstrumentLoads()
{
    stopTimer();
    loads = nullptr; // its loads let go of, which stop
    jobs = nullptr;  // and waited for: a piece of what each read at most
}

void OwnInstrumentLoads::whenLoaded (std::function<void()> callback)
{
    then = std::move (callback);
    startTimerHz (30);
    timerCallback(); // last: what it calls back may delete this
}

juce::StringArray OwnInstrumentLoads::describeFailed()
{
    return loads->describeFailed();
}

void OwnInstrumentLoads::timerCallback()
{
    loads->poll();

    if (! loads->getLoading().isEmpty())
        return;

    stopTimer();

    if (const auto callback = std::exchange (then, nullptr); callback != nullptr)
        callback(); // last: it may delete this
}

//==============================================================================
FolderNames::FolderNames (const std::vector<juce::String>& names)
{
    for (const auto& name : names)
    {
        exact.insert (name);
        byLowered[name.toLowerCase()].push_back (name);
    }
}

FolderNames::Found FolderNames::find (const juce::String& piece) const
{
    if (exact.contains (piece))
        return { Found::Kind::one, piece };

    const auto found = byLowered.find (piece.toLowerCase());

    if (found == byLowered.end())
        return {};

    if (found->second.size() > 1)
        return { Found::Kind::alike, {} };

    return { Found::Kind::one, found->second.front() };
}

juce::String makeInstrumentKey (const juce::String& realPath, bool namesIgnoreCase)
{
    return namesIgnoreCase ? realPath.toLowerCase() : realPath;
}

SongState nameInstrumentsForCopy (SongState state, const juce::File& fromFolder, const juce::File& toFolder,
                                  const juce::Array<juce::File>& copied)
{
    const auto index = findSoundIndex (std::string_view (devices::Sampler::typeID), schema::samplerInstrument);
    const auto held = state.devices.devices; // walked whole while the state's is set

    for (const auto& entry : held)
    {
        const auto& device = entry.second;

        if (! isSampler (device))
            continue;

        const auto file = readInstrumentPath (getDeviceSound (device, schema::samplerInstrument), fromFolder);

        if (file == juce::File() || ! file.isAChildOf (fromFolder)
            || std::any_of (copied.begin(), copied.end(), [&file] (const juce::File& folder) { return file.isAChildOf (folder); }))
            continue;

        auto named = device;
        named.sounds = named.sounds.set ((std::uint16_t) index, writeInstrumentPath (file, toFolder));
        state.devices.devices = state.devices.devices.set (entry.first, std::move (named));
    }

    return state;
}

std::optional<std::vector<juce::File>> findInstrumentRecordings (const juce::File& instrument, const std::function<bool()>& stopped)
{
    const auto read = sfz::readFile (instrument, {}, stopped);

    if (read.problem != sfz::Problem::none)
        return std::nullopt;

    std::vector<juce::File> recordings;
    SoundFinder finder (instrument);

    // Each from the instrument's folder as the load's rule spells it (where its links lead, its long names), spelt again
    // from the folder as the file given spells it.
    const auto folder = sfz::findPathInTree (instrument, {});
    const auto given = instrument.getParentDirectory();

    for (const auto& sample : read.samples)
    {
        if (stopped != nullptr && stopped())
            return std::nullopt;

        if (const auto found = finder.find (sample).first)
            recordings.push_back (folder.has_value() ? given.getChildFile (found->getRelativePathFrom (*folder)) : *found);
    }

    return recordings;
}

//==============================================================================
void setInstrumentReadHook (std::function<void (const juce::File&)> hook)
{
    const std::unique_lock held (hookLock); // waits for the calls under way
    getHook() = std::move (hook);
}

void setInstrumentShareHook (std::function<void (const juce::File&)> hook)
{
    const std::unique_lock held (hookLock); // waits for the calls under way
    getShareHook() = std::move (hook);
}

std::uint64_t countInstrumentFilesRead() noexcept
{
    return filesRead.load();
}

int countInstrumentLoadsAlive() noexcept
{
    return loadsAlive.load();
}

int countInstrumentLoadJobs() noexcept
{
    return loadJobsLeft.load();
}

void setKeptInstrumentBytes (std::int64_t bytes) noexcept
{
    keptBytes.store (bytes);
}

void setMostInstrumentBytes (std::int64_t bytes) noexcept
{
    mostBytes.store (bytes);
}

void setInstrumentsReadWhole (bool whole) noexcept
{
    readWhole.store (whole);
}

void setRecordingReadHook (std::function<void (const juce::File&)> hook)
{
    std::function<void (const juce::File&)> replaced; // freed once the lock is let go of

    {
        const std::unique_lock held (recordingHookLock);
        replaced = std::exchange (getRecordingHook(), std::move (hook));
    }
}

int countInstrumentFilesOpen()
{
    return getInstrumentFiles()->countOpen();
}

int getMostInstrumentFilesOpen() noexcept
{
    return getInstrumentFiles()->getMostOpen();
}

std::int64_t countInstrumentSamplesRead() noexcept
{
    return getInstrumentFiles()->countSamplesRead();
}
} // namespace phazite
