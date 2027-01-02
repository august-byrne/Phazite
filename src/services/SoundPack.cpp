// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundPack.h"
#include "services/CatalogueInstalls.h"
#include "services/Download.h"
#include "song/base/Json.h"
#include "song/base/SharedFile.h"
#include "song/base/Utf8.h"
#include "song/base/WholeFile.h"
#include "song/engine/AppInfo.h"

#include <PhaziteText/services.h>

#include <juce_cryptography/juce_cryptography.h>

#include <map>
#include <mutex>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // In the work folder: an unpacking, and a pack set aside, to be thrown away.
    constexpr const char* installingSuffix = " (installing)"; // not user text: a folder's name
    constexpr const char* removingSuffix = " (removing)";     // not user text: a folder's name

    // A path in the zip as a path from the pack's folder: what follows its top folder.
    juce::String fromTop (const juce::String& path, const juce::String& topFolder)
    {
        return topFolder.isEmpty() ? path : path.fromFirstOccurrenceOf (topFolder + "/", false, false);
    }

    juce::StringArray fromTop (const juce::StringArray& paths, const juce::String& topFolder)
    {
        juce::StringArray read;

        for (const auto& path : paths)
            read.add (fromTop (path, topFolder));

        return read;
    }

    juce::var listOf (const juce::StringArray& paths)
    {
        juce::Array<juce::var> list;

        for (const auto& path : paths)
            list.add (path);

        return list;
    }

    // A list of paths in the record, each one inside the pack's folder, or none if one isn't.
    std::optional<juce::StringArray> readPathList (const juce::var& value, int most)
    {
        const auto* list = value.getArray();

        if (list == nullptr || list->size() > most)
            return std::nullopt;

        juce::StringArray read;

        for (const auto& each : *list)
        {
            const auto path = each.isString() ? readArchivePath (each.toString()) : std::nullopt;

            if (! path.has_value())
                return std::nullopt;

            read.add (*path);
        }

        return read;
    }

    // The release's page of a GitHub release's asset: /<owner>/<repo>/releases/download/<tag>/<file> is
    // /<owner>/<repo>/releases/tag/<tag>.
    juce::URL getReleasePage (const juce::URL& zip)
    {
        const auto parts = juce::StringArray::fromTokens (zip.getSubPath(), "/", {});

        if (parts.size() != 6 || parts[2] != "releases" || parts[3] != "download")
            return zip;

        return juce::URL ("https://" + zip.getDomain() + "/" + parts[0] + "/" + parts[1] + "/releases/tag/" + parts[4]);
    }

    // The work folders in use, by path, so that the last job to end removes one, empty, and none removes it under another.
    struct WorkFolders
    {
        std::mutex lock;
        std::map<juce::String, int> users;
    };

    WorkFolders& getWorkFolders()
    {
        static WorkFolders folders;
        return folders;
    }

    // The work folder gone once it is empty (and not a link: what it leads to isn't Phazite's). With the lock held.
    void removeIfEmpty (const juce::File& work)
    {
        if (work.isDirectory() && ! isLinkElsewhere (work)
            && work.findChildFiles (juce::File::findFilesAndDirectories, false, "*", juce::File::FollowSymlinks::no).isEmpty())
            work.deleteFile();
    }

    // What a run stopped by force (a crash, the power going) left in the work folder, or a job stopped as Phazite quit: an
    // unpacking, a download and the file it was written into first, deleted; a pack set aside, thrown away (sent to the recycle
    // bin, or left whole where it refuses: Phazite deletes none of it itself); a link, alone, never what it leads to. With the lock held, while no
    // job uses the folder; between two of its files, it stops when asked.
    void tidy (const juce::File& work, const SoundPack::Discard& throwAway, const std::function<bool()>& shouldStop)
    {
        if (! work.isDirectory() || isLinkElsewhere (work))
            return;

        for (const auto& left : work.findChildFiles (juce::File::findFilesAndDirectories, false, "*", juce::File::FollowSymlinks::no))
        {
            if (shouldStop())
                return;

            const auto name = left.getFileName();

            if (isLinkElsewhere (left))
                left.deleteFile();
            else if (name.contains (removingSuffix))
                throwAway (left);
            else if (name.contains (installingSuffix) || name.endsWithIgnoreCase (".zip") || name.endsWithIgnoreCase (".part"))
                left.deleteRecursively();
        }

        removeIfEmpty (work);
    }

    // A job begins to use the work folder: the first to, while none other does, tidies it first.
    bool beginWork (const juce::File& work, const SoundPack::Discard& throwAway, const std::function<bool()>& shouldStop)
    {
        auto& all = getWorkFolders();
        const std::scoped_lock held (all.lock);

        if (all.users[work.getFullPathName()]++ == 0)
            tidy (work, throwAway, shouldStop);

        return work.isDirectory() || work.createDirectory().wasOk();
    }

    void endWork (const juce::File& work)
    {
        auto& all = getWorkFolders();
        const std::scoped_lock held (all.lock);

        if (--all.users[work.getFullPathName()] > 0)
            return;

        all.users.erase (work.getFullPathName());
        removeIfEmpty (work);
    }

    // The work folder tidied as Phazite starts, unless a job uses it already (which tidied it as it began).
    void tidyIfUnused (const juce::File& work, const SoundPack::Discard& throwAway, const std::function<bool()>& shouldStop)
    {
        auto& all = getWorkFolders();
        const std::scoped_lock held (all.lock);

        if (const auto found = all.users.find (work.getFullPathName()); found == all.users.end() || found->second == 0)
            tidy (work, throwAway, shouldStop);
    }

    // A stream read through that ends once it is asked to stop: what the SHA-256 of a large file reads, so that it stops
    // between two of its blocks.
    struct StoppingStream final : juce::InputStream
    {
        StoppingStream (juce::InputStream& s, std::function<bool()> stop)
            : source (s),
              shouldStop (std::move (stop))
        {
        }

        juce::int64 getTotalLength() override { return source.getTotalLength(); }
        bool isExhausted() override { return stopped || source.isExhausted(); }
        juce::int64 getPosition() override { return source.getPosition(); }
        bool setPosition (juce::int64) override { return false; }

        int read (void* destination, int wanted) override
        {
            stopped = stopped || shouldStop();
            return stopped ? 0 : source.read (destination, wanted);
        }

        juce::InputStream& source;
        const std::function<bool()> shouldStop;
        bool stopped = false;
    };
} // namespace

//==============================================================================
// Downloads the release, or takes a zip downloaded by hand, then checks it and installs it; or removes the pack.
struct SoundPack::Job : public juce::Thread
{
    Job (SoundPack& p, Task t, juce::File zipToInstall)
        : juce::Thread (p.getRelease().name), // the pack's own name
          owner (p),
          task (t),
          file (std::move (zipToInstall))
    {
    }

    ~Job() override
    {
        cancel();
        stopThread (-1); // its read cancelled: never ended by force, which can leave a lock it held held for ever
    }

    void cancel()
    {
        signalThreadShouldExit();
        download.cancel(); // stops a read that waits for the network
    }

    void run() override
    {
        const auto folder = copyToAsk (owner.packs); // the message thread reads the pack's meanwhile
        const auto work = getWorkFolderOf (folder);

        // Another pack's first job may make the folders at the same moment (JUCE's createDirectory() then fails, the folder
        // there): only a folder that isn't there after it fails.
        const auto made = folder.createDirectory();
        const auto working = beginWork (work, [this] (const juce::File& left) { return owner.throwAway (left); }, shouldStop);
        auto result = juce::Result::ok();

        if ((made.failed() && ! folder.isDirectory()) || ! working)
            result = juce::Result::fail (words::downloads::couldntMakeFolder (folder.getFullPathName()));
        else
            result = task == Task::remove ? owner.removeFolder (shouldStop) : runInstall (work);

        endWork (work);

        if (threadShouldExit())
            owner.update (owner.getRestingState(), 0.0); // cancelled: nothing changed, and nothing is wrong
        else
            finish (result);
    }

    juce::Result runInstall (const juce::File& work)
    {
        const auto& pinned = owner.release;

        if (file != juce::File())
            return owner.isRelease (file, shouldStop)
                       ? owner.install (file, shouldStop)
                       : juce::Result::fail (words::packFiles::notThePack (file.getFileName(), owner.getTitle(), pinned.zip.getFileName()));

        // Never more than the release, whatever the server sends; byte for byte the release, or nothing.
        auto got = download.fetch (pinned.zip, work.getChildFile (pinned.name + ".zip"),
                                   { .maxSize = pinned.size,
                                     .expectedSize = pinned.size,
                                     .onProgress = [this] (double done) { owner.update (State::downloading, done); },
                                     .open = owner.opener != nullptr ? owner.opener : Download::Opener (Download::openWeb) });

        if (threadShouldExit())
            return juce::Result::ok();

        auto result = juce::Result::ok();

        if (! got.arrived())
            result = juce::Result::fail (describe (got));
        else if (got.size != pinned.size)
            result = juce::Result::fail (words::downloads::stoppedEarly);
        else if (got.sha256 != pinned.sha256)
            result = juce::Result::fail (words::downloads::damaged);
        else
            result = owner.install (got.file->getFile(), shouldStop);

        got.file = nullptr; // the zip goes before the pack says it is installed
        return result;
    }

    // Why the download didn't arrive, in the words the user reads.
    juce::String describe (const Download::Result& got) const
    {
        const auto domain = got.address.getDomain();

        switch (got.problem)
        {
            case Download::Problem::noFile:
                return words::downloads::noFile (got.address.getLocalFile().getFullPathName());
            case Download::Problem::notHttps:
                return words::downloads::httpsOnly (got.address.toString (false));
            case Download::Problem::noConnection:
                return words::downloads::noConnection (domain);
            case Download::Problem::refusedRedirect:
                return words::downloads::refusedRedirect (domain);
            case Download::Problem::badStatus:
                return words::soundPacks::answered (domain, got.status, owner.release.name);
            case Download::Problem::tooLarge:
                return words::downloads::largerThan (owner.getTitle());
            case Download::Problem::cannotWrite:
                return words::downloads::cannotWrite (owner.packs.getFullPathName());
            case Download::Problem::none:
            case Download::Problem::cancelled:
                break;
        }

        return {};
    }

    void finish (const juce::Result& result)
    {
        if (result.failed())
            owner.update (State::failed, 0.0, result.getErrorMessage());
        else
            owner.update (owner.getRestingState(), 1.0);
    }

    SoundPack& owner;
    const Task task;
    const juce::File file; // a zip to install, or none: download one
    Download download;
    const std::function<bool()> shouldStop = [this] { return threadShouldExit(); };
};

//==============================================================================
std::optional<SoundPack::Release> SoundPack::Release::fromCatalogue (const CatalogueEntry& entry)
{
    const auto* archive = entry.findArchive (anyPlatform);

    if (entry.kind != CatalogueEntry::Kind::sounds || archive == nullptr || ! archive->isPack())
        return std::nullopt;

    return Release { .name = entry.name,
                     .version = entry.version,
                     .zip = archive->url,
                     .page = getReleasePage (archive->url),
                     .size = archive->size,
                     .sha256 = archive->sha256,
                     .about = entry.what,
                     .id = entry.id,
                     .maker = entry.maker,
                     .licence = entry.licence,
                     .licenceUrl = entry.licenceUrl,
                     .topFolder = archive->topFolder,
                     .licenceFile = archive->licenceFile,
                     .programs = archive->programs,
                     .instrumentFolders = archive->instrumentFolders,
                     .catalogued = true };
}

CatalogueArchive SoundPack::Release::toArchive() const
{
    return { .platform = anyPlatform,
             .url = zip,
             .size = size,
             .sha256 = sha256,
             .plugins = {},
             .licenceFile = licenceFile,
             .topFolder = topFolder,
             .programs = programs,
             .instrumentFolders = instrumentFolders };
}

SoundPack::Record SoundPack::makeRecord (const Release& release)
{
    return { .id = release.id,
             .version = release.version,
             .sha256 = release.sha256,
             .programs = fromTop (release.programs, release.topFolder),
             .instrumentFolders = fromTop (release.instrumentFolders, release.topFolder),
             .licenceFile = release.licenceFile.isEmpty() ? juce::String() : fromTop (release.licenceFile, release.topFolder) };
}

std::optional<SoundPack::Record> SoundPack::readRecord (const juce::File& packFolder)
{
    const auto file = packFolder.getChildFile (recordFileName);

    if (! file.existsAsFile() || file.getSize() > maxRecordBytes)
        return std::nullopt;

    const auto json = parseJson (file);
    const auto* object = json.getDynamicObject();

    if (object == nullptr)
        return std::nullopt;

    const auto& id = object->getProperty ("id");
    const auto& version = object->getProperty ("version");
    const auto& sha = object->getProperty ("sha256");
    const auto& licence = object->getProperty ("licenceFile");
    const auto programs = readPathList (object->getProperty ("programs"), maxCataloguePrograms);
    const auto folders = readPathList (object->getProperty ("instrumentFolders"), maxCatalogueInstrumentFolders);
    const auto licencePath = licence.isString() && licence.toString().isNotEmpty() ? readArchivePath (licence.toString())
                                                                                   : std::optional<juce::String> (juce::String());

    if (! id.isString() || ! isCatalogueId (id.toString()) || ! version.isString() || ! isCatalogueText (version.toString(), true)
        || ! sha.isString() || ! isSha256 (sha.toString()) || ! programs.has_value() || ! folders.has_value() || ! licencePath.has_value())
        return std::nullopt;

    return Record { .id = id.toString(),
                    .version = version.toString(),
                    .sha256 = sha.toString(),
                    .programs = *programs,
                    .instrumentFolders = *folders,
                    .licenceFile = *licencePath };
}

bool SoundPack::writeRecord (const juce::File& packFolder, const Record& record)
{
    auto object = std::make_unique<juce::DynamicObject>();
    object->setProperty ("id", record.id);
    object->setProperty ("version", record.version);
    object->setProperty ("sha256", record.sha256);
    object->setProperty ("programs", listOf (record.programs));
    object->setProperty ("instrumentFolders", listOf (record.instrumentFolders));
    object->setProperty ("licenceFile", record.licenceFile);
    const auto json = juce::JSON::toString (juce::var (object.release()));
    return writeWholeFile (packFolder.getChildFile (recordFileName), getBytes (json).data(), getBytes (json).size()).wasOk();
}

SoundPack::Release SoundPack::getPinnedRelease()
{
    // Phazite-Sounds-2.zip, which phazite_soundkit --zip makes from the phazite-sounds repository at its tag v2.
    return { .name = phazitePackNames[0],
             .version = "2",
             .zip = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/download/v2/Phazite-Sounds-2.zip"),
             .page = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/tag/v2"),
             .size = 32256080,
             .sha256 = "53e553fcccfb1cd8e3a6e0c92e046c8b9870857c1812bbce79351b8f8ce7775f",
             .about = words::soundPacks::phaziteSoundsAbout,
             .id = "phazite-sounds",
             .maker = appName,
             .licence = "CC0-1.0",
             .licenceUrl = juce::URL ("https://github.com/august-byrne/phazite-sounds/blob/main/LICENSE.txt"),
             .topFolder = "Phazite Sounds",               // not user text: the folder in its zip
             .licenceFile = "Phazite Sounds/LICENSE.txt", // not user text: a path in its zip
             .programs = {},
             .instrumentFolders = {},
             .catalogued = false };
}

SoundPack::Release SoundPack::getGrandPianoRelease()
{
    // Phazite-Grand-Piano-1.zip, which phazite_soundkit --zip makes from the pack the phazite-sounds repository's recipe
    // makes (its README, "The Grand Piano"), released at its tag grand-piano-v1.
    return { .name = phazitePackNames[1],
             .version = "1",
             .zip = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/download/grand-piano-v1/Phazite-Grand-Piano-1.zip"),
             .page = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/tag/grand-piano-v1"),
             .size = 76886189,
             .sha256 = "7054eb72925ebba09f2c5995bca9be251a5dfae6a7e72297c3c67578c0fb86fe",
             .about = words::soundPacks::grandPianoAbout,
             .id = "phazite-grand-piano",
             .maker = appName,
             .licence = "CC0-1.0",
             .licenceUrl = juce::URL ("https://github.com/august-byrne/phazite-sounds/blob/main/LICENSE.txt"),
             .topFolder = "Phazite Grand Piano", // not user text: the folder in its zip
             .licenceFile = {},
             .programs = { "Phazite Grand Piano/Grand Piano.sfz" },  // not user text: a path in its zip
             .instrumentFolders = { "Phazite Grand Piano/Samples" }, // not user text: a folder in its zip
             .catalogued = false };
}

std::vector<SoundPack::Release> SoundPack::getPinnedReleases()
{
    return { getPinnedRelease(), getGrandPianoRelease() };
}

//==============================================================================
// What a run stopped by force left in the packs' work folder, thrown away as Phazite starts, on a thread of its own (a pack
// set aside goes to the recycle bin, which takes a while); a job that begins meanwhile waits for it.
struct SoundPacks::Tidy : public juce::Thread
{
    explicit Tidy (const SoundPacks& p)
        : juce::Thread ("Phazite sound packs' tidy"),
          owner (p)
    {
    }

    ~Tidy() override
    {
        signalThreadShouldExit();
        stopThread (-1); // it stops between two files: never ended by force
    }

    void run() override
    {
        const auto& given = owner.discard;
        tidyIfUnused (
            SoundPack::getWorkFolderOf (owner.folder), [&given] (const juce::File& left)
            { return given != nullptr ? given (left) : left.moveToTrash(); }, [this] { return threadShouldExit(); });
    }

    const SoundPacks& owner;
};

SoundPacks::SoundPacks (juce::File packsFolder, std::vector<SoundPack::Release> releases, Download::Opener open, SoundPack::Discard d)
    : folder (std::move (packsFolder)),
      opener (std::move (open)),
      discard (std::move (d))
{
    tidy = std::make_unique<Tidy> (*this);
    tidy->startThread();

    for (auto& release : releases)
        add (std::move (release));
}

SoundPacks::~SoundPacks()
{
    tidy = nullptr; // first, stopped between two files: a job that begins waits for it
    packs.clear();
}

void SoundPacks::setInUse (SoundPack::InUse asked)
{
    inUse = std::move (asked);

    for (const auto& pack : packs)
        pack->setInUse (inUse);
}

std::vector<SoundPack::Release> SoundPacks::getCatalogueReleases (const Catalogue& catalogue)
{
    std::vector<SoundPack::Release> releases;

    for (const auto& entry : catalogue.entries)
        if (auto release = SoundPack::Release::fromCatalogue (entry))
            releases.push_back (std::move (*release));

    return releases;
}

SoundPack* SoundPacks::find (const juce::String& name) const
{
    for (const auto& pack : packs)
        if (pack->getRelease().name == name)
            return pack.get();

    return nullptr;
}

juce::Array<juce::File> SoundPacks::getOtherFolders() const
{
    juce::Array<juce::File> folders;

    for (size_t i = 1; i < packs.size(); ++i)
        folders.add (packs[i]->getFolder());

    return folders;
}

SoundPack& SoundPacks::add (SoundPack::Release release)
{
    if (auto* there = find (release.name))
        return *there;

    packs.push_back (std::make_unique<SoundPack> (folder, std::move (release), opener, discard));
    auto& added = *packs.back();
    added.setInUse (inUse);
    listeners.call ([&added] (Listener& l) { l.soundPackAdded (added); });
    return added;
}

juce::File SoundPack::getDefaultPacksFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (appName).getChildFile ("Packs");
}

juce::File SoundPack::getWorkFolderOf (const juce::File& packsFolder)
{
    return packsFolder.getSiblingFile (packsFolder.getFileName() + " (work)"); // not user text: a folder's name
}

SoundPackWatch::SoundPackWatch (const SoundPack& p)
    : pack (p),
      work (p.getState(), p.getWorkNumber())
{
    if (work.first != SoundPack::State::notInstalled) // for which the pack asked the disk
        installed = p.getInstalled().value_or (SoundPack::Record()).sha256;
}

bool SoundPackWatch::haveFilesChanged()
{
    const std::pair now (pack.getState(), pack.getWorkNumber());

    if (pack.isBusy() || now == work)
        return false;

    work = now;
    const auto before = std::exchange (installed, pack.getInstalled().value_or (SoundPack::Record()).sha256);

    // The release's own zip installed: its files are new ones, even if the same were there before, whose folder may have gone
    // meanwhile, deleted by hand.
    return installed != before || (now.first == SoundPack::State::installed && installed == pack.getRelease().sha256);
}

SoundPack::SoundPack (juce::File packsFolder, Release r, Download::Opener open, Discard d)
    : packs (std::move (packsFolder)),
      release (std::move (r)),
      opener (std::move (open)),
      discard (std::move (d))
{
    state = getRestingState();
}

SoundPack::~SoundPack()
{
    job = nullptr; // before the change messages it sends can't go anywhere
}

juce::String SoundPack::getTitle() const
{
    return release.name + " " + release.version;
}

bool SoundPack::isRelease (const juce::File& zip, const std::function<bool()>& shouldStop) const
{
    if (zip.getSize() != release.size)
        return false;

    juce::FileInputStream file (zip);

    if (! file.openedOk())
        return false;

    // Read in large blocks, and stopped between them when asked (Cancel, or Phazite quitting); the first look at whether to
    // stop is the tests' moment to act as it checks.
    std::function<void (const std::function<bool()>&)> hook;

    {
        const juce::ScopedLock sl (lock);
        hook = beforeChecking;
    }

    auto asked = false;
    juce::BufferedInputStream buffered (file, 1 << 16);
    StoppingStream stopping (buffered,
                             [&]
                             {
                                 if (! std::exchange (asked, true) && hook != nullptr)
                                     hook (shouldStop);

                                 return shouldStop();
                             });
    const auto sha256 = juce::SHA256 (stopping, -1).toHexString();
    return ! shouldStop() && sha256 == release.sha256;
}

SoundPack::State SoundPack::getState() const
{
    const juce::ScopedLock sl (lock);
    return state;
}

SoundPack::State SoundPack::getRestingState() const
{
    return isInstalled() ? State::installed : State::notInstalled;
}

std::optional<SoundPack::Record> SoundPack::getInstalled() const
{
    auto record = readRecord (getFolder());
    return record.has_value() && record->id == release.id ? std::move (record) : std::nullopt;
}

bool SoundPack::hasUpdate() const
{
    const auto record = getInstalled();
    return record.has_value() && record->sha256 != release.sha256;
}

double SoundPack::getProgress() const
{
    const juce::ScopedLock sl (lock);
    return progress;
}

juce::String SoundPack::getError() const
{
    const juce::ScopedLock sl (lock);
    return error;
}

void SoundPack::update (State newState, double newProgress, const juce::String& newError)
{
    {
        const juce::ScopedLock sl (lock);
        state = newState;
        progress = newProgress;
        error = newError;
    }

    sendChangeMessage(); // to the message thread
}

void SoundPack::setBeforeUnpacking (std::function<void (const std::function<bool()>&)> hook)
{
    const juce::ScopedLock sl (lock);
    beforeUnpacking = std::move (hook);
}

void SoundPack::setBeforeChecking (std::function<void (const std::function<bool()>&)> hook)
{
    const juce::ScopedLock sl (lock);
    beforeChecking = std::move (hook);
}

void SoundPack::setBeforeMovingAgain (std::function<void (int)> hook)
{
    const juce::ScopedLock sl (lock);
    beforeMovingAgain = std::move (hook);
}

void SoundPack::setInUse (InUse asked)
{
    inUse = std::move (asked);
}

bool SoundPack::canDownload() const
{
    return opener != nullptr || Download::canUseWeb();
}

void SoundPack::download()
{
    if (! canDownload() && ! release.zip.isLocalFile())
    {
        update (State::failed, 0.0, words::soundPacks::cantDownload (release.zip.getFileName()));
        return;
    }

    start (Task::install, {});
}

void SoundPack::installFromFile (const juce::File& zip)
{
    start (Task::install, zip);
}

void SoundPack::remove()
{
    if (isBusy())
        return;

    // Never while the open project plays it (a sampler names one of its programs), whether its recordings are read whole,
    // which no file's being open shows, or from disk: it says so, and nothing changes. A program that holds one of its
    // files open stops it too, on Windows (removeFolder()).
    if (inUse != nullptr && inUse (release.name))
    {
        update (State::failed, 0.0, words::soundPacks::usedByProject (release.name));
        return;
    }

    start (Task::remove, {});
}

bool SoundPack::isBusy() const
{
    const auto now = getState();
    return now == State::downloading || now == State::installing || now == State::removing;
}

void SoundPack::start (Task task, const juce::File& zip)
{
    if (isBusy())
        return;

    job = nullptr; // the last one, which has finished
    ++workNumber;
    update (task == Task::remove ? State::removing : zip == juce::File() ? State::downloading : State::installing, 0.0);
    job = std::make_unique<Job> (*this, task, zip);
    job->startThread();
}

void SoundPack::cancel()
{
    if (const auto now = getState(); job != nullptr && (now == State::downloading || now == State::installing))
        job->cancel();
}

bool SoundPack::throwAway (const juce::File& old) const
{
    if (! old.exists())
        return true;

    if (isLinkElsewhere (old))
        return old.deleteFile(); // the link alone: what it leads to isn't Phazite's

    return discard != nullptr ? discard (old) : old.moveToTrash();
}

juce::Result SoundPack::install (const juce::File& zip, const std::function<bool()>& shouldStop)
{
    update (State::installing, 1.0);
    const auto work = getWorkFolderOf (packs);
    const auto target = getFolder();

    if (isLinkElsewhere (target))
        return juce::Result::fail (words::soundPacks::linked (release.name, target.getFullPathName()));

    // Unpacked in the work folder, where no listing looks, then moved where it goes, on the same volume, so that the pack is
    // either all there or not at all; what an unpacking that didn't finish left there goes first.
    const auto staging = work.getChildFile (release.name + installingSuffix);
    staging.deleteRecursively();

    // The first look at whether to stop is the tests' moment to act as it unpacks.
    std::function<void (const std::function<bool()>&)> hook;

    {
        const juce::ScopedLock sl (lock);
        hook = beforeUnpacking;
    }

    auto asked = false;
    const std::function<bool()> stopUnpacking = [&]
    {
        if (! asked && hook != nullptr)
        {
            asked = true;
            hook (shouldStop);
        }

        return shouldStop();
    };

    auto unpacked = juce::Result::ok();

    {
        juce::ZipFile archive (zip);
        unpacked = unpackArchive (archive, release.toArchive(), staging, stopUnpacking, UnpackLimits::forPacks());
    }

    if (shouldStop())
    {
        staging.deleteRecursively();
        return juce::Result::ok(); // cancelled
    }

    if (unpacked.failed())
    {
        staging.deleteRecursively();
        return juce::Result::fail (words::unpack::couldntUnpack (release.name, unpacked.getErrorMessage()));
    }

    if (! writeRecord (staging, makeRecord (release)))
    {
        staging.deleteRecursively();
        return juce::Result::fail (words::soundPacks::notWritten (staging.getChildFile (recordFileName).getFullPathName()));
    }

    // A folder there already (an update, what is left of one, or a pack without Phazite's record of it) goes aside first,
    // whole, into the work folder.
    const auto old = work.getNonexistentChildFile (release.name + removingSuffix, {}, true);
    const auto isAside = target.exists() && moveAside (old, shouldStop);

    if (! isAside && shouldStop())
    {
        staging.deleteRecursively();
        return juce::Result::ok(); // cancelled
    }

    if (! isAside && target.exists())
    {
        staging.deleteRecursively();
        return juce::Result::fail (words::soundPacks::inUse (release.name));
    }

    // From here on it finishes, whatever is asked: the new folder in place, or the one before back in it.
    const std::function<bool()> never = [] { return false; };

    if (! tryMoving ([&] { return staging.moveFileTo (target); }, never))
    {
        if (isAside)
            tryMoving ([&] { return old.moveFileTo (target); }, never);

        staging.deleteRecursively();
        return juce::Result::fail (words::downloads::couldntPut (release.name, packs.getFullPathName()));
    }

    // What was there is sent to the recycle bin (Phazite deletes none of it itself); where the bin refuses, it stays whole in
    // the work folder, which the row names. Phazite quitting, it stays there for the next start to throw away: a move to the bin, once
    // begun, can't be stopped, and takes longer the more files the folder holds.
    if (shouldStop())
        return juce::Result::ok();

    if (! throwAway (old))
        return juce::Result::fail (words::soundPacks::oldKept (release.name, old.getFullPathName()));

    return juce::Result::ok();
}

juce::Result SoundPack::removeFolder (const std::function<bool()>& shouldStop)
{
    const auto target = getFolder();

    if (isLinkElsewhere (target))
        return juce::Result::fail (words::soundPacks::linked (release.name, target.getFullPathName()));

    if (! target.exists())
        return juce::Result::ok();

    // Aside first, whole, into the work folder, or not at all; then to the recycle bin, or back where it was. Phazite
    // quitting, it stays aside for the next start to throw away (install() says why).
    const auto old = getWorkFolderOf (packs).getNonexistentChildFile (release.name + removingSuffix, {}, true);

    if (! moveAside (old, shouldStop))
        return juce::Result::fail (words::soundPacks::inUse (release.name));

    if (shouldStop())
        return juce::Result::ok();

    if (! throwAway (old))
    {
        tryMoving ([&] { return old.moveFileTo (target); }, [] { return false; });
        return juce::Result::fail (words::soundPacks::notRemoved (release.name));
    }

    return juce::Result::ok();
}

bool SoundPack::tryMoving (const std::function<bool()>& move, const std::function<bool()>& shouldStop) const
{
    // On Windows no folder moves while one of its files is open, as one often is for a moment: that of a sound just heard
    // (player/engine/Preview.cpp), one whose waveform the browser shows, which JUCE keeps open for three seconds after it drew
    // it last, and a new one, which a virus scanner reads.
    constexpr juce::uint32 tryingMilliseconds = 5000;
    constexpr int betweenTries = 50;
    std::function<void (int)> hook;

    {
        const juce::ScopedLock sl (lock);
        hook = beforeMovingAgain;
    }

    const auto start = juce::Time::getMillisecondCounter();

    for (int tries = 1; ! move(); ++tries)
    {
        if (shouldStop() || juce::Time::getMillisecondCounter() - start >= tryingMilliseconds)
            return false;

        if (hook != nullptr)
            hook (tries);

        juce::Thread::sleep (betweenTries);
    }

    return true;
}

bool SoundPack::moveAside (const juce::File& to, const std::function<bool()>& shouldStop) const
{
    // Not while a project plays its recordings, nor another program has one open (on Windows): each of its files is opened to
    // find that out, which stops between two of them when asked.
    const auto folder = getFolder();
    return tryMoving ([&] { return ! holdsFileOpen (folder, shouldStop) && ! shouldStop() && folder.moveFileTo (to); }, shouldStop);
}
} // namespace phazite
