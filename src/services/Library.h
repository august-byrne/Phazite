// SPDX-License-Identifier: AGPL-3.0-or-later
// What the browser shows (docs/design.md, section 11; roadmap step 1.5): sounds (audio and MIDI files) and SFZ
// instruments in the library that comes with Phazite and in the user's own folders, and devices (instruments and
// effects, built in and plug-ins).
// They are found by place or by search, with tags read from their names, folders and loop data, and with favorites,
// collections and recent items, which Phazite's settings keep.
#pragma once

#include "Settings.h"
#include "model/base/BackgroundJobs.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/DeviceType.h"
#include "model/presets/PresetModel.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace phazite
{
class EngineContext;

//==============================================================================
// What the library's index read of a sound file, besides its name: what its loop data say (model/engine/AudioFiles.h), as
// the file was then (its size, and when it was last changed, in milliseconds).
struct SoundFacts
{
    juce::int64 size = 0, modified = 0;
    AudioFileInfo::LoopData loopData = AudioFileInfo::LoopData::none;
    double loopBeats = 0.0, seconds = 0.0;
    std::optional<SoundKey> key {};
};

// A sound's tags, from the words in its name and in the names of its folders below the root: what it is (Kick, Snare,
// Clap, Hat, Cymbal, Tom, Percussion, Bass, FX, Foley, Vocal, Synth), Loop or One-shot, its tempo ("120 BPM") and its
// key ("F# minor", getSoundKey()). A sound is a loop if its name or folders say so, or if its name has a tempo and it isn't
// an effect. With what its file's loop data say, those make it a loop or a one-shot, and give it a tempo and a key where its
// name doesn't.
juce::StringArray getSoundTags (const juce::File&, const juce::File& root, const SoundFacts* = nullptr);

// A sound's key: from its name (getKeyFromName()), else from the nearest of its folders below the root whose name has a
// key with minor or major ("Loops/F# Minor"), else from its loop data.
std::optional<SoundKey> getSoundKey (const juce::File&, const juce::File& root, const SoundFacts* = nullptr);

// The types the words of a name give, as getSoundTags() finds them: "808 Kick" is a Kick, "Closed Hat" a Hat.
juce::StringArray getSoundTypesIn (const juce::String& name);

//==============================================================================
struct LibraryItem
{
    enum class Kind
    {
        folder,
        sound, // audio
        midi,
        instrument,
        effect,
        preset,        // a device's, a container's or a track's (model/presets/PresetModel.h)
        instrumentFile // an SFZ instrument's file (model/devices/SamplerInstrumentModel.h), which a Sampler plays
    };

    Kind kind = Kind::sound;
    juce::String name {};                // a file's name without its extension, or a device's name
    juce::File file {};                  // folders, sounds, MIDI files, presets and SFZ instruments
    std::optional<DeviceType> device {}; // instruments and effects
    std::optional<PresetInfo> preset {}; // presets
    juce::StringArray tags {};
    std::optional<SoundKey> key {};      // a sound's or a MIDI file's, as its tags name it
    juce::int64 size = -1, modified = 0; // a file's, as the index or a listing read it: what tells a file changed in place

    bool isFile() const noexcept
    {
        return kind == Kind::folder || kind == Kind::sound || kind == Kind::midi || kind == Kind::preset || kind == Kind::instrumentFile;
    }

    // What favorites, collections and recent items keep: a file's full path, or a device's identifier.
    juce::String getKey() const;
};

//==============================================================================
// What search looks through for an item, made once, as the index is built, rather than at each key typed (known bug 128):
// in lowercase, its name, the words of its name (each after a space, for a word of the name that starts with the query's
// first), its name with its tags, and the names of its folders below the library's root, which it is in.
struct SearchKey
{
    std::string name, words, text, folders;
};

SearchKey makeSearchKey (const LibraryItem&, const juce::File& root);

// The order a folder's rows go in: by name as people read them (Library::listFolder()), then by full path, so that two
// whose names compare the same ("Kick.wav" and "Kick.flac", "kick" and "Kick") always come in the same order.
bool isListedBefore (const LibraryItem&, const LibraryItem&);

// A text's hash, for the index's maps by path.
struct TextHash
{
    size_t operator() (const juce::String& text) const noexcept { return text.hash(); }
};

// The index, as it was built last: the sounds, MIDI files and presets found, the folders they are in, and each one's search
// key, in the same order. Shared, never changed: the next one is another. full: the walk stopped at Library::maxIndexed files.
struct LibraryIndex
{
    std::vector<LibraryItem> files, folders;
    std::vector<SearchKey> fileKeys, folderKeys;
    std::map<juce::String, int> soundTags; // how many of the sounds and MIDI files have each tag ("Kick": 412)
    bool full = false;

    // The roots it walked to the end (none once it stopped at Library::maxIndexed), and each folder's own folders and files
    // there, by their places in folders and files, each by name, as Library::listFolder() lists them: what a folder of
    // theirs holds, found without the disk (listChildren(): none for a folder outside them).
    juce::Array<juce::File> wholeRoots;
    juce::Array<juce::File> walkedRoots; // the roots there as it walked (whole or not): a folder in none wasn't there then
    juce::Array<juce::File> rootsGiven;  // the library's roots as the walk began, there or not (Library::getRoots())
    bool kept = false; // read from the index kept from the last run (or patched from one): its items made by another build
    struct Children
    {
        std::vector<size_t> folders, files;
    };
    std::unordered_map<juce::String, Children, TextHash> children;
    std::set<juce::String> loops; // folders the walk met inside themselves (a link to a folder it was in): nothing under them

    // When each folder was listed for it, by the walk or a patch, among every listing of the library's (Library::Read): a
    // listing that came before that tells nothing new of it. For a folder none listed, its nearest listed folder's.
    std::map<juce::String, std::int64_t> listedAt;
    std::int64_t getListedAt (const juce::File& folder) const;
    std::optional<std::vector<LibraryItem>> listChildren (const juce::File& folder) const;
    bool holdsWhole (const juce::File& folder) const; // within a whole root, and not within a loop
    void makeChildren();                              // once every file and folder is in, each once (roots may overlap)

    // A file or a folder by its full path, without the disk: none for one the index hasn't.
    std::optional<LibraryItem> find (const juce::String& path) const;
    std::unordered_map<juce::String, std::pair<bool, size_t>, TextHash>
        byPath; // makeChildren()'s: a folder (true) or a file, and its place

    // The same index with a folder's own files and folders as a listing read them now: those it held there and are gone,
    // with everything within those folders, taken away; the others put in or brought up to date, each with its search key
    // and its tags counted again. More than Library::maxIndexed, it holds no root whole any more. Whether a folder in the
    // listing is new (what it holds unknown: a walk is wanted).
    std::shared_ptr<const LibraryIndex> withListing (const juce::File& folder, const std::vector<LibraryItem>& listed,
                                                     const juce::File& root, bool& hasNewFolders) const;

    // A file Phazite wrote or took away, known by its path: its item as it is now (none: it isn't there), and the root it is
    // in, which the library walks.
    struct FileChange
    {
        juce::File file, root;
        std::optional<LibraryItem> item;
    };

    // The same index with each file as a change has it: its entry replaced in its place, added in its folder's order among
    // the files there (with the folders between the root and it that the index hasn't), or taken away; with its search key
    // and its tags counted again. The roots walked stay as they were: a file put in doesn't make its root count as walked.
    // None where the index has every file so already (the same size and time of change, or none to take away). More than
    // Library::maxIndexed, it holds no root whole any more.
    std::shared_ptr<const LibraryIndex> withFiles (const std::vector<FileChange>&) const;

    void addFile (LibraryItem, const juce::File& root);
    void addFolder (LibraryItem, const juce::File& root);
    void addFileWithKey (LibraryItem, SearchKey); // its search key made already
    void addFolderWithKey (LibraryItem, SearchKey);
    void countTags (const LibraryItem&);   // a file's, into soundTags, as addFile() does
    void uncountTags (const LibraryItem&); // the same taken away
};

// A folder as the library's walk meets it, by the pair the file system knows it by, which tells a folder that leads back
// into one the walk is in (a loop, through a link or a mount) from one that leads elsewhere: the volume it is on (on
// Windows the serial number of the volume its path leads to, on other systems the device stat() gives, links followed;
// none where that can't be told), what the file system knows it by on that volume (juce::File::getFileIdentifier(): a file
// index on Windows, an inode elsewhere, links followed; 0 where it gives none); and its path with the links the walk met
// on the way to it followed as far as their targets say.
struct WalkedFolder
{
    std::optional<juce::uint64> volume {};
    juce::uint64 id = 0;
    juce::File path {};
};

// Whether a folder the walk meets is one of the folders it is inside: one at the same path, or one of the same identifier on
// the same volume. An identifier is unique on its volume alone (every NTFS volume's root has the same index), so where both
// volumes are known they must match too; where either can't be told, the same identifier counts, as a folder linked in
// skipped is better than a walk without end.
bool leadsBackInside (const WalkedFolder& folder, const std::vector<WalkedFolder>& inside);

// What a search found: the best, as many as it was asked for, and how many match in all; stopped, if it was cancelled
// before it was done (and found nothing).
struct SearchResults
{
    std::vector<LibraryItem> items;
    int total = 0;
    bool stopped = false;
};

//==============================================================================
class Library : private juce::AsyncUpdater
{
public:
    // The user's folders, favorites, collections and recent items are kept in the settings. The factory library is Phazite
    // Sounds' folder (SoundPack::getFolder()), whether it is installed yet or not; tests give none. The user's presets go in
    // the presets folder, in a folder for each device ("EQ"), containers and tracks; tests give one of their own, or none.
    // Phazite's own presets are in the factory presets' folder, a folder for each device with one for each kind of sound
    // in it ("Synth/Bass"), which nothing writes to. What the index reads of the sounds' files is kept in the facts file
    // from one start to the next, so that it reads only what is new or changed, and the index itself beside it (KeptIndex),
    // so that search finds what it held before the walk ends (neither in tests that give no facts file: all of it read
    // each time). The first walk starts here. Tests: beforeWalkListing, as setBeforeWalkListing() sets it, from the first
    // walk on.
    Library (EngineContext&, Settings&, juce::File factorySounds = {}, juce::File presets = {}, juce::File factoryPresets = {},
             juce::File factsFile = {}, std::function<void (const juce::File&)> beforeWalkListing = nullptr,
             juce::Array<juce::File> packs = {});

    // Waits for its walks under way and its listings' reads to end, which each does at its next step, so that none runs on as
    // the program ends; but not for one that is stuck (inside the system's call on a drive that doesn't answer), which is
    // left to end by itself.
    ~Library() override;

    // Documents/Phazite/Presets.
    static juce::File getDefaultPresetsFolder();
    juce::File getPresetsFolder() const { return presetsFolder; }

    // The presets that come with Phazite, next to the app ("presets", which the build copies there from
    // resources/presets).
    static juce::File getDefaultFactoryPresetsFolder();
    juce::File getFactoryPresetsFolder() const { return factoryPresetsFolder; }

    // A preset Phazite has written (a new one, or one saved over another), put into the index by its path without a walk:
    // its header read and its entry added or replaced (taken away, if it isn't there as its path spells it: one renamed in
    // its case alone, where names ignore case), on a thread of its own, then onIndexChanged told; isIndexing() meanwhile.
    // Nothing for a file outside the library's folders, which no walk finds either. A walk under way as it is saved takes it
    // in too, where it listed the preset's folder before the save. Message thread.
    void notePresetSaved (const juce::File&);

    // The devices that can be added changed (a plug-in scan found others, or lost some): onIndexChanged is told, so that what
    // lists them (search, the browser's devices and the presets of no device) lists them again. Nothing is read again.
    void noteDevicesChanged() { triggerAsyncUpdate(); }

    // The presets' folders as the browser shows them, one in the other (BrowserModel.h): the folder of a name ("EQ",
    // "Containers", "Tracks", or a path in them, "Synth/Bass") in the user's presets and in Phazite's, the user's first,
    // each whose presets' folder is given; none for no name. In each, each folder of the path is the one there whose name
    // matches without regard to case (as the index has it: a user's "synth" is the Synth's), else as named. And for a
    // folder within either presets' folder (by its path, whatever root the index has it in), the same folder in both; for
    // any other, the folder alone. No disk.
    juce::Array<juce::File> getPresetFolders (const juce::String& folderName) const;
    juce::Array<juce::File> getPresetFoldersWith (const juce::File& folder) const;

    // Whether a folder's rows come from the index (listing, counting): held whole by it (LibraryIndex::holdsWhole()), and
    // the library listing from the index (setListsFromIndex()). No disk.
    bool isListedFromIndex (const LibraryIndex&, const juce::File& folder) const;

    // The folders the browser shows besides the factory library, in the order added.
    juce::Array<juce::File> getUserFolders() const;
    void addUserFolder (const juce::File&);
    void removeUserFolder (const juce::File&);

    // What a folder holds: its folders, then its sounds, MIDI files and presets, each by name. Read from the disk, on the
    // calling thread.
    std::vector<LibraryItem> listFolder (const juce::File&) const;

    // The same as the browser opens a folder, without the message thread touching the disk, and showing what the folder holds
    // now. Where the index holds the folder whole (a folder of a root it walked to the end), listed gets the index's rows at
    // once, before this returns; and the folder is read from the disk all the same, on a thread of the listings' own (not
    // the search's, which a drive that doesn't answer would hold up too): where that differs from the index (a file added,
    // removed, renamed or changed in place from outside Phazite), listed gets it again, on the message thread, and the
    // index is patched for that folder by its own rules (LibraryIndex::withListing()), so that search and the filters find
    // what is there; where it doesn't, nothing more comes. Elsewhere listed gets the disk's rows alone, once read, or none
    // for a folder that isn't there. The rows come from what is known of the files (the index, the loop data read before,
    // their names, and a preset's header, which is read for its rows: a file that isn't a preset Phazite reads is left out);
    // where the index is patched, the new sounds' headers are read after the rows are given, and listed gets the rows again
    // if what they read changes them (a loop, its tempo, its key). Nothing comes once what this returns has gone (or was
    // cancelled). A read that began before a file in its folder was told of (notePresetSaved(): a preset saved, renamed or
    // deleted) gives nothing: what it read may be from before the change, and its rows would show the folder as it was after
    // the index has the change, which nothing would put right; the folder is read again for those waiting, each given what
    // that read finds, whatever it is. One number in one order, under the listings' lock, tells which came first: the
    // read's, taken as a listing thread starts it, and the file's, taken as it is told of.
    //
    // The reads in flight are kept by folder: a listing of a folder already being read (or waiting to be) joins that read.
    // And a root (Phazite Sounds, a user's folder, a presets folder) has one read in flight at a time, the others of it
    // waiting for it until it has been inside the system for a few seconds (stuckMilliseconds: a link within the root to a
    // drive asleep), when the next goes on beside it: a drive that doesn't answer (a sleeping network drive) holds one of the
    // listings' threads, and no more, until it returns; the index's rows stay meanwhile; other roots' folders go on, on a
    // spare thread while every thread is held so (no more spare ones than roots, and one). A listing whose read has been
    // inside the system, or waited to start, for those few seconds says so (FolderListing::isLate()). As the library goes, what waits is
    // dropped, a read is waited for until it is stuck in the system, and one stuck is left behind: once its call returns it takes
    // the step that call was for and stops (known bug 284).
    // Message thread.
    using Listed = std::function<void (std::optional<std::vector<LibraryItem>>)>;

    class FolderListing
    {
    public:
        ~FolderListing() { cancel(); }
        void cancel();
        bool isLate() const;    // its read inside the system, or waiting to start, for a few seconds: the drive isn't answering
        bool isPartial() const; // several folders' (startListing() of several): what it gave last lacks a late folder's rows

        struct State;
        explicit FolderListing (std::shared_ptr<State> s)
            : state (std::move (s))
        {
        }

    private:
        friend class Library;
        std::shared_ptr<State> state;
        std::vector<std::unique_ptr<FolderListing>> parts; // a listing of several folders as one: each folder's own
        JUCE_DECLARE_NON_COPYABLE (FolderListing)
    };

    std::unique_ptr<FolderListing> startListing (const juce::File& folder, Listed) const;

    // A folder open already looked at again: read from the disk on a listing thread alone (nothing from the index here),
    // compared on that thread with what the index holds of it; listed gets it, and the index is patched, only where it
    // differs (where the index doesn't hold the folder whole, listed gets every read). Joins a read in flight, as above.
    std::unique_ptr<FolderListing> checkListing (const juce::File& folder, Listed) const;

    // The same for several folders as one (the presets' folders, getPresetFolders()): each listed as above, and listed gets
    // what they hold together (mergeListings()) once each has given its rows, then again each time one gives others; a
    // folder that isn't there and one the index has with nothing in it are the same, so that one doesn't give its rows again.
    // At once where the index knows every one: holds it whole, or holds its presets' folder as not there at its walk. Opened,
    // once a folder not in yet is late (a drive that doesn't answer), listed gets what the others gave meanwhile, and
    // isPartial() says so, then all of it once that folder's rows come. Looked at again, those the index knows count as it
    // has them until their reads differ, and listed gets nothing while none differs.
    // Several folders are one (the same folder in the user's presets and in Phazite's: merged), or each its own, side by side
    // (Other Presets: the user's presets' folder and the plug-ins' folder in it, whose rows may share a name: joined).
    enum class Together
    {
        merged,
        joined
    };

    std::unique_ptr<FolderListing> startListing (const juce::Array<juce::File>& folders, Listed, Together = Together::merged) const;
    std::unique_ptr<FolderListing> checkListing (const juce::Array<juce::File>& folders, Listed, Together = Together::merged) const;

    // What several folders hold, as one, in listFolder()'s order: their folders, one of each name (the first folder's), then
    // their files by name, those of one name in the folders' order; none while none of them is there. Joined, the same with
    // every folder of each kept, those of one name in the folders' order. And the same read from the disk on the calling
    // thread.
    static std::optional<std::vector<LibraryItem>> mergeListings (const std::vector<std::optional<std::vector<LibraryItem>>>&,
                                                                  Together = Together::merged);
    std::optional<std::vector<LibraryItem>> listFolders (const juce::Array<juce::File>&, Together = Together::merged) const;

    // The same as far as the index knows it, without the disk: where it holds each folder whole (isListedFromIndex(), which
    // a preset Phazite saves keeps up to date: notePresetSaved()), what they hold as one (the inner none: none of them is
    // there); else nothing. Message thread.
    std::optional<std::optional<std::vector<LibraryItem>>> knowFolders (const juce::Array<juce::File>&, Together = Together::merged) const;

    // Whether a folder is being read for a listing, or waits to be (tests). Message thread.
    bool isReadingFolders() const;

    // How many times the library asked the disk about a file or a folder (whether it is there, is a folder, its listing, a
    // preset's header) on the message thread, since the program started (the speed gates). Any thread. And for what else
    // asks it there for the browser (BrowserModel: whether Phazite Sounds are installed).
    static juce::int64 getFileQueriesOnMessageThread() noexcept { return fileQueriesOnMessageThread.load(); }
    static void noteFileQuery() noexcept;

    // Tests: what a listing's thread does before it reads the disk (held until let go, as a drive that is slow to wake), and
    // whether the folders the index holds whole are listed from it (as Phazite does) or read from the disk as the others are.
    void setBeforeListing (std::function<void (const juce::File&)> before) const;
    void setListsFromIndex (bool fromIndex) const;

    // Tests: what a patch's thread, or the index's walk, does before it reads a new file's header, and what the walk does
    // before it lists a folder, as the read of the index kept from the last start does before it reads its file (both held
    // until let go); what a listing's thread does before it reads the record of the pack its folder is in, after its listing
    // (held, as a pack's folder on a drive that is slow to wake); and how many headers the listings read, since the program
    // started (the gates).
    void setBeforeHeader (std::function<void (const juce::File&)> before) const;
    void setBeforePackRecord (std::function<void (const juce::File&)> before) const;
    void setBeforeWalkListing (std::function<void (const juce::File&)> before) const;
    static juce::int64 getHeadersReadByListings() noexcept { return headersReadByListings.load(); }

    // The devices that can be added: instruments or effects.
    std::vector<LibraryItem> listDevices (LibraryItem::Kind) const;

    // Sounds, presets and folders (in the factory library, the user's folders and presets, and their folders below) and
    // devices that have every word of the query, in any order, in their names, their tags or the names of the folders
    // they are in, best first: names that start with the query, then names with a word that starts with its first word,
    // then names and tags that hold every word, then those that hold some only in their folders' names; then shorter names
    // first, then by name, as Ableton Live's browser and FL Studio's rank them; and the folders after everything else, as a
    // way to what they hold. Only those that accepts takes, when it is
    // given, are counted. At once, on the calling thread: the browser's search runs in the background (startSearch()).
    using Accepts = std::function<bool (const LibraryItem&)>;
    std::vector<LibraryItem> search (const juce::String& query, int maximum = 200, const Accepts& accepts = nullptr) const;

    // The same through an index and devices given, with how many match in all; stopped (with nothing) once shouldStop says
    // so, which it asks between thousands of items. Any thread.
    static SearchResults searchIndex (const LibraryIndex&, const std::vector<LibraryItem>& devices, const juce::String& query, int maximum,
                                      const Accepts& accepts, const std::function<bool()>& shouldStop = nullptr);

    // The browser's search, as the user types (known bug 128): through the index as it is now, on a thread of its own, so
    // that a key typed never waits for it. Each search started cancels the one before, so that only the newest text's
    // results arrive, in found, on the message thread; cancelSearch() cancels it with none. Message thread.
    void startSearch (const juce::String& query, int maximum, Accepts accepts, std::function<void (SearchResults)> found) const;
    void cancelSearch() const;

    // Tests: what a search's thread does before it looks, and before a count (held until let go, so that its results come
    // later).
    void setBeforeSearch (std::function<void()> before) const { beforeSearch = std::move (before); }

    // How many items the searches looked through on the message thread, since the program started: none for the browser's
    // search as the user types (the performance gates check that). Any thread.
    static juce::int64 getItemsSearchedOnMessageThread() noexcept { return searchedOnMessageThread.load(); }

    // Each sound, MIDI file and preset of an index that search would find for the query, or every one for an empty query
    // (none for text without words, as search finds none), in the index's order: for counting what search finds (the browser's filters' counts). False, having stopped,
    // once shouldStop says so, which it asks between thousands of items. Any thread; on the message thread, what it looks
    // through counts with the searches' there (getItemsSearchedOnMessageThread()).
    static bool forEachFileMatch (const LibraryIndex&, const juce::String& query, const std::function<void (const LibraryItem&)>& matched,
                                  const std::function<bool()>& shouldStop = nullptr);

    // Work that goes through the index for the browser (the filters' counts, the places a filter leaves), run on the
    // search's thread as the browser's search is: given the index as it is now, and what says that it is to stop, it returns
    // whether it finished. Each lane's start() cancels what it started before (another lane's work, and a search, go on), so
    // that only its newest's done is called, on the message thread, once that work finished; cancel() cancels it with none,
    // as the lane's going does. Message thread; the library outlives its lanes.
    using Work = std::function<bool (const LibraryIndex&, const std::function<bool()>& shouldStop)>;

    class IndexWork
    {
    public:
        explicit IndexWork (const Library&);
        ~IndexWork();

        void start (Work, std::function<void()> done);
        void cancel();
        bool isPending() const;

    private:
        struct State;
        const Library& library;
        std::shared_ptr<State> state;

        JUCE_DECLARE_NON_COPYABLE (IndexWork)
    };

    // The instruments and the effects, as listDevices() gives them.
    std::vector<LibraryItem> getAllDevices() const;

    // Instruments and effects whose names, makers or kinds have every word of the query, best first; for an empty
    // query, all of them: instruments, then effects, each with the built-in ones first. The plug-in picker shows them.
    // A query finds Phazite's own by other words for them too ("echo"), and what they do under a name of its own ("Flanger"),
    // whose item is its device, which then starts as that (model/mixer/DeviceParts.h; DeviceType::start).
    std::vector<LibraryItem> searchDevices (const juce::String& query) const;

    // Search finds the sounds in an index of the factory library, the user's folders and the presets, which a background
    // thread builds when the library is made and when the folders change: first from the files' names, then again with
    // what their loop data say, read from the WAV and AIFF files it hasn't read before. onIndexChanged is called on the
    // message thread each time it has been built.
    // A walk that was under way as the folders changed again, or as the library went, isn't waited for: it stops at its next
    // look between a folder's entries (it may be inside the system's call on a drive that doesn't answer, for tens of
    // seconds), and what it found changes nothing. Indexing: a walk under way or wanted, or a preset told of not in yet.
    bool isIndexing() const;
    std::function<void()> onIndexChanged;

    // Whether the index holds sounds whose loop data are still to be read: the walk has published them by their names and
    // reads their headers after (those of the folders the browser lists first, the newest first, then the rest in the order
    // the browser shows them), handing what it read to the library now and then and keeping it in the facts file, and
    // publishing the index once those folders' rows say something else and at its end. Meanwhile search and
    // the folders' rows find every sound, and the Loop, Tempo and Key filters may find more once it is done. Any thread.
    bool isReadingHeaders() const { return walks->readingHeaders.load(); }

    // How many walks are under way: the current one and those left to end by themselves, of every library, and the kept
    // index's reads beside them, each until it has let go of all it holds (tests). Any thread.
    static int getWalksUnderWay() noexcept { return walksUnderWay.load(); }

    // How many walks (and kept index's reads) a library's going waits for now to end: those of its own still under way
    // that aren't stuck (tests). Any thread.
    static int getWalksWaitedFor() noexcept { return walksWaitedFor.load(); }

    // How many of its listings' reads a library's going waits for now to end: those taken by a thread that aren't stuck
    // (tests). Any thread.
    static int getListingReadsWaitedFor() noexcept { return listingReadsWaitedFor.load(); }

    // The folders' listings that libraries gone left behind with a read still running (one inside the system's call, or
    // ending as the library went): those whose reads have ended go now, their threads waited for; how many still run.
    // The app leaves them, as a read may never return; the tests' end waits for none to run (tests/TestMain.cpp), as a
    // thread still there as the program's static objects go trips JUCE's leak detector. Message thread.
    static int endListingsLeftBehind();

    // The index as it was built last: shared, never changed (the next one is another); and its files alone.
    std::shared_ptr<const LibraryIndex> getWholeIndex() const;
    std::shared_ptr<const std::vector<LibraryItem>> getIndex() const;

    // Indexes the sounds again, as after Phazite Sounds has been installed.
    void refresh() { reindex(); }

    // Whether the index stopped at maxIndexed sounds, so that search misses some.
    bool isIndexFull() const;

    //==============================================================================
    // The index kept from one start to the next, in "Library index.bin" beside the facts file (none in tests that give no
    // facts file): written whole or not at all (WholeFile.h) once a walk has ended without leaving a root out and its
    // index differs from the one kept, and after a preset is put in (notePresetSaved()) once no other waits, while no walk
    // is under way or wanted (whose end writes it) and the index's last walk left no root out; never on the message thread. A
    // start reads it on a thread of its own beside the first walk, which doesn't wait for it, and search finds what it
    // holds as soon as it is in, unless the walk was first; the walk lists every folder as before and makes every item by
    // this build's rules (it takes none of the kept one's, which another build made), and what it finds takes its place.
    // A file that doesn't read, or that was kept for other roots than the library's now, is none: the start is as if there
    // were none.
    //
    // It holds each file in its finished form, so that reading it is a parse, not a making of items. In this order: the
    // roots the library had (each a text); whether the walk stopped at maxIndexed; the roots walked and those walked whole
    // (by their places among the roots); the folders met inside themselves, each by the root walked it is in and its path
    // below it ("Drums/Kicks"); the texts that tags and presets' devices are (each once); the folders the files are in, each
    // by its root and path, and whether search finds it (one of the index's folders); then the files, in the index's order
    // (search ranks those it finds alike by it, the same before and after the walk where nothing changed): its folder (the
    // roots walked first, then those folders, by their places), its name, its size and time of change, its kind (a sound, a
    // MIDI file or a preset), what a preset's header says, its tags and its key, and the words of its name as search has
    // them; then a 64-bit FNV-1a of every byte before it. Numbers little-endian; a count or a place of 32 bits, a text its
    // length in 32 bits and its UTF-8. An item with a text longer than the reader takes is left out (the walk has it).
    struct KeptIndex
    {
        juce::MemoryBlock bytes;
        std::uint64_t checksum = 0;
    };

    static KeptIndex writeKeptIndex (const LibraryIndex&);

    // The index a kept one holds (LibraryIndex::kept), or none: what it holds is trusted in nothing. Every count is held to
    // the bytes left (and to twice maxIndexed), every text to 32 KiB of UTF-8, every root to those given, each path to one below
    // its root and each name to one within its folder (no step out of either), every place of a folder or a text to those
    // there, a key to the twelve roots and three modes; a file Phazite wouldn't index (not a sound, a MIDI file or a preset
    // with its header, or of a kind its name doesn't have) and bytes past the checksum make it none, as does a checksum that
    // differs. Any thread; no disk.
    static std::shared_ptr<LibraryIndex> readKeptIndex (const void* data, size_t numBytes, const juce::Array<juce::File>& roots,
                                                        const juce::StringArray& audioExtensions);

    // Where the walks and the kept index's reads spent their time since the last reset, in milliseconds, every library's
    // together (the benchmarks): listing the folders; making the items (their tags, search keys and paths, with the presets'
    // headers read where the index hasn't them); reading the sounds' loop data where the facts haven't them (and making
    // those items again); making each index from its items and putting it in place; reading the kept index's file and
    // making its index. Counted once a step, not once a file. Any thread.
    struct TimeSpent
    {
        double listing = 0.0, items = 0.0, headers = 0.0, publishing = 0.0, kept = 0.0;
    };

    static TimeSpent getTimeSpent();
    static void resetTimeSpent();

    static juce::StringArray getSoundTypes(); // the types getSoundTags() gives, then "Loop"

    // A type's name as the browser shows it ("Kick"), from the strings table: a type is a tag, which search matches, the
    // filters compare and the kept index saves, so it is never a shown text itself. A tag that names no type, as it is.
    static juce::String describeSoundType (const juce::String& type);

    // The tag of a loop, which the browser finds loops by (BrowserModel.h: isLoop()).
    static constexpr const char* loopTag = "Loop"; // not user text: a tag, which the kept index saves (describeSoundType())

    //==============================================================================
    // Favorites and collections (docs/design.md, section 11): sets of sounds, presets, folders and devices, kept by file: a
    // file renamed or moved stays in them, found again by its size and what its start holds, on the index's thread as the
    // index is built, once for each index. A listing that meets a member that went since and that the index didn't look for
    // builds the index again, which tells onIndexChanged once it has found it. Favorites are the set of the star.
    bool isFavorite (const LibraryItem&) const;
    void setFavorite (const LibraryItem&, bool);
    std::vector<LibraryItem> getFavorites() const; // those still there

    // The collections, by name, in the order made. A new one's name is made unique ("Kicks 2"); renaming one to a name
    // that is empty or taken does nothing.
    juce::StringArray getCollections() const;
    juce::String addCollection (const juce::String& name); // its name, or nothing for an empty one
    bool renameCollection (const juce::String& name, const juce::String& newName);
    void removeCollection (const juce::String& name);
    bool isInCollection (const LibraryItem&, const juce::String& collection) const;
    void setInCollection (const LibraryItem&, const juce::String& collection, bool);
    std::vector<LibraryItem> getCollection (const juce::String& name) const; // those still there, in the order added

    // A file Phazite renamed or moved itself (a preset of the user's, model/presets/PresetModel.h: renameUserPreset()): its
    // place in favorites and in the collections given the file where it is now, by its key and what its start holds now (a
    // preset's text names its folder of sounds, which a rename changes), so that it stays in them at once, as it would once
    // the index found it again by its start, had that not changed. Message thread.
    void noteFileMoved (const juce::File& from, const juce::File& to);

    // Items put into the song, newest first.
    void noteUsed (const LibraryItem&);
    std::vector<LibraryItem> getRecent() const; // those still there

    // The item a key names, if it is still there.
    std::optional<LibraryItem> findItem (const juce::String& key) const;

    // A folder, sound, MIDI file or preset, with what the index read of a sound's file.
    LibraryItem makeFileItem (const juce::File&, const juce::File& root) const;

    juce::File getFactorySounds() const { return factorySounds; } // the library that comes with Phazite

    // The other sound packs' folders (services/SoundPack.h: Phazite Grand Piano's and the catalogue's), each a root of the
    // library's, there or not, as Phazite Sounds' is; the browser shows each that is there as a folder under Sounds, named
    // after it. A pack added later (the catalogue's list grows) is taken in by setPacks(), which walks the roots again. What
    // Phazite's record of an installed pack (SoundPack::Record, never a file the pack holds) says are its instruments' own
    // is left out, whichever of the library's folders reaches it (a user's folder that holds the packs' folder too): the
    // folders of their recordings, which aren't sounds to pick one by one, are never listed, nor indexed, nor found; the SFZ
    // files it holds that its programs aren't (another program's parts, a mapping that doesn't play right) are neither
    // indexed nor found (not under Instruments, nor by search), but the pack's folder lists them, as files. A pack is known
    // by its folder's path alone (isPackFolder()): one of these, or another folder beside them in the packs' folder, as a
    // pack installed while the catalogue's list named it is once the list no longer does. Any thread.
    juce::Array<juce::File> getPacks() const;
    void setPacks (juce::Array<juce::File>); // message thread

    // What a pack's record says the browser leaves out of it, as paths in its folder.
    struct PackContents
    {
        juce::File folder {};
        juce::Array<juce::File> instrumentFolders {}, programs {};

        bool hidesFolder (const juce::File&) const; // an instrument's folder, or one inside it
        // An SFZ file that isn't one of its programs, which the index leaves out; none where the record names no program
        // (Phazite Sounds', a folder of sounds).
        bool hidesInstrument (const juce::File&) const;
    };

    // Whether the folder is a pack's own, by its path: one of these packs, or another folder beside them in the packs'
    // folder (whose record, if Phazite wrote one, readPackContents() reads). Asks no disk.
    static bool isPackFolder (const juce::File& folder, const juce::Array<juce::File>& packFolders);

    // Whether the file or folder is the packs' work folder beside these packs' folder (SoundPack::getWorkFolderOf()), or in
    // it: what an install unpacks, and a version an update kept, which the library never lists, walks or finds, whichever of
    // its folders reaches it. Asks no disk.
    static bool isPacksWork (const juce::File&, const juce::Array<juce::File>& packFolders);

    // A pack's folder's contents as its record says; none for a folder without one Phazite reads. The record is read again
    // only once its size or time changed. Asks the disk; any thread.
    static std::optional<PackContents> readPackContents (const juce::File& packFolder);

    // The contents of the pack that holds the file or folder, or is it (isPackFolder(): among these folders or beside them);
    // none where none does. Asks the disk for that pack's record alone.
    static std::optional<PackContents> findPackHolding (const juce::File&, const juce::Array<juce::File>& packFolders);

    static constexpr int maxRecent = 50;
    static constexpr int maxIndexed = 200000; // sounds; a larger library is searched as far as this

private:
    struct Indexer;

    // A member of a set (favorites or a collection): its key (a file's full path, where it was found last, or a device's
    // identifier) and, for a sound or a preset, its size and the SHA-256 of its first 64 KiB, by which it is found again
    // where it moved.
    struct Member
    {
        juce::String key;
        juce::int64 size = -1;
        juce::String start {};
    };

    struct Collection
    {
        juce::String name;
        std::vector<Member> members {};
    };

    EngineContext& engine;
    Settings& settings;
    const juce::File factorySounds, presetsFolder, factoryPresetsFolder, factsFile, keptFile;
    mutable std::mutex packsLock; // guards packs, which setPacks() changes and the walks and listings copy
    juce::Array<juce::File> packs;
    juce::StringArray audioExtensions; // of the formats the engine reads, as ".wav"

    // What the index's walks (Indexer) share with the library, which a walk left behind keeps: the library while it is there,
    // the number of the current walk (one whose number isn't it stops at its next look, and changes nothing from then on),
    // whether that one is under way, and a lock that one walk at a time writes the facts file under. A walk reaches the
    // library only under the lock, and only while it is the current one; reindex() and the library's going change the number
    // under it, so that no walk before changes anything once they have returned.
    //
    // One walk at a time is live; the walks under way are listed (under), each with its number, the root it is in, and when
    // it last took a step (devices::Clock: a walk whose last step is stuckMilliseconds past is inside the system's call on a
    // drive that doesn't answer). A walk wanted while the live one is under way waits for it (wanted: the newest, once,
    // however often it is asked for), and starts once it ends or once it is known stuck: then the stuck one is left behind,
    // and every walk after it leaves out the root it is stuck in (skipped), until it ends, which wants a walk again (again),
    // that root taken in once more. So no more walks are stuck than there are roots that don't answer, and the roots that
    // do are walked again within those few seconds of each change. Guarded by the lock, but for the atomics, the roots it
    // leaves out (set as it starts) and the folders it has listed so far, by path, which the listings' lock guards (it lists
    // each under that lock, among the listings: Listings::sequence), so that a listing can ask whether the walk is still to
    // come to its folder (isWalkComingTo()).
    struct WalkState
    {
        int number = 0;
        std::atomic<double> lastStep { 0.0 };
        juce::File root;
        bool leftBehind = false;
        std::set<juce::File> skip;
        std::set<juce::String> listed;
    };

    //
    // The kept index is read beside the first walk, on a thread of its own, and taken while no index is in yet (indexIn: one
    // kept or walked) and that walk is the current one, under the lock; it is written under the facts file's lock, by a walk
    // as it ends or after a preset was put in, unless what is written would be what it holds already (keptChecksum, guarded
    // by that lock too).
    //
    // The threads still running (each walk's, and the kept index's read beside the first) are listed too (threads), each by
    // when it last took a step (a walk's is its WalkState's lastStep), from before it starts until it has let go of all it
    // holds (endThread(), which tells the library's going: threadGone). The library's going waits for each that isn't stuck
    // (~Library()).
    struct Walks
    {
        std::mutex lock;
        Library* library = nullptr;
        std::atomic<int> current { 0 };
        std::atomic<bool> running { false };        // a walk under way or wanted, for isIndexing()
        std::atomic<bool> readingHeaders { false }; // for isReadingHeaders()
        bool wanted = false, again = false, skipped = false, indexIn = false;
        bool leftOut = false; // the walk whose index is in left a root out (one a walk left behind is stuck in)
        std::vector<std::shared_ptr<WalkState>> under;
        std::vector<std::shared_ptr<std::atomic<double>>> threads;
        std::condition_variable threadGone;
        std::mutex factsFileLock;
        std::uint64_t keptChecksum = 0;

        // A thread taken off those running, as it ends (by its step's mark, which goes with it), and the library's going
        // told. Any thread, without the lock.
        void endThread (const std::atomic<double>* lastStep);
    };

    // The index as it is now written into the kept index's file, under the facts file's lock, unless the file holds it
    // already or the library has gone; a write that shouldStop says should stop leaves the file as it was. Any thread but
    // the message thread.
    static void keepIndex (Walks&, const juce::File& keptFile, const std::function<bool()>& shouldStop);

    const std::shared_ptr<Walks> walks = std::make_shared<Walks>();
    static inline std::atomic<int> walksUnderWay { 0 }, walksWaitedFor { 0 }, listingReadsWaitedFor { 0 };
    static constexpr int walkCheckMilliseconds = 1000;

    std::shared_ptr<WalkState> findLiveWalk() const; // under walks->lock
    void startWalk();

    // Whether the walk under way is still to come to a folder of a root: it is the current one, the root isn't one it leaves
    // out, and it hasn't listed the folder yet (as a start's first walk, with the kept index in, hasn't listed most). Then
    // what that folder holds is the walk's to find, and a listing of it that meets a folder the index hasn't wants no walk of
    // its own. Takes the walks' lock, then the listings' (never both at once). Any thread but the walk's.
    bool isWalkComingTo (const juce::File& folder, const juce::File& root) const;
    void startWantedWalk(); // if one is wanted and the live one has ended, or is known stuck
    void walkEnded();       // the walk a stuck one's end wants (again), else the one wanted, as startWantedWalk()

    // What hears, on the message thread, that a walk ended (Indexer::end()); and what looks once a second, while a walk is
    // wanted or one is left behind, whether the live one is stuck and whether a walk is wanted again (as the first does).
    struct WalkStarter final : juce::AsyncUpdater
    {
        explicit WalkStarter (Library& l)
            : library (l)
        {
        }

        void handleAsyncUpdate() override;
        Library& library;
    };

    struct WalkCheck final : juce::Timer
    {
        explicit WalkCheck (Library& l)
            : library (l)
        {
        }

        void timerCallback() override;
        Library& library;
    };

    WalkStarter walkStarter { *this };
    WalkCheck walkCheck { *this };

    // The index, what it read of the sounds' files by path, and the members of the sets that went and where those found
    // again went (their keys before and after), guarded by indexLock.
    mutable juce::CriticalSection indexLock;
    std::shared_ptr<const LibraryIndex> index;
    using Facts = std::map<juce::String, SoundFacts>;
    std::shared_ptr<const Facts> facts = std::make_shared<const Facts>(); // shared, never changed: the next is another
    std::set<juce::String> lookedFor;
    std::map<juce::String, juce::String> movedTo;

    // Favorites and collections, as the settings keep them (message thread), and the keys of the members the last index
    // looked for, which a listing doesn't ask it to look for again.
    mutable std::vector<Member> favorites;
    mutable std::vector<Collection> collections;
    mutable std::set<juce::String> favoriteKeys; // for the star on every row
    mutable std::set<juce::String> searchedFor;

    bool isSoundFile (const juce::File&) const;
    static bool isPreset (const juce::File&); // a preset file Phazite can read
    static bool isMidiFile (const juce::File&);
    juce::File findRoot (const juce::File&) const;
    juce::File findRootByPath (const juce::File&) const; // the same by paths alone, without asking the disk

    // A folder read from the disk, as listFolder() lists it, in two steps: what it holds, by the system's call alone (none
    // for a folder that isn't there), then the items made of them, with the facts given. Any thread.
    struct Entry
    {
        juce::File file;
        bool isFolder = false;
        juce::int64 size = 0, modified = 0;
    };

    static std::optional<std::vector<Entry>> readEntries (const juce::File& folder);
    static std::vector<LibraryItem> makeItems (const std::vector<Entry>&, const juce::File& root, const juce::StringArray& audioExtensions,
                                               const Facts&);

    // The folders among a folder's entries that a pack's record leaves out (PackContents: its instruments' recordings), for
    // the pack that holds the folder, its record as the caller read it (findPackHolding(), which asks the disk: a listing's
    // read does it in a call of its own, while the library is there); its other SFZ files stay, as files. And the packs'
    // work folder (isPacksWork()): left out where it is listed, and what it holds, asked for, is nothing. Asks no disk.
    static void leaveOutPacksOwn (std::vector<Entry>&, const juce::File& folder, const juce::Array<juce::File>& packFolders,
                                  const std::optional<PackContents>& pack);
    static std::optional<std::vector<LibraryItem>> readFolder (const juce::File& folder, const juce::File& root,
                                                               const juce::StringArray& audioExtensions, const Facts&,
                                                               const juce::Array<juce::File>& packFolders);
    static LibraryItem makeItemOf (const juce::File&, const juce::File& root, const SoundFacts*, bool knownFile);
    std::shared_ptr<const Facts> getFacts() const;
    void reindex(); // the index built again on its thread, the one before stopped
    void handleAsyncUpdate() override;

    // A file's item with what the index read of it, if it read anything; knownFile skips asking whether it is a folder.
    LibraryItem makeFileItem (const juce::File&, const juce::File& root, const SoundFacts*, bool knownFile) const;

    std::vector<LibraryItem> getItems (const juce::StringArray& keys) const;
    juce::Array<juce::File> getRoots() const; // the factory library, the user's folders, and the presets, there or not: no disk

    Member makeMember (const LibraryItem&) const;
    std::vector<LibraryItem> getItems (const std::vector<Member>&) const; // those still there
    static bool isStillThere (const Member&);                             // where it was found last
    std::vector<Member> getAllMembers() const;                            // of the favorites and the collections
    void takeMovedMembers();                                              // what the index found
    void readSets();
    void writeFavorites() const;
    void writeCollections() const;
    Collection* findCollection (const juce::String& name) const;

    // The browser's search (startSearch()): the number of the newest, which a search that isn't it stops at, and what it
    // calls back with its results (message thread); what a search's thread found, which the message thread takes; the
    // search's thread.
    struct SearchDelivery final : juce::AsyncUpdater
    {
        explicit SearchDelivery (const Library& l)
            : library (l)
        {
        }

        void handleAsyncUpdate() override { library.deliverSearch(); }

        const Library& library;
    };

    mutable std::atomic<int> searchNumber { 0 };
    mutable std::function<void (SearchResults)> searchFound;
    mutable std::function<void()> beforeSearch;
    mutable std::mutex deliveredLock;
    mutable std::optional<std::pair<int, SearchResults>> delivered;
    mutable SearchDelivery searchDelivery { *this };
    static inline std::atomic<juce::int64> searchedOnMessageThread { 0 };
    mutable BackgroundJobs searches { "Phazite browser search", 1, juce::Thread::Priority::normal };

    // The folders' listings (startListing()): what their jobs share with the library, which they may outlive (a read stuck in
    // the system as it goes): whether it is still there, the patches under way (memory work alone), the reads taken by a
    // thread until it has let go of them (which the library's going waits for, each until it is stuck), the reads in flight
    // or waiting by folder, the read holding each root's turn and those waiting for it, the reads inside the system's call
    // (and since when), the audio formats a patch reads new files' headers with (its own, so that a thread left behind
    // touches none of the program's), the order the listings and the walk listed folders in, and the tests' hooks. Guarded
    // by its lock.
    struct Waiter
    {
        std::weak_ptr<FolderListing::State> listing;
        std::optional<std::vector<LibraryItem>> shown; // what it compares the read with: the index's rows it gave
        bool againstIndex = false;                     // or the index as it is then (checkListing())
        int timesReadAgain = 0; // its rows dropped, the folder read again for it (runRead()): a waiter of its own each time
    };

    struct Read
    {
        juce::File folder, root;
        std::vector<Waiter> waiters;
        std::optional<double> inCallSince; // devices::Clock, while inside the system's call (its listing, its pack's record, a header)
        double createdAt = 0.0;            // devices::Clock: asked for
        bool started = false;              // taken by a thread
        std::int64_t sequence = 0;         // when it listed the folder, among the walk's and the other reads' listings
    };

    struct Listings
    {
        std::mutex lock;
        std::condition_variable idle; // working down to none, or a read taken off those running
        Library* library = nullptr;
        int working = 0;
        std::vector<std::shared_ptr<Read>> running; // taken by a thread (takeRead()), until it has let go of it
        std::map<juce::String, std::shared_ptr<Read>> reads;
        std::map<juce::String, std::deque<std::shared_ptr<Read>>> waiting;
        std::map<juce::String, std::shared_ptr<Read>> turns; // by root: the read whose turn it is
        std::set<std::shared_ptr<Read>> inFlight;            // their root's turn given: ready, or taken by a thread
        std::deque<std::shared_ptr<Read>> ready;             // to be taken by the next thread free (takeRead())
        int spareOffered = 0, spareRunning = 0;              // spare threads asked for, and reading
        std::function<void (const juce::File&)> before, beforeHeader, beforeWalk, beforePackRecord;
        bool fromIndex = true;

        // The folders listed for the browser, by path, the newest last, as many as mostShown: the walk reads the loop data of
        // their sounds before the others'. And how many times they changed, which the walk looks at between headers.
        std::vector<juce::String> shown;
        std::atomic<int> shownChanges { 0 };
        static constexpr size_t mostShown = 256;
        std::atomic<int> delivering { 0 }; // rows read, on their way to the message thread (and a read ending, until they are)
        std::atomic<std::int64_t> sequence { 0 };
        // By folder: when a file in it was last told of (notePresetSaved()). As many as the folders the user saves presets into
        // in one run.
        std::map<juce::String, std::int64_t> toldAt;
        juce::AudioFormatManager formats;
    };

    const std::shared_ptr<Listings> listingsShared = std::make_shared<Listings>();
    mutable std::unique_ptr<BackgroundJobs> listings =
        std::make_unique<BackgroundJobs> ("Phazite folder listing", 4, juce::Thread::Priority::normal);
    mutable std::unique_ptr<BackgroundJobs> spareListings = // while every listing thread is stuck: one more, up to the roots + 1
        std::make_unique<BackgroundJobs> ("Phazite folder listing (spare)", 16, juce::Thread::Priority::normal);
    static inline std::atomic<juce::int64> fileQueriesOnMessageThread { 0 }, headersReadByListings { 0 };
    static void leaveBehind (std::unique_ptr<BackgroundJobs>);                    // never destroyed while a job of theirs still runs
    static std::vector<std::unique_ptr<BackgroundJobs>>& getListingsLeftBehind(); // never destroyed itself (leaveBehind())
    static constexpr double stuckMilliseconds = 3000.0; // inside the system's call this long: its root's turn goes on

    std::unique_ptr<FolderListing> listFolderOf (const juce::File& folder, Listed, std::optional<std::vector<LibraryItem>> shown,
                                                 bool againstIndex) const;
    std::unique_ptr<FolderListing> listFoldersOf (const juce::Array<juce::File>& folders, Listed, bool check, Together) const;

    // What the index knows of a folder, without the disk, as isListedFromIndex() allows: its rows, where it holds it whole;
    // none (not there), in a presets' folder its walk didn't find there; else nothing known.
    std::optional<std::optional<std::vector<LibraryItem>>> knowFromIndex (const LibraryIndex&, const juce::File& folder) const;
    static juce::File findPresetFolder (const LibraryIndex&, const juce::File& root, const juce::String& path); // getPresetFolders()'
    void joinRead (const juce::File& folder, Waiter) const; // under listingsShared->lock, message thread: its read, or a new one
    void queueRead (const std::shared_ptr<Read>&) const;    // under listingsShared->lock
    void startRead (const std::shared_ptr<Read>&) const;    // the same: on a listing thread, or a spare one while all are stuck
    void moveOnFromStuck() const;                           // the same: roots whose read is stuck give their turn to the next

    // While any read is out: whether one has been stuck long enough (its root's turn moved on, a spare thread offered, its
    // listings told they are late), looked at once a second on the message thread, so that a read waiting needs no other
    // listing to move on. Stopped once none is out.
    struct StuckCheck final : public juce::Timer
    {
        explicit StuckCheck (const Library& l)
            : library (l)
        {
        }
        void timerCallback() override;
        const Library& library;
    };

    mutable StuckCheck stuckCheck { *this };
    void offerSpare() const; // under listingsShared->lock: a spare thread for a read ready while every thread busy is stuck
    void markLate() const;   // the same: each listing told whether its read is late
    static void takeRead (const std::shared_ptr<Listings>&, bool spare); // a listing thread's job: the next read ready
    static void runRead (const std::shared_ptr<Listings>&, const std::shared_ptr<Read>&);
    static void endRead (Listings&, const std::shared_ptr<Read>&); // under its lock: its root's next read, if it held the turn

    // Patches of the index, one at a time (patchLock), each from the index as it is then, each only where it listed the
    // folder after the walk did (LibraryIndex::listedAt), so that neither puts back what the other found gone; kept by folder
    // until the walk under way has published its last, which takes in those newer than its own listings. And a walk wanted,
    // for a folder that came from outside (what it holds unknown).
    std::mutex patchLock;
    struct Patch
    {
        juce::File folder, root;
        std::vector<LibraryItem> listed;
        std::int64_t sequence = 0;
        std::optional<PackContents> pack {}; // the record of the pack the folder is in, as the listing read it
    };
    std::map<juce::String, Patch> patches; // guarded by patchLock
    std::atomic<bool> walkWanted { false };
    void patch (const Patch&, const Facts& fresh);
    std::shared_ptr<const LibraryIndex> withPatches (std::shared_ptr<const LibraryIndex>) const; // under patchLock

    // The files Phazite wrote and told of (notePresetSaved()), each by its path with when it was told, among the listings
    // (after it was written): kept as the folders' patches are, and put in again over a listing of their folder older than
    // them (FilePatch::sequence beyond what the index's listing of its folder is), until the walk under way has published
    // its last. Guarded by patchLock. The thread that reads their headers, and how many it has still to put in.
    struct FilePatch
    {
        LibraryIndex::FileChange change;
        std::int64_t sequence = 0;
    };

    std::map<juce::String, FilePatch> filePatches;
    std::atomic<int> filesToPatch { 0 };
    void patchFile (FilePatch);
    std::shared_ptr<const LibraryIndex> withFilePatches (std::shared_ptr<const LibraryIndex>) const; // under patchLock
    BackgroundJobs fileNotes { "Phazite library patch", 1, juce::Thread::Priority::normal };

    void deliverSearch() const;
};
} // namespace phazite
