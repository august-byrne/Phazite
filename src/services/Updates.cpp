// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Updates.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "services/Download.h"

#include <juce_cryptography/juce_cryptography.h>

namespace phazite
{
namespace
{
    constexpr int maxUpdateFileSize = 64 * 1024; // an update file is a few hundred bytes

    // What an installer must be, which only Windows' builds download (the release's page has the others' downloads).
#if JUCE_WINDOWS
    constexpr juce::int64 maxInstallerSize = 1024LL * 1024LL * 1024; // Phazite's is tens of megabytes

    bool isSha256 (const juce::String& text)
    {
        return text.length() == 64 && text.containsOnly ("0123456789abcdef");
    }
#endif

    // A version's numbers, or none if it isn't a version: one to four numbers, with dots between them.
    std::optional<std::vector<int>> getNumbers (const juce::String& version)
    {
        juce::StringArray parts;
        parts.addTokens (version, ".", {});

        if (parts.isEmpty() || parts.size() > 4)
            return std::nullopt;

        std::vector<int> numbers;

        for (const auto& part : parts)
        {
            if (part.isEmpty() || part.length() > 6 || ! part.containsOnly ("0123456789"))
                return std::nullopt;

            numbers.push_back (part.getIntValue());
        }

        return numbers;
    }
} // namespace

//==============================================================================
// Reads the latest release's update file, or downloads a release's installer and checks it.
struct Updates::Job : public juce::Thread
{
    Job (Updates& u, std::optional<Release> toDownload)
        : juce::Thread ("Phazite updates"),
          owner (u),
          release (std::move (toDownload))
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
        if (release.has_value())
            downloadInstaller (*release);
        else
            checkLatest();
    }

    void checkLatest()
    {
        // Read in memory: a check writes nothing.
        const auto got = download.fetchToMemory (owner.source.updateFile, { .maxSize = maxUpdateFileSize });

        if (threadShouldExit())
        {
            owner.update (State::idle, 0.0); // cancelled
            return;
        }

        if (! got.arrived())
        {
            owner.update (State::failed, 0.0, describe (got));
            return;
        }

        juce::String why;
        const auto latest = parseUpdateFile (got.bytes.toString(), owner.source, why);

        if (! latest.has_value())
        {
            owner.update (State::failed, 0.0, "The latest release's update file " + why);
            return;
        }

        const auto newer = compareVersions (latest->version, owner.runningVersion) > 0;

        {
            const juce::ScopedLock sl (owner.lock);
            owner.latestVersion = latest->version;
            owner.available = newer ? latest : std::nullopt;
        }

        owner.update (newer ? State::available : State::upToDate, 0.0);
    }

    void downloadInstaller (const Release& r)
    {
        if (const auto made = owner.downloads.createDirectory(); made.failed())
        {
            owner.update (State::failed, 0.0, "Phazite couldn't make the folder " + owner.downloads.getFullPathName() + ".");
            return;
        }

        // Never more than the release says, whatever the server sends; byte for byte the installer it names, or nothing.
        const auto target = owner.getInstallerFile (r);
        target.deleteFile();
        auto got = download.fetch (
            r.installer, target,
            { .maxSize = r.size, .expectedSize = r.size, .onProgress = [this] (double done) { owner.update (State::downloading, done); } });

        if (threadShouldExit())
        {
            got.file = nullptr;
            owner.update (State::available, 0.0); // cancelled: the release is still there to download
            return;
        }

        juce::String failure;

        if (! got.arrived())
            failure = describe (got);
        else if (got.size != r.size)
            failure = "The download stopped before it finished. Check the internet connection and try again.";
        else if (got.sha256 != r.sha256)
            failure = "The download isn't the installer the release names: its SHA-256 differs, so Phazite deleted it. Try again, "
                      "or download it from the release's page.";
        else if (! got.file->overwriteTargetFileWithTemporary())
            failure = "Phazite couldn't put the installer in " + owner.downloads.getFullPathName() + ".";

        got.file = nullptr; // what didn't become the installer goes before anyone hears of it

        if (failure.isNotEmpty())
        {
            owner.update (State::failed, 0.0, failure);
            return;
        }

        owner.update (State::ready, 1.0);
    }

    // Why a download didn't arrive, in the words the user reads.
    juce::String describe (const Download::Result& got) const
    {
        const auto domain = got.address.getDomain();

        switch (got.problem)
        {
            case Download::Problem::noFile:
                return "There is no " + got.address.getLocalFile().getFullPathName() + ".";
            case Download::Problem::notHttps:
                return "Phazite asks for updates over HTTPS only, and " + got.address.toString (false) + " isn't.";
            case Download::Problem::noConnection:
                return "Phazite couldn't connect to " + domain + ". Check the internet connection and try again.";
            case Download::Problem::refusedRedirect:
                return domain + " sent Phazite somewhere it doesn't download from, so it stopped.";
            case Download::Problem::badStatus:
                return got.status == 404 ? "Phazite's releases on " + domain + " have no update file yet."
                                         : domain + " answered " + juce::String (got.status) + ". Try again later.";
            case Download::Problem::tooLarge:
                return "The download was larger than it should be, so Phazite stopped it.";
            case Download::Problem::cannotWrite:
                return "Phazite couldn't write to " + owner.downloads.getFullPathName() + ".";
            case Download::Problem::none:
            case Download::Problem::cancelled:
                break;
        }

        return {};
    }

    Updates& owner;
    const std::optional<Release> release; // the one to download, or none: check
    Download download;
};

//==============================================================================
Updates::Source Updates::getReleases()
{
    const auto releases = getSourceCodeAddress() + "/releases";
    return { .updateFile = juce::URL (releases + "/latest/download/phazite-update.json"),
             .installerPrefix = releases + "/download/",
             .releasesPage = juce::URL (releases) };
}

std::optional<Updates::Release> Updates::parseUpdateFile (const juce::String& json, const Source& from, juce::String& error)
{
    const auto parsed = parseJson (json);

    if (! parsed.isObject())
    {
        error = "isn't JSON.";
        return std::nullopt;
    }

    if (parsed["app"].toString() != appName)
    {
        error = "isn't Phazite's.";
        return std::nullopt;
    }

    Release release;
    release.version = parsed["version"].toString();

    if (! getNumbers (release.version).has_value())
    {
        error = "has no version.";
        return std::nullopt;
    }

    // Its page, if it is one of the releases'; otherwise the list of them.
    const auto notes = parsed["notes"].toString();
    release.notes = notes.startsWith (from.releasesPage.toString (false) + "/") ? juce::URL (notes) : from.releasesPage;

#if JUCE_WINDOWS
    const auto windows = parsed["windows"];

    if (! windows.isObject())
    {
        error = "has no installer for Windows.";
        return std::nullopt;
    }

    const auto installer = windows["installer"].toString();

    if (from.installerPrefix.isEmpty() || installer.length() <= from.installerPrefix.length()
        || ! installer.startsWith (from.installerPrefix) || installer.contains (".."))
    {
        error = "names an installer that isn't one of Phazite's releases.";
        return std::nullopt;
    }

    release.installer = juce::URL (installer);
    release.size = toWhole<juce::int64> (windows["size"]); // a download's: "1e300" is no size

    if (release.size <= 0 || release.size > maxInstallerSize)
    {
        error = "gives the installer no size.";
        return std::nullopt;
    }

    release.sha256 = windows["sha256"].toString().toLowerCase();

    if (! isSha256 (release.sha256))
    {
        error = "gives the installer no SHA-256.";
        return std::nullopt;
    }
#endif

    return release;
}

int Updates::compareVersions (const juce::String& a, const juce::String& b)
{
    const auto x = getNumbers (a), y = getNumbers (b);

    if (! x.has_value() || ! y.has_value())
        return (x.has_value() ? 1 : 0) - (y.has_value() ? 1 : 0);

    for (size_t i = 0; i < 4; ++i)
    {
        const auto p = i < x->size() ? (*x)[i] : 0, q = i < y->size() ? (*y)[i] : 0;

        if (p != q)
            return p < q ? -1 : 1;
    }

    return 0;
}

juce::String Updates::getInstallerArguments()
{
    // Inno Setup's: no questions, no restart, Phazite's helpers closed if any is left, and Phazite opened again once it is
    // installed (/relaunch=1, which also makes the installer wait for this Phazite to close: packaging/windows/Phazite.iss).
    return "/SILENT /SP- /NORESTART /CLOSEAPPLICATIONS /relaunch=1";
}

bool Updates::canCheck()
{
#if JUCE_LINUX && ! JUCE_USE_CURL
    return false; // JUCE's own sockets have no TLS
#else
    return true;
#endif
}

bool Updates::canCheckSource() const
{
    return canCheck() || source.updateFile.isLocalFile();
}

juce::File Updates::getDefaultDownloadsFolder()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::String (appName) + " Updates");
}

Updates::Updates (Settings& s, juce::File downloadsFolder, Source from, juce::String version)
    : settings (s),
      downloads (std::move (downloadsFolder)),
      source (std::move (from)),
      runningVersion (std::move (version))
{
}

Updates::~Updates()
{
    job = nullptr; // before the change messages it sends can't go anywhere
}

bool Updates::checksAtStart() const
{
    return settings.get (Settings::updateCheck);
}

void Updates::setChecksAtStart (bool on)
{
    settings.set (Settings::updateCheck, on);
    sendChangeMessage();
}

void Updates::startUp()
{
    // An earlier update's installer has run by now, or its download stopped.
    if (downloads.isDirectory())
        for (const auto& entry : juce::RangedDirectoryIterator (downloads, false, "*", juce::File::findFiles))
            entry.getFile().deleteFile();

    if (checksAtStart())
        check();
}

void Updates::check()
{
    if (const auto now = getState(); now == State::checking || now == State::downloading)
        return;

    if (! canCheckSource())
    {
        update (State::failed, 0.0, "This build of Phazite can't check for updates: its releases page lists them.");
        return;
    }

    start (false);
}

void Updates::download()
{
    if (const auto now = getState(); now == State::checking || now == State::downloading || ! getAvailable().has_value())
        return;

    start (true);
}

void Updates::start (bool downloading)
{
    job = nullptr; // the last one, which has finished
    update (downloading ? State::downloading : State::checking, 0.0);
    job = std::make_unique<Job> (*this, downloading ? getAvailable() : std::nullopt);
    job->startThread();
}

void Updates::cancel()
{
    if (job != nullptr)
        if (const auto now = getState(); now == State::checking || now == State::downloading)
            job->cancel();
}

Updates::State Updates::getState() const
{
    const juce::ScopedLock sl (lock);
    return state;
}

double Updates::getProgress() const
{
    const juce::ScopedLock sl (lock);
    return progress;
}

juce::String Updates::getError() const
{
    const juce::ScopedLock sl (lock);
    return error;
}

std::optional<Updates::Release> Updates::getAvailable() const
{
    const juce::ScopedLock sl (lock);
    return available;
}

juce::String Updates::getLatestVersion() const
{
    const juce::ScopedLock sl (lock);
    return latestVersion;
}

void Updates::update (State newState, double newProgress, const juce::String& newError)
{
    {
        const juce::ScopedLock sl (lock);
        state = newState;
        progress = newProgress;
        error = newError;
    }

    sendChangeMessage(); // to the message thread
}

juce::File Updates::getInstallerFile (const Release& release) const
{
    // Named by Phazite, never by the server: the version is numbers and dots only (parseUpdateFile()).
    return downloads.getChildFile (juce::String (appName) + "-" + release.version + "-Setup.exe");
}

bool Updates::isInstaller (const juce::File& file, const Release& release) const
{
    return file.existsAsFile() && file.getSize() == release.size && juce::SHA256 (file).toHexString() == release.sha256;
}

juce::Result Updates::startInstaller()
{
    const auto release = getAvailable();

    if (getState() != State::ready || ! release.has_value())
        return juce::Result::fail ("There is no update downloaded to install.");

    // Checked again: anything could have changed the file since it was downloaded.
    const auto file = getInstallerFile (*release);

    if (! isInstaller (file, *release))
    {
        file.deleteFile();
        update (State::available, 0.0);
        return juce::Result::fail ("The downloaded installer changed after Phazite checked it, so Phazite deleted it. Download it again.");
    }

    if (launch == nullptr || ! launch (file, getInstallerArguments()))
        return juce::Result::fail ("Phazite couldn't start " + file.getFileName() + ".");

    return juce::Result::ok();
}
} // namespace phazite
