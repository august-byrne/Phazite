// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CatalogueInstalls.h"
#include "model/base/Json.h"
#include "model/base/WholeFile.h"
#include "model/engine/AppInfo.h"
#include "model/plugins/PluginFiles.h"

#include <atomic>
#include <set>
#include <utility>

#include <PhaziteText/services.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace phazite
{
namespace said = ::phazite::text::services; // the strings table's (the words below are still this file's own)

namespace
{
    constexpr const char* installedFileName = "installed.json";
    constexpr const char* installingSuffix = " (installing)"; // in the work folder: an unpacking
    constexpr const char* removingSuffix = " (removing)";     // in the work folder: a copy set aside, to be thrown away
    constexpr juce::int64 maxInstalledBytes = 64 * 1024;
    constexpr int copyBlock = 64 * 1024;

    // The words the row shows that say more than what failed.
    namespace words
    {
        constexpr const char* inUse = "Phazite or another program has one of its files open: close the projects that use it and "
                                      "any window on its folder, and try again.";
    } // namespace words

    juce::String lastPart (const juce::String& path)
    {
        return path.fromLastOccurrenceOf ("/", false, false);
    }

    bool hasControl (const juce::String& text)
    {
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
            if (const auto c = p.getAndAdvance(); c < 0x20 || c == 0x7f)
                return true;

        return false;
    }

    // An entry of the zip to write, and where in the folder it goes (its parts joined with "/").
    struct Taken
    {
        int index = 0;
        juce::String to {};
    };

    // An entry's name as a path from where the zip is unpacked, '\' a separator: walked, or why it is refused. A folder's
    // name ends in a separator.
    juce::Result walkEntryName (const juce::String& raw, juce::String& walked, bool& isFolder)
    {
        const auto name = raw.replaceCharacter ('\\', '/');
        const auto quoted = "\"" + raw.substring (0, 200) + "\"";

        if (name.isEmpty() || hasControl (name))
            return juce::Result::fail ("a file in it has no name, or one with a control character");

        if (name.startsWithChar ('/') || name.containsChar (':'))
            return juce::Result::fail (quoted + " in it is a full path, or names a drive or a stream");

        const auto path = walkPathWithin (name);

        if (! path.has_value())
            return juce::Result::fail (quoted + " in it leads outside the folder it is unpacked into");

        for (const auto& part : juce::StringArray::fromTokens (*path, "/", {}))
            if (isReservedFileName (part) || part.endsWithChar ('.') || part.endsWithChar (' '))
                return juce::Result::fail (quoted + " in it has a name Windows keeps for a device, or ends in a dot or a space");

        walked = *path;
        isFolder = name.endsWithChar ('/');
        return juce::Result::ok();
    }

    // What of the zip is written and where, every name judged first; nothing written.
    juce::Result planUnpack (juce::ZipFile& zip, const CatalogueArchive& archive, const UnpackLimits& limits, std::vector<Taken>& taken)
    {
        if (zip.getNumEntries() > limits.maxEntries)
            return juce::Result::fail ("it holds more than " + juce::String (limits.maxEntries) + " files");

        // What it must hold: a plug-in archive's plug-ins (each a file or a folder of files); a sound pack's top folder (a
        // folder with a file in it) and its programs.
        const auto isPack = archive.isPack();
        const auto top = archive.topFolder.isEmpty() ? juce::String() : archive.topFolder + "/";
        auto wanted = archive.plugins;

        if (isPack)
        {
            if (archive.topFolder.isNotEmpty())
                wanted.add (archive.topFolder);

            wanted.addArray (archive.programs);
        }

        std::set<juce::String> names; // each file's, in lower case: Windows takes two that differ by case for one
        std::vector<bool> found ((size_t) wanted.size(), false);
        auto licenceFound = archive.licenceFile.isEmpty();
        juce::int64 declared = 0;

        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            const auto* entry = zip.getEntry (i);

            if (entry == nullptr)
                return juce::Result::fail ("it can't be read");

            if (entry->isSymbolicLink)
                return juce::Result::fail ("\"" + entry->filename.substring (0, 200) + "\" in it is a link, which Phazite never unpacks");

            juce::String walked;
            auto isFolder = false;

            if (const auto named = walkEntryName (entry->filename, walked, isFolder); named.failed())
                return named;

            if (isFolder || walked.isEmpty())
                continue; // folders are made as their files are written

            if (! names.insert (walked.toLowerCase()).second)
                return juce::Result::fail ("it holds two files named \"" + walked.substring (0, 200) + "\"");

            juce::String to;

            for (int p = 0; p < wanted.size(); ++p)
            {
                const auto& each = wanted[p];

                if (walked == each || walked.startsWith (each + "/"))
                {
                    if (! isPack)
                        to = lastPart (each) + walked.substring (each.length());

                    found[(size_t) p] = true;
                }
            }

            // A sound pack's every file under its top folder, where it is there.
            if (isPack && walked.startsWith (top))
                to = walked.substring (top.length());

            if (archive.licenceFile.isNotEmpty() && walked == archive.licenceFile)
            {
                if (! isPack)
                    to = lastPart (walked);

                licenceFound = true;
            }

            if (to.isEmpty())
                continue; // never written: what else the archive holds (a program, an installer, other formats)

            if (to.equalsIgnoreCase (installedFileName))
                return juce::Result::fail ("it would write over what says what is installed");

            taken.push_back ({ .index = i, .to = to });
            declared += juce::jmax (juce::int64 { 0 }, entry->uncompressedSize);
        }

        for (int p = 0; p < wanted.size(); ++p)
            if (! found[(size_t) p])
                return juce::Result::fail ("it doesn't hold " + wanted[p]);

        if (! licenceFound)
            return juce::Result::fail ("it doesn't hold " + archive.licenceFile);

        if (declared > limits.maxBytes)
            return juce::Result::fail ("what Phazite would take from it is larger than "
                                       + juce::File::descriptionOfSizeInBytes (limits.maxBytes));

        return juce::Result::ok();
    }

    // Copies an entry's bytes, no more than it says it holds and no more than the bytes left of the limit, a block at a time.
    juce::Result copyEntry (juce::InputStream& in, juce::OutputStream& out, juce::int64 size, const juce::String& name,
                            juce::int64& written, const UnpackLimits& limits, const std::function<bool()>& shouldStop)
    {
        juce::HeapBlock<char> block ((size_t) copyBlock);
        auto left = size;

        while (left > 0)
        {
            if (shouldStop != nullptr && shouldStop())
                return juce::Result::fail ("it was stopped");

            const auto read = in.read (block, (int) juce::jmin ((juce::int64) copyBlock, left));

            if (read <= 0)
                return juce::Result::fail ("\"" + name + "\" in it is cut short");

            if (written + read > limits.maxBytes)
                return juce::Result::fail ("it holds more than " + juce::File::descriptionOfSizeInBytes (limits.maxBytes));

            if (! out.write (block, (size_t) read))
                return juce::Result::fail ("Phazite couldn't write \"" + name + "\"");

            written += read;
            left -= read;
        }

        if (char extra = 0; in.read (&extra, 1) > 0)
            return juce::Result::fail ("\"" + name + "\" in it holds more than the archive says");

        return juce::Result::ok();
    }

    juce::var describeInstalled (const PluginInstalls::Installed& installed)
    {
        auto object = std::make_unique<juce::DynamicObject>();
        object->setProperty ("id", installed.id);
        object->setProperty ("version", installed.version);
        object->setProperty ("sha256", installed.sha256);
        juce::Array<juce::var> plugins;

        for (const auto& plugin : installed.plugins)
            plugins.add (plugin);

        object->setProperty ("plugins", plugins);
        return juce::var (object.release());
    }

    // Why a download didn't arrive, in the words the user reads (as a sound pack's).
    juce::String describeDownload (const Download::Result& got, const CatalogueEntry& entry, const juce::File& folder)
    {
        const auto domain = got.address.getDomain();

        switch (got.problem)
        {
            case Download::Problem::noFile:
                return said::downloads::noFile (got.address.getLocalFile().getFullPathName());
            case Download::Problem::notHttps:
                return "Phazite downloads over HTTPS only, and " + got.address.toString (false) + " isn't.";
            case Download::Problem::noConnection:
                return said::downloads::noConnection (domain);
            case Download::Problem::refusedRedirect:
                return said::downloads::refusedRedirect (domain);
            case Download::Problem::badStatus:
                return domain + " answered " + juce::String (got.status) + " instead of sending " + entry.name
                       + ". Try again later, or open its page.";
            case Download::Problem::tooLarge:
                return "The download was larger than " + entry.name + ", so Phazite stopped it.";
            case Download::Problem::cannotWrite:
                return said::downloads::cannotWrite (folder.getFullPathName());
            case Download::Problem::none:
            case Download::Problem::cancelled:
                break;
        }

        return {};
    }

    // What the look for files held open found.
    enum class Held
    {
        none,
        held,
        stopped // asked to stop as it looked: it moves nothing
    };

    // Whether a program holds a file in the folder: on Windows, a plug-in a helper has loaded, whose folder Windows still
    // lets move (to the recycle bin too) but whose file it won't delete or change, so that a removal would leave it behind,
    // or the helper playing what is gone; or a virus scanner, or a window on the folder. Asked of each file by opening it to
    // write, which a loaded plug-in's file refuses; nothing is written. The folder's own files alone: a link to another
    // place inside it (a junction, a symbolic link) is never followed, and a reparse point is opened as itself (a cloud
    // file's placeholder isn't fetched). Elsewhere a loaded file can go, and the helper keeps what it loaded: none is held.
    Held findHeld (const juce::File& folder, const std::function<bool()>& shouldStop)
    {
#if JUCE_WINDOWS
        for (const auto& each : folder.findChildFiles (juce::File::findFilesAndDirectories, false, "*", juce::File::FollowSymlinks::no))
        {
            if (shouldStop != nullptr && shouldStop())
                return Held::stopped;

            if (isLinkElsewhere (each))
                continue;

            if (each.isDirectory())
            {
                if (const auto inside = findHeld (each, shouldStop); inside != Held::none)
                    return inside;

                continue;
            }

            const auto handle = CreateFileW (each.getFullPathName().toWideCharPointer(), GENERIC_WRITE,
                                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);

            if (handle == INVALID_HANDLE_VALUE)
            {
                if (const auto why = GetLastError(); why == ERROR_SHARING_VIOLATION || why == ERROR_LOCK_VIOLATION)
                    return Held::held;
            }
            else
            {
                CloseHandle (handle);
            }
        }
#else
        juce::ignoreUnused (folder, shouldStop);
#endif

        return Held::none;
    }

    // Why nothing of an entry moved: one of its files is held open.
    juce::String describeHeld (const juce::String& verb, const juce::String& name)
    {
        return "Phazite couldn't " + verb + " " + name + ". " + words::inUse;
    }

    // An entry's folder that is a link to another place (a junction or a symbolic link another program made), which Remove
    // and Update never follow.
    juce::String describeLink (const juce::String& name, const juce::File& target)
    {
        return "Phazite didn't change " + name + ": its folder " + target.getFullPathName()
               + " is a link to another place, which Phazite never follows. Remove the link by hand.";
    }
} // namespace

//==============================================================================
juce::Result checkArchive (juce::ZipFile& zip, const CatalogueArchive& archive, UnpackLimits limits)
{
    std::vector<Taken> taken;
    return planUnpack (zip, archive, limits, taken);
}

juce::Result unpackArchive (juce::ZipFile& zip, const CatalogueArchive& archive, const juce::File& into,
                            const std::function<bool()>& shouldStop, UnpackLimits limits)
{
    std::vector<Taken> taken;

    if (const auto planned = planUnpack (zip, archive, limits, taken); planned.failed())
        return planned;

    juce::int64 written = 0;

    for (const auto& each : taken)
    {
        const auto* entry = zip.getEntry (each.index);
        const auto target = into.getChildFile (each.to);

        // Within the folder, and new there: a file of one name as another's folder can't be both.
        if (entry == nullptr || ! target.isAChildOf (into) || target.exists())
            return juce::Result::fail ("\"" + each.to + "\" can't be unpacked where it goes");

        if (! target.getParentDirectory().createDirectory())
            return juce::Result::fail ("Phazite couldn't make the folder " + target.getParentDirectory().getFullPathName());

        const std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (each.index));

        if (in == nullptr)
            return juce::Result::fail ("\"" + each.to + "\" in it can't be read");

        juce::FileOutputStream out (target);

        if (out.failedToOpen())
            return juce::Result::fail ("Phazite couldn't write " + target.getFullPathName());

        if (const auto copied = copyEntry (*in, out, entry->uncompressedSize, each.to, written, limits, shouldStop); copied.failed())
            return copied;

        out.flush();

        if (out.getStatus().failed())
            return juce::Result::fail ("Phazite couldn't write " + target.getFullPathName() + ": " + out.getStatus().getErrorMessage());
    }

    return juce::Result::ok();
}

//==============================================================================
// Throws away what a run stopped by force left in the work folder, as Phazite starts, off the message thread.
struct PluginInstalls::Tidy : public juce::Thread
{
    explicit Tidy (const PluginInstalls& p)
        : juce::Thread ("Phazite plug-in installs' tidy"),
          owner (p)
    {
    }

    ~Tidy() override { stopThread (-1); } // it ends by itself: never ended by force

    void run() override { owner.tidyWork(); }

    const PluginInstalls& owner;
};

//==============================================================================
bool isLinkElsewhere (const juce::File& file)
{
#if JUCE_WINDOWS
    // The entry itself, never what it leads to: its attributes, and a reparse point's tag, which FindFirstFile() gives in
    // dwReserved0. A cloud file's placeholder is a reparse point of another tag, and the folder or file itself. JUCE
    // workaround W70 (docs/juce-workarounds.md).
    WIN32_FIND_DATAW found {};
    const auto search =
        FindFirstFileExW (file.getFullPathName().toWideCharPointer(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, 0);

    if (search == INVALID_HANDLE_VALUE)
        return false;

    FindClose (search);
    return (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
           && (found.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || found.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
#else
    return file.isSymbolicLink();
#endif
}

bool holdsFileOpen (const juce::File& folder, const std::function<bool()>& shouldStop)
{
    return findHeld (folder, shouldStop) == Held::held;
}

//==============================================================================
// Downloads an entry's archive and installs it, or removes an entry, then has the plug-in scan follow.
struct PluginInstalls::Job : public juce::Thread
{
    Job (PluginInstalls& p, Work w, CatalogueEntry e)
        : juce::Thread ("Phazite plug-in install"),
          owner (p),
          work (w),
          entry (std::move (e))
    {
        if (owner.engine != nullptr)
            scan = std::make_unique<PluginFileScan> (*owner.engine);
    }

    ~Job() override
    {
        quitting = true; // what it has put in place stays, unscanned; what it hasn't goes
        cancel();

        if (scan != nullptr)
            scan->cancel(); // a helper scanning ends at once

        stopThread (-1); // its read cancelled: never ended by force, which can leave a lock it held held for ever
    }

    void cancel()
    {
        signalThreadShouldExit();
        download.cancel(); // stops a read that waits for the network
    }

    void run() override
    {
        // The start's tidy first, which ends by itself; then this job's own, of what came since.
        if (owner.tidy != nullptr)
            owner.tidy->waitForThreadToExit (-1);

        owner.tidyWork();

        if (work == Work::removing)
        {
            owner.finish (owner.removeFolder (entry.id, entry.name, [this] { return threadShouldExit(); }));
            return;
        }

        const auto* archive = entry.findArchive (owner.platform);

        if (archive == nullptr)
        {
            owner.finish (juce::Result::fail (entry.name + " has no download for this computer."));
            return;
        }

        for (const auto& made : { owner.folder, owner.workFolder })
        {
            if (! made.createDirectory())
            {
                owner.finish (juce::Result::fail (said::downloads::couldntMakeFolder (made.getFullPathName())));
                return;
            }
        }

        // Never more than the archive, whatever the server sends; byte for byte the archive, or nothing.
        auto got = download.fetch (archive->url, owner.workFolder.getChildFile (entry.id + ".zip"),
                                   { .maxSize = archive->size,
                                     .expectedSize = archive->size,
                                     .onProgress = [this] (double done) { owner.update (Work::downloading, done); },
                                     .open = owner.open != nullptr ? owner.open : Download::Opener (Download::openWeb) });

        if (threadShouldExit())
        {
            got.file = nullptr;
            owner.finish (juce::Result::ok()); // cancelled: nothing was installed, and nothing is wrong
            return;
        }

        auto result = juce::Result::ok();
        juce::String note;

        if (! got.arrived())
            result = juce::Result::fail (describeDownload (got, entry, owner.workFolder));
        else if (got.size != archive->size)
            result = juce::Result::fail (said::downloads::stoppedEarly);
        else if (got.sha256 != archive->sha256)
            result = juce::Result::fail ("The download was damaged. Try again.");
        else
        {
            if (owner.hooks.downloaded != nullptr)
                owner.hooks.downloaded();

            result = owner.place (entry, *archive, got.file->getFile(), [this] { return threadShouldExit(); }, note);
        }

        got.file = nullptr; // the zip goes before the plug-ins are said to be installed

        // A stop that came once the download had arrived, before the plug-ins were put in place, is a cancel too: place()
        // took nothing in, and nothing is wrong.
        if (result.failed() && threadShouldExit())
        {
            owner.finish (juce::Result::ok());
            return;
        }

        if (result.wasOk() && scan != nullptr && ! quitting)
        {
            if (owner.hooks.scanning != nullptr)
                owner.hooks.scanning();

            if (! quitting)
            {
                // Forgotten first: an update's plug-ins may be other files than the version before's.
                forgetPluginsIn (*owner.engine, owner.getFolderOf (entry.id));
                juce::StringArray files;

                if (const auto record = readInstalled (owner.getFolderOf (entry.id)))
                    for (const auto& plugin : record->plugins)
                        files.add (owner.getFolderOf (entry.id).getChildFile (plugin).getFullPathName());

                scan->scan (files);
            }
        }

        owner.finish (result.wasOk() && note.isNotEmpty() ? juce::Result::fail (note) : result);
    }

    PluginInstalls& owner;
    const Work work;
    const CatalogueEntry entry;
    Download download;
    std::unique_ptr<PluginFileScan> scan; // none without an engine
    std::atomic<bool> quitting { false }; // as this is destroyed: Phazite quits, or the installs go
};

//==============================================================================
juce::File PluginInstalls::getDefaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (appName).getChildFile ("Plug-ins");
}

bool PluginInstalls::deleteInstead (const juce::File& folderToGo)
{
    return folderToGo.deleteRecursively();
}

PluginInstalls::PluginInstalls (Options options)
    : folder (options.folder),
      workFolder (options.workFolder != juce::File() ? options.workFolder
                                                     : options.folder.getSiblingFile (options.folder.getFileName() + " (work)")),
      catalogue (std::move (options.catalogue)),
      platform (std::move (options.platform)),
      engine (options.engine),
      discard (std::move (options.discard)),
      open (std::move (options.open)),
      hooks (std::move (options.hooks))
{
    readAllInstalled();
    tidy = std::make_unique<Tidy> (*this);
    tidy->startThread();
}

PluginInstalls::~PluginInstalls()
{
    job = nullptr; // before the change messages it sends can't go anywhere
    tidy = nullptr;
}

std::optional<PluginInstalls::Installed> PluginInstalls::readInstalled (const juce::File& entryFolder)
{
    const auto file = entryFolder.getChildFile (installedFileName);

    if (! file.existsAsFile() || file.getSize() > maxInstalledBytes)
        return std::nullopt;

    const auto json = parseJson (file);
    const auto* object = json.getDynamicObject();

    if (object == nullptr)
        return std::nullopt;

    Installed read;
    const auto& id = object->getProperty ("id");
    const auto& version = object->getProperty ("version");
    const auto& sha = object->getProperty ("sha256");
    const auto* plugins = object->getProperty ("plugins").getArray();

    if (! id.isString() || id.toString() != entryFolder.getFileName() || ! isCatalogueId (id.toString()) || ! version.isString()
        || ! isCatalogueText (version.toString(), true) || ! sha.isString() || ! isSha256 (sha.toString()) || plugins == nullptr
        || plugins->isEmpty() || plugins->size() > maxCatalogueArchivePlugins)
        return std::nullopt;

    read.id = id.toString();
    read.version = version.toString();
    read.sha256 = sha.toString();

    for (const auto& plugin : *plugins)
    {
        // A name in the entry's folder, never a path out of it.
        const auto path = plugin.isString() ? readArchivePath (plugin.toString()) : std::nullopt;

        if (! path.has_value() || path->containsChar ('/') || ! path->endsWithIgnoreCase (".vst3"))
            return std::nullopt;

        read.plugins.add (*path);
    }

    return read;
}

void PluginInstalls::readAllInstalled()
{
    std::vector<Installed> found;

    for (const auto& entry : catalogue.entries)
        if (const auto each = readInstalled (getFolderOf (entry.id)))
            found.push_back (*each);

    const juce::ScopedLock sl (lock);
    installed = std::move (found);
}

std::optional<PluginInstalls::Installed> PluginInstalls::findInstalled (const juce::String& id) const
{
    const juce::ScopedLock sl (lock);

    for (const auto& each : installed)
        if (each.id == id)
            return each;

    return std::nullopt;
}

std::vector<PluginInstalls::Installed> PluginInstalls::getInstalled() const
{
    const juce::ScopedLock sl (lock);
    return installed;
}

PluginInstalls::Work PluginInstalls::getWork() const
{
    const juce::ScopedLock sl (lock);
    return work;
}

juce::String PluginInstalls::getWorkId() const
{
    const juce::ScopedLock sl (lock);
    return workId;
}

double PluginInstalls::getProgress() const
{
    const juce::ScopedLock sl (lock);
    return progress;
}

juce::String PluginInstalls::getError() const
{
    const juce::ScopedLock sl (lock);
    return error;
}

juce::String PluginInstalls::getErrorId() const
{
    const juce::ScopedLock sl (lock);
    return errorId;
}

bool PluginInstalls::hasInstalledThisSession() const
{
    const juce::ScopedLock sl (lock);
    return installedThisSession;
}

bool PluginInstalls::canInstall (const CatalogueEntry& entry) const
{
    return entry.kind == CatalogueEntry::Kind::plugin && entry.findArchive (platform) != nullptr;
}

void PluginInstalls::install (const CatalogueEntry& entry)
{
    if (! canInstall (entry))
        return;

    if (open == nullptr && ! Download::canUseWeb() && ! entry.findArchive (platform)->url.isLocalFile())
    {
        {
            const juce::ScopedLock sl (lock);
            error = "This build of Phazite can't download. Open " + entry.name + "'s page to download it.";
            errorId = entry.id;
        }

        sendChangeMessage();
        return;
    }

    start (Work::downloading, entry);
}

void PluginInstalls::remove (const juce::String& id)
{
    if (const auto* entry = catalogue.find (id))
        start (Work::removing, *entry);
}

void PluginInstalls::start (Work kind, const CatalogueEntry& entry)
{
    if (getWork() != Work::none)
        return;

    job = nullptr; // the last one, which has finished

    {
        const juce::ScopedLock sl (lock);
        work = kind;
        workId = entry.id;
        progress = 0.0;
        error = {};
        errorId = {};
        installedThisSession = installedThisSession || kind == Work::downloading;
    }

    sendChangeMessage();
    job = std::make_unique<Job> (*this, kind, entry);
    job->startThread();
}

void PluginInstalls::cancel()
{
    if (job != nullptr && getWork() == Work::downloading)
        job->cancel();
}

void PluginInstalls::update (Work newWork, double newProgress)
{
    {
        const juce::ScopedLock sl (lock);
        work = newWork;
        progress = newProgress;
    }

    sendChangeMessage(); // to the message thread
}

void PluginInstalls::finish (const juce::Result& result)
{
    readAllInstalled();

    {
        const juce::ScopedLock sl (lock);
        error = result.wasOk() ? juce::String() : result.getErrorMessage();
        errorId = result.wasOk() ? juce::String() : workId;
        work = Work::none;
        progress = 0.0;
    }

    sendChangeMessage();
}

juce::Result PluginInstalls::place (const CatalogueEntry& entry, const CatalogueArchive& archive, const juce::File& zipFile,
                                    const std::function<bool()>& shouldStop, juce::String& note)
{
    update (Work::installing, 1.0);
    const auto target = getFolderOf (entry.id);

    if (isLinkElsewhere (target))
        return juce::Result::fail (describeLink (entry.name, target));

    // Unpacked in the work folder, where no scan looks, then moved where it goes, on the same volume: the plug-ins are
    // either all there or not at all.
    const auto staging = workFolder.getNonexistentChildFile (entry.id + installingSuffix, {}, true);

    if (! staging.createDirectory())
        return juce::Result::fail (said::downloads::couldntMakeFolder (staging.getFullPathName()));

    auto unpacked = juce::Result::ok();

    {
        juce::ZipFile zip (zipFile);
        unpacked = unpackArchive (zip, archive, staging, shouldStop);
    }

    Installed installedNow { .id = entry.id, .version = entry.version, .sha256 = archive.sha256, .plugins = {} };

    for (const auto& plugin : archive.plugins)
        installedNow.plugins.add (lastPart (plugin));

    if (unpacked.wasOk())
        if (const auto json = juce::JSON::toString (describeInstalled (installedNow));
            writeWholeFile (staging.getChildFile (installedFileName), json.toRawUTF8(), json.getNumBytesAsUTF8()).failed())
            unpacked = juce::Result::fail ("Phazite couldn't write " + staging.getChildFile (installedFileName).getFullPathName());

    if (unpacked.wasOk() && hooks.unpacked != nullptr)
        hooks.unpacked();

    if (unpacked.wasOk() && shouldStop())
        unpacked = juce::Result::fail ("it was stopped");

    if (unpacked.failed())
    {
        staging.deleteRecursively();
        return juce::Result::fail ("Phazite didn't install " + entry.name + ": " + unpacked.getErrorMessage() + ".");
    }

    // What was installed before goes aside first, whole, into the work folder: nothing of a plug-in a helper has loaded
    // moves (on Windows), and then nothing changes.
    const auto old = workFolder.getNonexistentChildFile (entry.id + removingSuffix, {}, true);

    if (target.exists())
    {
        const auto held = findHeld (target, shouldStop);

        if (held != Held::none || ! target.moveFileTo (old))
        {
            staging.deleteRecursively();
            return juce::Result::fail (held == Held::stopped ? juce::String ("Phazite stopped before it replaced " + entry.name + ".")
                                                             : describeHeld ("replace", entry.name));
        }
    }

    if (! staging.moveFileTo (target))
    {
        if (old.exists())
            old.moveFileTo (target);

        staging.deleteRecursively();
        return juce::Result::fail ("Phazite couldn't put " + entry.name + " in " + folder.getFullPathName() + ".");
    }

    if (! throwAway (old))
        note = entry.name + " is installed, but the files of the version before couldn't go to the recycle bin: they are in "
               + old.getFullPathName() + ".";

    return juce::Result::ok();
}

bool PluginInstalls::throwAway (const juce::File& old) const
{
    if (! old.exists())
        return true;

    if (isLinkElsewhere (old))
        return old.deleteFile(); // the link alone: what it leads to isn't Phazite's

    return discard != nullptr ? discard (old) : old.moveToTrash();
}

juce::Result PluginInstalls::removeFolder (const juce::String& id, const juce::String& name, const std::function<bool()>& shouldStop)
{
    const auto target = getFolderOf (id);

    if (isLinkElsewhere (target))
        return juce::Result::fail (describeLink (name, target));

    if (! target.exists())
    {
        if (engine != nullptr)
            forgetPluginsIn (*engine, target); // gone by hand: what the scan knew of it goes too

        return juce::Result::ok();
    }

    if (! workFolder.createDirectory())
        return juce::Result::fail (said::downloads::couldntMakeFolder (workFolder.getFullPathName()));

    // Aside first, whole, into the work folder, or not at all: nothing of a plug-in a helper has loaded moves (on Windows).
    const auto old = workFolder.getNonexistentChildFile (id + removingSuffix, {}, true);

    if (const auto held = findHeld (target, shouldStop); held != Held::none || ! target.moveFileTo (old))
        return juce::Result::fail (held == Held::stopped ? juce::String ("Phazite stopped before it removed " + name + ".")
                                                         : describeHeld ("remove", name));

    if (engine != nullptr)
        forgetPluginsIn (*engine, target);

    if (! throwAway (old))
        return juce::Result::fail (name + " is removed, but its files couldn't go to the recycle bin: they are in " + old.getFullPathName()
                                   + ".");

    return juce::Result::ok();
}

void PluginInstalls::tidyWork() const
{
    if (isLinkElsewhere (workFolder))
        return; // what it leads to isn't Phazite's: nothing of it is thrown away

    for (const auto& left : workFolder.findChildFiles (juce::File::findFilesAndDirectories, false))
    {
        const auto name = left.getFileName();

        if (isLinkElsewhere (left))
            left.deleteFile(); // nothing Phazite makes there: the link alone goes, never what it leads to
        else if (name.contains (removingSuffix))
            throwAway (left); // to the recycle bin, or it stays whole
        else if (name.contains (installingSuffix) || name.endsWithIgnoreCase (".zip") || name.endsWithIgnoreCase (".part"))
            left.deleteRecursively();
    }
}
} // namespace phazite
