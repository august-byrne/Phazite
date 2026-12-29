// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Sharing.h"

#include "model/engine/AppInfo.h"
#include "services/Download.h"
#include "services/SecretStore.h"

#include <PhaziteText/services.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <random>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // Phazite's own server. None yet: once it is online, its address goes here.
    constexpr const char* phazitesServer = "";

    // A key: 32 random bytes as 43 letters, of the alphabet that addresses and headers take.
    juce::String makeKey()
    {
        std::random_device source; // the operating system's secure source on MSVC and libstdc++
        std::array<std::uint8_t, 32> bytes;
        std::generate (bytes.begin(), bytes.end(), [&source] { return (std::uint8_t) source(); });
        return juce::Base64::toBase64 (bytes.data(), bytes.size()).replaceCharacters ("+/", "-_").trimCharactersAtEnd ("=");
    }

    bool isKey (const juce::String& text)
    {
        // not user text: base64url's letters
        return text.length() == 43 && text.containsOnly ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_");
    }

    // A file that goes with this, whatever became of the job that held it.
    struct PassingFile
    {
        explicit PassingFile (juce::File f)
            : file (std::move (f))
        {
        }

        ~PassingFile() { file.deleteFile(); }

        const juce::File file;

        JUCE_DECLARE_NON_COPYABLE (PassingFile)
    };

    // Why nothing here reaches the web, or nothing where it does.
    juce::String getWebProblem()
    {
        return Download::canUseWeb() ? juce::String() : juce::String (words::sharing::needsCurl);
    }
} // namespace

// The answers are written on the jobs' thread before the message thread hears of them.
struct Sharing::Listing
{
    std::shared_ptr<SharingServer> server;
    juce::Result result = juce::Result::ok();
    SharedLinks links {};
};

struct Sharing::Sending::Work
{
    std::shared_ptr<SharingServer> server;
    std::atomic<double> progress { 0.0 };
    juce::Result result = juce::Result::ok();
    SharedLink made {};
    OnSent onSent;
};

//==============================================================================
juce::String Sharing::getServerAddress()
{
    const auto given = juce::SystemStats::getEnvironmentVariable ("PHAZITE_SHARE_SERVER", {}); // not user text: its name
    return SharingServer::isAddress (given) ? given : juce::String (phazitesServer);
}

juce::File Sharing::getDefaultSoundsFolder()
{
#if JUCE_WINDOWS
    // The local application data, not the roaming: a song is megabytes.
    const auto appData = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
#else
    const auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#endif
    return appData.getChildFile (appName).getChildFile ("Shared Songs"); // not user text: a folder's name
}

Sharing::Sharing (Options o)
    : options (std::move (o))
{
}

Sharing::~Sharing()
{
    const auto cancelAll = [this] (bool takingDown)
    {
        for (const auto& [server, takesDown] : asked)
            if (const auto running = server.lock(); running != nullptr && takesDown == takingDown)
                running->cancel();
    };

    cancelAll (false);
    const auto start = juce::Time::getMillisecondCounter();

    while (jobs.getNumJobs() > 0 && juce::Time::getMillisecondCounter() - start < (juce::uint32) options.waitAtEnd)
        juce::Thread::sleep (5);

    cancelAll (true);
    jobs.removeAll (true);
}

bool Sharing::hasServer() const noexcept
{
    return options.server.isNotEmpty();
}

juce::String Sharing::getProblem() const
{
    if (links.has_value() && links->most > 0 && (int) links->links.size() >= links->most)
        return words::sharing::tooMany;

    const auto noWeb = getWebProblem();
    return noWeb.isNotEmpty() ? noWeb : keyProblem;
}

juce::Result Sharing::findKey (bool makeOne)
{
    const auto& file = options.keyFile;
    keyProblem = {};

    if (ownKey.isEmpty() && file.exists())
    {
        const auto kept = file.loadFileAsString().trim();

        // Never another in its place: the songs shared with it could be taken down no more.
        if (! isKey (kept))
        {
            keyProblem = words::sharing::keyUnreadable (file.getFullPathName());
            return juce::Result::fail (keyProblem);
        }

        ownKey = kept;
    }

    if (ownKey.isEmpty() && makeOne)
    {
        const auto made = makeKey();

        if (file != juce::File() && ! writePrivateFile (file, made))
        {
            file.deleteFile(); // the part of it that was written
            return juce::Result::fail (words::unpack::couldntWrite (file.getFullPathName()));
        }

        ownKey = made;
    }

    return juce::Result::ok();
}

std::shared_ptr<SharingServer> Sharing::makeServer (bool takesDown)
{
    std::erase_if (asked, [] (const Asked& each) { return each.server.expired(); });
    auto server = std::make_shared<SharingServer> (options.server, ownKey);
    server->waitBetween = options.waitBetween;
    asked.push_back ({ server, takesDown });
    return server;
}

void Sharing::takeDownLeftovers (SharingServer& server)
{
    while (! leftovers.isEmpty() && server.stopSharing (leftovers[0]).wasOk())
        leftovers.remove (0);
}

//==============================================================================
void Sharing::askForLinks()
{
    list ({});
}

void Sharing::stopSharing (const juce::String& id)
{
    list (id);
}

void Sharing::takeBack (const juce::String& id)
{
    if (links.has_value())
        std::erase_if (links->links, [&id] (const SharedLink& link) { return link.id == id; });

    jobs.add ([this, id] (const BackgroundJobs::ShouldStop&) { leftovers.add (id); });
    askForLinks();
}

void Sharing::dropListing()
{
    if (listing != nullptr)
        listing->server->cancel();

    listing = nullptr;
}

void Sharing::list (const juce::String& toStop)
{
    dropListing();
    linksProblem = getWebProblem();

    if (linksProblem.isEmpty())
        linksProblem = findKey (false).getErrorMessage();

    if (linksProblem.isEmpty() && ownKey.isEmpty())
        links = SharedLinks();

    if (linksProblem.isEmpty() && ownKey.isNotEmpty())
    {
        listing = std::make_shared<Listing>();
        listing->server = makeServer();

        // A song is taken down also where another list is asked for meanwhile.
        jobs.add (
            [this, self = juce::WeakReference<Sharing> (this), mine = listing, stopper = makeServer (true),
             toStop] (const BackgroundJobs::ShouldStop&)
            {
                takeDownLeftovers (*stopper);

                if (toStop.isNotEmpty())
                    mine->result = stopper->stopSharing (toStop);

                if (mine->result.wasOk())
                    mine->result = mine->server->getLinks (mine->links);

                juce::MessageManager::callAsync (
                    [self, mine]
                    {
                        if (self != nullptr && self->listing == mine)
                            self->takeLinks (*mine);
                    });
            });
    }

    sendChangeMessage();
}

void Sharing::takeLinks (const Listing& answered)
{
    linksProblem = answered.result.getErrorMessage();

    if (answered.result.wasOk())
        links = answered.links;

    listing = nullptr;
    sendChangeMessage();
}

//==============================================================================
std::unique_ptr<Sharing::Sending> Sharing::send (const SharedSong& song, const juce::File& sound, OnSent onSent)
{
    dropListing(); // asked for again once this one is there or not

    auto work = std::make_shared<Sending::Work>();
    work->onSent = std::move (onSent);
    work->result = findKey (true);
    work->server = makeServer();

    jobs.add (
        [this, self = juce::WeakReference<Sharing> (this), work, song, remover = makeServer (true),
         passing = std::make_shared<PassingFile> (sound)] (const BackgroundJobs::ShouldStop&)
        {
            if (work->result.wasOk())
                work->result = work->server->share (song, passing->file, [&work] (double done) { work->progress = done; }, work->made);

            if (work->result.failed() && work->made.id.isNotEmpty())
                leftovers.add (work->made.id);

            juce::MessageManager::callAsync (
                [self, ended = std::weak_ptr<Sending::Work> (work), sharedID = work->result.wasOk() ? work->made.id : juce::String()]
                {
                    if (self != nullptr)
                        self->sendingEnded (ended, sharedID);
                });

            takeDownLeftovers (*remover); // before the list is asked for, so that its place is free
        });

    sendChangeMessage();
    return std::unique_ptr<Sending> (new Sending (std::move (work)));
}

void Sharing::sendingEnded (const std::weak_ptr<Sending::Work>& ended, const juce::String& sharedID)
{
    const auto work = ended.lock();
    const auto isCancelled = work == nullptr || work->server->isCancelled();

    // Cancelled just as the server had all of it.
    if (isCancelled && sharedID.isNotEmpty())
        takeBack (sharedID);
    else
        askForLinks();

    if (isCancelled)
        return;

    // Last, as whoever hears it may delete the sending.
    if (const auto tell = std::exchange (work->onSent, {}); tell != nullptr)
        tell (work->result, work->made);
}

juce::File Sharing::makeSoundFile() const
{
    makePrivateFolder (options.soundsFolder); // where that fails, the export says that it couldn't write there

    // One of a Phazite that ended as it was sending: a day old, as another may be at it now.
    const auto yesterday = juce::Time::getCurrentTime() - juce::RelativeTime::days (1.0);

    for (const auto& entry : juce::RangedDirectoryIterator (options.soundsFolder, false, "*", juce::File::findFiles))
        if (entry.getModificationTime() < yesterday)
            entry.getFile().deleteFile();

    return options.soundsFolder.getNonexistentChildFile ("Song", ".mp4"); // not user text: a file's name
}

Sharing::Sending::Sending (std::shared_ptr<Work> w)
    : work (std::move (w))
{
}

Sharing::Sending::~Sending()
{
    work->server->cancel();
    work->onSent = nullptr; // here, not on the jobs' thread, which may hold the work for longer
}

double Sharing::Sending::getProgress() const
{
    return work->progress;
}
} // namespace phazite
