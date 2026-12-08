// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound packs Phazite offers to download (docs/design.md, section 11): Phazite Sounds, the free sounds it offers when
// it first opens, and Phazite Grand Piano, the Grand Piano preset's instrument. They aren't part of Phazite's own download:
// each is a zip released from the phazite-sounds repository and pinned here by its address, size and SHA-256. Phazite
// downloads one only when the user asks, checks it, and unpacks it into a folder of its own in Documents/Phazite/Packs,
// where the browser shows it. A zip downloaded in a browser installs the same way. SoundPack is one pack; SoundPacks the
// list of them, to which packs described by data (the catalogue's) are added by the same pin.
#pragma once

#include "services/Download.h"

#include <juce_events/juce_events.h>

#include <memory>
#include <vector>

namespace phazite
{
class SoundPack : public juce::ChangeBroadcaster
{
public:
    // A release of the pack: what to download, and what it must be.
    struct Release
    {
        juce::String name {}; // the pack's folder, in the zip and in Packs: "Phazite Sounds"
        int version = 0;
        juce::URL zip {};       // where it downloads from
        juce::URL page {};      // the release's page, to download it in a browser
        juce::int64 size = 0;   // the zip's, in bytes
        juce::String sha256 {}; // the zip's, in lowercase hexadecimal
        juce::String about {};  // what it is, in a sentence the window shows
    };

    // The releases this version of Phazite installs: Phazite Sounds, Phazite Grand Piano, and both in that order.
    static Release getPinnedRelease();
    static Release getGrandPianoRelease();
    static std::vector<Release> getPinnedReleases();

    // Documents/Phazite/Packs.
    static juce::File getDefaultPacksFolder();

    // Tests give a folder and a release of their own, and a stand-in for the web (none: Download::openWeb()).
    explicit SoundPack (juce::File packsFolder = getDefaultPacksFolder(), Release = getPinnedRelease(), Download::Opener = {});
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
        failed // the last attempt: getError() says why
    };

    // A change message follows every change of these, from download() and installFromFile() too.
    State getState() const;
    double getProgress() const; // of a download, from 0 to 1
    juce::String getError() const;

    // Whether the release (or a later one) is in its folder, whatever the last attempt to install it did.
    bool isInstalled() const;

    // Downloads the release and installs it, on a thread of its own. Does nothing while it is busy.
    void download();

    // Installs the release from a zip downloaded by hand, which must be the release's own file.
    void installFromFile (const juce::File& zip);

    // Stops a download; an installation that has begun finishes.
    void cancel();

    // Whether Phazite can download over HTTPS here. Linux builds without curl can't: there, the release's page opens in a
    // browser, and the zip installs from the file.
    static bool canDownload();

private:
    struct Job;

    const juce::File packs;
    const Release release;
    const Download::Opener opener;
    std::unique_ptr<Job> job;

    mutable juce::CriticalSection lock; // guards what follows, which the job's thread changes
    State state = State::notInstalled;
    double progress = 0.0;
    juce::String error;

    void start (const juce::File& zip); // none: download
    void update (State, double newProgress, const juce::String& newError = {});
    bool isRelease (const juce::File& zip) const; // the release's own file, byte for byte
    juce::Result install (const juce::File& zip); // on the job's thread
    int findInstalledVersion() const;             // 0 if none
};

//==============================================================================
// The packs Phazite offers, each a SoundPack with its own folder in the packs' folder, its own download, cancel and
// installation from a file: the releases Phazite pins, Phazite Sounds first, and those added from data (the catalogue's
// sound packs), each pinned the same way. Message thread.
class SoundPacks
{
public:
    // Tests give a folder, releases and a stand-in for the web of their own.
    explicit SoundPacks (juce::File packsFolder = SoundPack::getDefaultPacksFolder(),
                         std::vector<SoundPack::Release> = SoundPack::getPinnedReleases(), Download::Opener = {});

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
    // returned, instead.
    SoundPack& add (SoundPack::Release);

private:
    const juce::File folder;
    const Download::Opener opener;
    std::vector<std::unique_ptr<SoundPack>> packs;

    JUCE_DECLARE_NON_COPYABLE (SoundPacks)
};
} // namespace phazite
