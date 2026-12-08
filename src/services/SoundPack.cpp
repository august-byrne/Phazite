// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundPack.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/engine/AppInfo.h"
#include "services/Download.h"

#include <PhaziteText/services.h>

#include <juce_cryptography/juce_cryptography.h>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // The pack's own list of sounds, sources.json, names the pack and its version.
    int readVersion (const juce::File& folder, const juce::String& name)
    {
        const auto manifest = parseJson (folder.getChildFile ("sources.json"));
        return manifest["pack"].toString() == name ? toWhole<int> (manifest["version"]) : 0;
    }
} // namespace

//==============================================================================
// Downloads the release, or takes a zip downloaded by hand, then checks it and installs it.
struct SoundPack::Job : public juce::Thread
{
    Job (SoundPack& p, juce::File zipToInstall)
        : juce::Thread (p.getRelease().name), // the pack's own name
          owner (p),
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
        const auto& pinned = owner.release;

        if (file != juce::File())
        {
            finish (owner.isRelease (file) ? owner.install (file)
                                           : juce::Result::fail (file.getFileName() + " isn't " + owner.getTitle() + ". Download "
                                                                 + pinned.zip.getFileName() + " from its page, and install that file."));
            return;
        }

        // Another pack's first download may make the folder at the same moment (JUCE's createDirectory() then fails, the
        // folder there): only a folder that isn't there after it fails.
        if (const auto made = owner.packs.createDirectory(); made.failed() && ! owner.packs.isDirectory())
        {
            finish (juce::Result::fail ("Phazite couldn't make the folder " + owner.packs.getFullPathName() + "."));
            return;
        }

        // Never more than the release, whatever the server sends; byte for byte the release, or nothing.
        auto got = download.fetch (pinned.zip, owner.packs.getChildFile (pinned.name + ".zip"),
                                   { .maxSize = pinned.size,
                                     .expectedSize = pinned.size,
                                     .onProgress = [this] (double done) { owner.update (State::downloading, done); },
                                     .open = owner.opener != nullptr ? owner.opener : Download::Opener (Download::openWeb) });

        if (threadShouldExit())
        {
            got.file = nullptr;
            owner.update (owner.findInstalledVersion() >= pinned.version ? State::installed : State::notInstalled, 0.0); // cancelled
            return;
        }

        auto result = juce::Result::ok();

        if (! got.arrived())
            result = juce::Result::fail (describe (got));
        else if (got.size != pinned.size)
            result = juce::Result::fail ("The download stopped before it finished. Check the internet connection and try again.");
        else if (got.sha256 != pinned.sha256)
            result = juce::Result::fail ("The download was damaged. Try again.");
        else
            result = owner.install (got.file->getFile());

        got.file = nullptr; // the zip goes before the pack says it is installed
        finish (result);
    }

    // Why the download didn't arrive, in the words the user reads.
    juce::String describe (const Download::Result& got) const
    {
        const auto domain = got.address.getDomain();

        switch (got.problem)
        {
            case Download::Problem::noFile:
                return "There is no " + got.address.getLocalFile().getFullPathName() + ".";
            case Download::Problem::notHttps:
                return "Phazite downloads over HTTPS only, and " + got.address.toString (false) + " isn't.";
            case Download::Problem::noConnection:
                return "Phazite couldn't connect to " + domain + ". Check the internet connection and try again.";
            case Download::Problem::refusedRedirect:
                return domain + " sent Phazite somewhere it doesn't download from, so it stopped.";
            case Download::Problem::badStatus:
                return words::soundPacks::answered (domain, got.status, owner.release.name);
            case Download::Problem::tooLarge:
                return "The download was larger than " + owner.getTitle() + ", so Phazite stopped it.";
            case Download::Problem::cannotWrite:
                return "Phazite couldn't write to " + owner.packs.getFullPathName() + ".";
            case Download::Problem::none:
            case Download::Problem::cancelled:
                break;
        }

        return {};
    }

    void finish (const juce::Result& result)
    {
        if (result.wasOk())
            owner.update (State::installed, 1.0);
        else
            owner.update (State::failed, 0.0, result.getErrorMessage());
    }

    SoundPack& owner;
    const juce::File file; // a zip to install, or none: download one
    Download download;
};

//==============================================================================
SoundPack::Release SoundPack::getPinnedRelease()
{
    // Phazite-Sounds-1.zip, which phazite_soundkit --zip makes from the phazite-sounds repository at its tag v1.
    return { .name = "Phazite Sounds",
             .version = 1,
             .zip = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/download/v1/Phazite-Sounds-1.zip"),
             .page = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/tag/v1"),
             .size = 9801851,
             .sha256 = "f0a13ffc5b98b07e45a22b34ccfb7270922903813cec77f9620e1c29401217a3",
             .about = words::soundPacks::phaziteSoundsAbout };
}

SoundPack::Release SoundPack::getGrandPianoRelease()
{
    // Phazite-Grand-Piano-1.zip, which phazite_soundkit --zip makes from the pack the phazite-sounds repository's recipe
    // makes (its README, "The Grand Piano"), released at its tag grand-piano-v1.
    return { .name = "Phazite Grand Piano",
             .version = 1,
             .zip = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/download/grand-piano-v1/Phazite-Grand-Piano-1.zip"),
             .page = juce::URL ("https://github.com/august-byrne/phazite-sounds/releases/tag/grand-piano-v1"),
             .size = 76886189,
             .sha256 = "7054eb72925ebba09f2c5995bca9be251a5dfae6a7e72297c3c67578c0fb86fe",
             .about = words::soundPacks::grandPianoAbout };
}

std::vector<SoundPack::Release> SoundPack::getPinnedReleases()
{
    return { getPinnedRelease(), getGrandPianoRelease() };
}

//==============================================================================
SoundPacks::SoundPacks (juce::File packsFolder, std::vector<SoundPack::Release> releases, Download::Opener open)
    : folder (std::move (packsFolder)),
      opener (std::move (open))
{
    for (auto& release : releases)
        add (std::move (release));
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

    packs.push_back (std::make_unique<SoundPack> (folder, std::move (release), opener));
    return *packs.back();
}

juce::File SoundPack::getDefaultPacksFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (appName).getChildFile ("Packs");
}

SoundPack::SoundPack (juce::File packsFolder, Release r, Download::Opener open)
    : packs (std::move (packsFolder)),
      release (std::move (r)),
      opener (std::move (open))
{
    if (findInstalledVersion() >= release.version)
        state = State::installed;
}

SoundPack::~SoundPack()
{
    job = nullptr; // before the change messages it sends can't go anywhere
}

juce::String SoundPack::getTitle() const
{
    return release.name + " " + juce::String (release.version);
}

int SoundPack::findInstalledVersion() const
{
    return readVersion (getFolder(), release.name);
}

bool SoundPack::isRelease (const juce::File& zip) const
{
    return zip.getSize() == release.size && juce::SHA256 (zip).toHexString() == release.sha256;
}

SoundPack::State SoundPack::getState() const
{
    const juce::ScopedLock sl (lock);
    return state;
}

bool SoundPack::isInstalled() const
{
    return findInstalledVersion() >= release.version;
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

bool SoundPack::canDownload()
{
#if JUCE_LINUX && ! JUCE_USE_CURL
    return false; // JUCE's own sockets have no TLS
#else
    return true;
#endif
}

void SoundPack::download()
{
    if (! canDownload() && ! release.zip.isLocalFile())
    {
        update (State::failed, 0.0, words::soundPacks::cantDownload (release.zip.getFileName()));
        return;
    }

    start ({});
}

void SoundPack::installFromFile (const juce::File& zip)
{
    start (zip);
}

void SoundPack::start (const juce::File& zip)
{
    if (const auto now = getState(); now == State::downloading || now == State::installing)
        return;

    job = nullptr; // the last one, which has finished
    update (zip == juce::File() ? State::downloading : State::installing, 0.0);
    job = std::make_unique<Job> (*this, zip);
    job->startThread();
}

void SoundPack::cancel()
{
    if (job != nullptr && getState() == State::downloading)
        job->cancel();
}

juce::Result SoundPack::install (const juce::File& zip)
{
    update (State::installing, 1.0);

    // Unpacked next to where it goes, then moved there, so that the pack is either all there or not at all.
    const auto staging = packs.getChildFile (release.name + " (installing)");
    const auto target = getFolder();
    staging.deleteRecursively(); // left by an installation that didn't finish

    juce::ZipFile archive (zip);

    if (const auto unpacked = archive.uncompressTo (staging); unpacked.failed())
    {
        staging.deleteRecursively();
        return juce::Result::fail ("Phazite couldn't unpack " + release.name + ": " + unpacked.getErrorMessage());
    }

    const auto unpackedFolder = staging.getChildFile (release.name);

    if (readVersion (unpackedFolder, release.name) != release.version)
    {
        staging.deleteRecursively();
        return juce::Result::fail (zip.getFileName() + " doesn't hold " + getTitle() + ".");
    }

    // A pack there already, or what is left of one, goes to the trash, or aside where there is none.
    if (target.exists() && ! target.moveToTrash() && ! target.moveFileTo (packs.getNonexistentChildFile (release.name + " (old)", {})))
    {
        staging.deleteRecursively();
        return juce::Result::fail ("Phazite couldn't replace " + target.getFullPathName()
                                   + ". Close anything that uses a sound in it, and try again.");
    }

    const auto moved = unpackedFolder.moveFileTo (target);
    staging.deleteRecursively();

    if (! moved)
        return juce::Result::fail ("Phazite couldn't put " + release.name + " in " + packs.getFullPathName() + ".");

    return juce::Result::ok();
}
} // namespace phazite
