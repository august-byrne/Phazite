// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound packs Phazite offers to download (docs/design.md, section 11; docs/design/catalogue.md): Phazite Sounds, the
// free sounds it offers when it first opens, Phazite Grand Piano, the Grand Piano preset's instrument, and the catalogue's
// sound packs, made by others. None is part of Phazite's own download: each is a zip pinned by its address, size and
// SHA-256 (Phazite's own two here, released from the phazite-sounds repository; the others by the catalogue). Phazite
// downloads one only when the user asks, checks it byte for byte, and unpacks it with the unpacker that trusts nothing in a
// zip (services/CatalogueInstalls.h) into a folder of its own in Documents/Phazite/Packs, beside the record Phazite writes
// of what it installed there (installed.json), which alone says that a pack is installed and which of its files the browser
// lists: no file the pack holds is trusted to say it. A zip downloaded in a browser installs the same way. SoundPack is one
// pack; SoundPacks the list of them.
#pragma once

#include "services/Catalogue.h"
#include "services/Download.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
class SoundPack : public juce::ChangeBroadcaster
{
public:
    // A release of the pack: what to download, what it must be, what to take from it, and what the page says of it.
    struct Release
    {
        juce::String name {};    // the pack's folder in Packs: "Phazite Sounds"
        juce::String version {}; // "1"; a catalogue pack's as its maker numbers it
        juce::URL zip {};        // where it downloads from
        juce::URL page {};       // the release's page, to download it in a browser
        juce::int64 size = 0;    // the zip's, in bytes
        juce::String sha256 {};  // the zip's, in lowercase hexadecimal
        juce::String about {};   // what it is, in a sentence the window shows
        juce::String id {};      // never changed: "phazite-sounds", or the catalogue's id
        juce::String maker {};   // who made it (a catalogue pack's)
        juce::String licence {}; // its SPDX short name: "CC0-1.0"
        juce::URL licenceUrl {}; // the licence's text, on its maker's page

        // Paths in the zip, "/" between their parts: the folder the pack is in (none: the zip's top), its licence's text,
        // the SFZ files the browser lists (its programs) and the folders of its instruments' recordings, never listed.
        juce::String topFolder {}, licenceFile {};
        juce::StringArray programs {}, instrumentFolders {};

        bool catalogued = false; // the catalogue's, not one of Phazite's own

        // What a catalogue entry of kind sounds releases; none for any other entry.
        static std::optional<Release> fromCatalogue (const CatalogueEntry&);

        // What the unpacker takes from the zip.
        CatalogueArchive toArchive() const;
    };

    // What Phazite wrote of a pack it installed, in the pack's folder (installed.json): the release's id, version and
    // zip's SHA-256, and its programs, instruments' folders and licence's text as paths from the pack's folder.
    struct Record
    {
        juce::String id {}, version {}, sha256 {};
        juce::StringArray programs {}, instrumentFolders {};
        juce::String licenceFile {};
    };

    static constexpr const char* recordFileName = "installed.json";
    static constexpr juce::int64 maxRecordBytes = 64 * 1024;

    // The record of a release, as it is written once its zip is unpacked.
    static Record makeRecord (const Release&);

    // A pack folder's record, read with the catalogue's care (Catalogue.h): 64 KiB at most, every path one inside the
    // folder; none if there is none or it isn't one. Any thread.
    static std::optional<Record> readRecord (const juce::File& packFolder);
    static bool writeRecord (const juce::File& packFolder, const Record&);

    // The releases this version of Phazite installs: Phazite Sounds, Phazite Grand Piano, and both in that order.
    static Release getPinnedRelease();
    static Release getGrandPianoRelease();
    static std::vector<Release> getPinnedReleases();

    // Documents/Phazite/Packs.
    static juce::File getDefaultPacksFolder();

    // Where the packs' downloads and unpacking happen: "<packs' folder> (work)", beside it on the same volume, which the
    // library never lists, walks or finds, whichever of its folders reaches it (Library::isPacksWork()); made as a job
    // starts, and gone once none uses it.
    static juce::File getWorkFolderOf (const juce::File& packsFolder);

    // What throws a removed pack away: to the recycle bin (juce::File::moveToTrash()), whole or not at all. Whether it went.
    // The bin is Windows': a folder it has no room for, or one on a drive without a bin, Windows deletes and still says it
    // went. What goes is a copy of a release anyone can download again, but for a folder of the user's own in the pack's
    // place without Phazite's record of it, which an install sends there too.
    using Discard = std::function<bool (const juce::File&)>;

    // Tests give a folder and a release of their own, a stand-in for the web (none: Download::openWeb()), and what throws
    // away (none: the recycle bin).
    explicit SoundPack (juce::File packsFolder = getDefaultPacksFolder(), Release = getPinnedRelease(), Download::Opener = {},
                        Discard = {});
    ~SoundPack() override;

    const Release& getRelease() const noexcept { return release; }
    juce::String getTitle() const;                                             // "Phazite Sounds 1"
    juce::File getFolder() const { return packs.getChildFile (release.name); } // the pack, once it is installed

    enum class State
    {
        notInstalled,
        downloading,
        installing,
        installed,
        removing,
        failed // the last attempt: getError() says why
    };

    // A change message follows every change of these, from download(), installFromFile() and remove() too. While it is busy
    // (downloading, installing or removing) its folder may be between two places: what asks the disk about it then can find
    // nothing of a pack that is being updated.
    State getState() const;
    bool isBusy() const;
    double getProgress() const; // of a download, from 0 to 1
    juce::String getError() const;

    // Phazite's record of the pack its folder holds, if Phazite installed one of this release's id there (of any version),
    // whatever the last attempt to install it did; whether there is one; and whether that one isn't this release (a newer one
    // is offered). Each asks the disk.
    std::optional<Record> getInstalled() const;
    bool isInstalled() const { return getInstalled().has_value(); }
    bool hasUpdate() const;

    // Downloads the release and installs it (over the version there, all of it or none), on a thread of its own. Does
    // nothing while it is busy.
    void download();

    // Installs the release from a zip downloaded by hand, which must be the release's own file.
    void installFromFile (const juce::File& zip);

    // Stops a download, the check of a zip installed from a file, or an unpacking: nothing changes, and nothing is wrong.
    // Once the new files go in place, it finishes.
    void cancel();

    // The number of the download, installation or removal started last (from 1; 0 before the first), so that what started
    // one knows it from another started since. Message thread.
    int getWorkNumber() const noexcept { return workNumber; }

    // Moves the pack's folder to the recycle bin, on a thread of its own: refused, changing nothing, while the open project
    // plays it (setInUse()) or a program holds one of its files open (on Windows, for more than a few seconds), and never
    // through a link.
    void remove();

    // Whether the open project plays an instrument of the pack, by its name: what keeps remove() from removing it. The app
    // sets it, through SoundPacks (none: nothing does). Message thread.
    using InUse = std::function<bool (const juce::String& pack)>;
    void setInUse (InUse);

    // For tests that act as it unpacks: called on the job's thread the first time the unpacking asks whether to stop, with
    // what it asks.
    void setBeforeUnpacking (std::function<void (const std::function<bool()>&)>);

    // For tests that act as it checks a zip installed from a file: called on the job's thread the first time the check of
    // its SHA-256 asks whether to stop, with what it asks.
    void setBeforeChecking (std::function<void (const std::function<bool()>&)>);

    // For tests that act as it waits for a file of the pack that is open: called on the job's thread each time the pack's
    // folder didn't move and is about to be tried again, with how often it was.
    void setBeforeMovingAgain (std::function<void (int tries)>);

    // Whether this pack downloads from inside Phazite: where it was given a stand-in for the web of its own (tests), or
    // Phazite reaches the web over HTTPS (Download::canUseWeb()). On a Linux without libcurl it can't: there, the release's
    // page opens in a browser, and the zip installs from the file.
    bool canDownload() const;

private:
    struct Job;

    const juce::File packs;
    const Release release;
    const Download::Opener opener;
    const Discard discard;
    InUse inUse; // message thread
    std::unique_ptr<Job> job;
    int workNumber = 0; // message thread

    mutable juce::CriticalSection lock; // guards what follows, which the job's thread changes
    State state = State::notInstalled;
    double progress = 0.0;
    juce::String error;
    std::function<void (const std::function<bool()>&)> beforeUnpacking, beforeChecking;
    std::function<void (int)> beforeMovingAgain;

    enum class Task
    {
        install,
        remove
    };

    void start (Task, const juce::File& zip); // none: download
    void update (State, double newProgress, const juce::String& newError = {});
    State getRestingState() const; // installed or not, as the disk says

    // The release's own file, byte for byte; false once shouldStop says so, between two blocks of its SHA-256.
    bool isRelease (const juce::File& zip, const std::function<bool()>& shouldStop) const;

    // On the job's thread: the zip unpacked and put in place; the folder removed.
    juce::Result install (const juce::File& zip, const std::function<bool()>& shouldStop);
    juce::Result removeFolder (const std::function<bool()>& shouldStop);
    bool throwAway (const juce::File&) const;

    // A move of the pack's folder, tried again for a few seconds while it fails and nothing asks to stop; and that of the
    // folder there to another place, whole or not at all. Whether it moved.
    bool tryMoving (const std::function<bool()>& move, const std::function<bool()>& shouldStop) const;
    bool moveAside (const juce::File& to, const std::function<bool()>& shouldStop) const;
};

//==============================================================================
// Tells who shows or plays a pack's files when they are others than before: installed, updated or gone. Asked at each of the
// pack's change messages, it asks the disk only once the pack's work has ended. Message thread.
class SoundPackWatch
{
public:
    explicit SoundPackWatch (const SoundPack&);

    // Whether they changed since this was last asked, or made.
    bool haveFilesChanged();

private:
    const SoundPack& pack;
    std::pair<SoundPack::State, int> work; // whose end was seen last, by its number too: one may begin and end between two messages
    juce::String installed;                // the SHA-256 of the zip installed then, or none
};

//==============================================================================
// The packs Phazite offers, each a SoundPack with its own folder in the packs' folder, its own download, cancel, removal
// and installation from a file: the releases Phazite pins, Phazite Sounds first, and those added from data (the catalogue's
// sound packs), each pinned the same way. Message thread.
class SoundPacks
{
public:
    // Tests give a folder, releases, a stand-in for the web and what throws away of their own.
    // As it is made, what a run stopped by force left in the packs' work folder is cleared, on a thread of its own: an
    // unpacking or a download deleted, a pack set aside sent to the recycle bin (or left whole, where the bin refuses), a
    // link alone deleted; a job that begins meanwhile waits for it.
    explicit SoundPacks (juce::File packsFolder = SoundPack::getDefaultPacksFolder(),
                         std::vector<SoundPack::Release> = SoundPack::getPinnedReleases(), Download::Opener = {}, SoundPack::Discard = {});
    ~SoundPacks();

    // The releases of the catalogue's sound packs, in its order.
    static std::vector<SoundPack::Release> getCatalogueReleases (const Catalogue&);

    const juce::File& getFolder() const noexcept { return folder; }
    int size() const noexcept { return (int) packs.size(); }
    SoundPack& operator[] (int index) const { return *packs[(size_t) index]; }

    // Phazite Sounds: the first, which the browser's Sounds and the first run offer.
    SoundPack& getPhaziteSounds() const { return *packs.front(); }

    // The folders of the packs after it, installed or not, which the library takes as roots of its own (Library.h).
    juce::Array<juce::File> getOtherFolders() const;

    // A pack by its name, as its release and its folder have it; none for none.
    SoundPack* find (const juce::String& name) const;

    // A pack described by data, added at the end, by its release's pin; one of the same name already there is kept, and
    // returned, instead. The listeners hear of a new one.
    SoundPack& add (SoundPack::Release);

    struct Listener
    {
        virtual ~Listener() = default;
        virtual void soundPackAdded (SoundPack&) = 0;
    };

    // Whether the open project plays a pack (SoundPack::setInUse()), for every pack, those added later too.
    void setInUse (SoundPack::InUse);

    void addListener (Listener* l) { listeners.add (l); }
    void removeListener (Listener* l) { listeners.remove (l); }

private:
    const juce::File folder;
    const Download::Opener opener;
    const SoundPack::Discard discard;
    SoundPack::InUse inUse;
    std::vector<std::unique_ptr<SoundPack>> packs;
    juce::ListenerList<Listener> listeners;

    struct Tidy;
    std::unique_ptr<Tidy> tidy; // after the packs, so that it goes first: a job that begins waits for it

    JUCE_DECLARE_NON_COPYABLE (SoundPacks)
};
} // namespace phazite
