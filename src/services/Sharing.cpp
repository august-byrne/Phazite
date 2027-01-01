// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Sharing.h"

#include "model/base/WholeFile.h"
#include "model/commands/CommandValue.h"
#include "model/engine/AppInfo.h"
#include "services/Download.h"
#include "services/SecretStore.h"
#include "services/Settings.h"

#include <PhaziteText/services.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <random>
#include <string_view>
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

    // Files that go with this, whatever became of the job that held it.
    struct PassingFiles
    {
        explicit PassingFiles (SharedFiles f)
            : files (std::move (f))
        {
        }

        ~PassingFiles()
        {
            for (const auto& file : { files.song, files.stems })
                if (file != juce::File())
                    file.deleteFile();
        }

        const SharedFiles files;

        JUCE_DECLARE_NON_COPYABLE (PassingFiles)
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
    std::atomic<bool> isOver { false }; // the two above stay as they are

    OnSent onSent;       // the message thread's, as is
    bool isTold = false; // whether the sending's owner was told of it
};

//==============================================================================
// The mixes that nobody is to hear and that may still be on the server, each as the link it is on with that mix alone: in a
// file, in the server's own form of a list, until they are taken down, as Phazite may end before that. Any thread.
class Sharing::Leftovers
{
public:
    // The links of another server, and a file that can't be read, are none.
    Leftovers (juce::File keptIn, const juce::String& server)
        : file (std::move (keptIn))
    {
        juce::MemoryBlock bytes;

        if (server.isEmpty() || ! file.existsAsFile() || file.getSize() > maxFileBytes || ! file.loadFileAsData (bytes))
            return;

        const std::string_view json { static_cast<const char*> (bytes.getData()), bytes.getSize() };

        if (auto kept = SharingServer::readLinks (json, server); kept.has_value())
            mixes = std::move (kept->links);
    }

    bool isEmpty() const
    {
        const std::lock_guard held (lock);
        return mixes.empty();
    }

    void add (const SharedLink& sent)
    {
        const std::lock_guard held (lock);

        if (find (sent) != mixes.end())
            return;

        mixes.push_back (sent);
        write();
    }

    // Each of them, until the server can't be asked: the next time begins with another, so that one mix alone that it has
    // trouble with doesn't keep the rest. A mix whose days are over went by itself.
    void takeDown (SharingServer& server)
    {
        for (;;)
        {
            SharedLink next;

            {
                const std::lock_guard held (lock);

                if (mixes.empty())
                    return;

                next = mixes.front();
            }

            const auto& mix = next.mixes.front();
            const auto hasGone = mix.ends < juce::Time::getCurrentTime() || server.removeMix (next.id, mix.number);
            const std::lock_guard held (lock);
            mixes.erase (find (next)); // which this thread alone does

            if (! hasGone)
                mixes.push_back (std::move (next));

            write();

            if (! hasGone)
                return;
        }
    }

private:
    static constexpr juce::int64 maxFileBytes = 1024 * 1024;

    const juce::File file;
    mutable std::mutex lock;
    std::vector<SharedLink> mixes;

    std::vector<SharedLink>::iterator find (const SharedLink& sent)
    {
        return std::ranges::find_if (mixes, [&sent] (const SharedLink& each)
                                     { return each.id == sent.id && each.mixes.front().number == sent.mixes.front().number; });
    }

    // Nobody else on this computer reads them. Where they can't be written they are known until Phazite ends.
    void write() const
    {
        if (mixes.empty())
        {
            file.deleteFile();
        }
        else if (makePrivateFolder (file.getParentDirectory()))
        {
            const auto json = writeJson (SharingServer::writeLinks ({ .links = mixes }));
            writeWholeFile (file, json.data(), json.size());
        }
    }
};

//==============================================================================
juce::String Sharing::getServerAddress()
{
    const auto given = juce::SystemStats::getEnvironmentVariable ("PHAZITE_SHARE_SERVER", {}); // not user text: its name
    return SharingServer::isAddress (given) ? given : juce::String (phazitesServer);
}

juce::File Sharing::getDefaultSoundsFolder()
{
    return Settings::getLocalFolder().getChildFile ("Shared Songs"); // not user text: a folder's name
}

Sharing::Sharing (Options o)
    : options (std::move (o)),
      leftovers (std::make_unique<Leftovers> (getLinksFolder().getChildFile ("To take down.json"), options.server)) // not user text: a file
{
    if (hasServer())
        deleteOldSounds(); // those of a song with many stems can be gigabytes, which nobody would find

    timerCallback();
}

Sharing::~Sharing()
{
    stopTimer();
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

juce::String Sharing::getProblem (bool onNewLink) const
{
    if (onNewLink && links.has_value() && links->most > 0 && (int) links->links.size() >= links->most)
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

std::shared_ptr<SharingServer> Sharing::makeServerToAsk (juce::String& problem)
{
    problem = getWebProblem();

    if (problem.isEmpty())
        problem = findKey (false).getErrorMessage();

    return problem.isEmpty() ? makeServer() : nullptr;
}

//==============================================================================
bool Sharing::hasLeftovers() const
{
    return ! leftovers->isEmpty();
}

void Sharing::takeDownLeftovers()
{
    if (getWebProblem().isEmpty() && findKey (false).wasOk() && ownKey.isNotEmpty())
        jobs.add ([this, server = makeServer (true)] (const BackgroundJobs::ShouldStop&) { leftovers->takeDown (*server); });
}

void Sharing::timerCallback()
{
    if (! hasLeftovers())
    {
        stopTimer();
        return;
    }

    // What is under way takes them down too; and whoever sees the songs shared sees them go.
    if (jobs.getNumJobs() == 0)
    {
        if (links.has_value())
            askForLinks();
        else
            takeDownLeftovers();
    }

    startTimer (options.tryAgainEvery);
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

void Sharing::takeBack (const SharedLink& sent)
{
    if (sent.mixes.empty())
        return; // nothing was sent: never the whole link

    leftovers->add (sent); // now, as Phazite may end next

    if (links.has_value())
        std::erase_if (links->links,
                       [id = sent.id, number = sent.mixes.front().number] (SharedLink& link) // copies: it may be one of these
                       {
                           if (link.id == id)
                               std::erase_if (link.mixes, [number] (const SharedMix& each) { return each.number == number; });

                           return link.mixes.empty();
                       });

    startTimer (options.tryAgainEvery);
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
                leftovers->takeDown (*stopper);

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
std::unique_ptr<Sharing::Sending> Sharing::send (const SharedSong& song, const SharedFiles& files, const juce::String& onLink,
                                                 OnSent onSent)
{
    dropListing(); // asked for again once this one is there or not

    auto work = std::make_shared<Sending::Work>();
    work->onSent = std::move (onSent);
    work->result = findKey (true);
    work->server = makeServer();

    jobs.add (
        [this, self = juce::WeakReference<Sharing> (this), work, song, onLink, remover = makeServer (true),
         passing = std::make_shared<PassingFiles> (files)] (const BackgroundJobs::ShouldStop&)
        {
            if (work->result.wasOk())
                work->result =
                    work->server->share (song, passing->files, onLink, [&work] (double done) { work->progress = done; }, work->made);

            // Cancelled before this, it is left over here, though the server had all of it; after it, by its owner (~Sending()).
            work->isOver = true;

            if (! work->made.mixes.empty() && (work->result.failed() || work->server->isCancelled()))
                leftovers->add (work->made);

            juce::MessageManager::callAsync (
                [self, ended = std::weak_ptr<Sending::Work> (work)]
                {
                    if (self != nullptr)
                        self->sendingEnded (ended);
                });

            leftovers->takeDown (*remover); // before the list is asked for, so that its place is free
        });

    sendChangeMessage();
    return std::unique_ptr<Sending> (new Sending (*this, std::move (work)));
}

void Sharing::sendingEnded (const std::weak_ptr<Sending::Work>& ended)
{
    const auto work = ended.lock();
    const auto isCancelled = work == nullptr || work->server->isCancelled();

    // Known before the server lists it, so that the song's next mix finds its link though that list is late, or doesn't come.
    if (! isCancelled && work->result.wasOk() && links.has_value())
        links->addMix (work->made);

    if (hasLeftovers())
        startTimer (options.tryAgainEvery);

    askForLinks();

    if (isCancelled)
        return;

    work->isTold = true;

    // Last, as whoever hears it may delete the sending.
    if (const auto tell = std::exchange (work->onSent, {}); tell != nullptr)
        tell (work->result, work->made);
}

// Those of a Phazite that ended as it was sending, or before: a day old, as another may be at it now.
void Sharing::deleteOldSounds() const
{
    const auto yesterday = juce::Time::getCurrentTime() - juce::RelativeTime::days (1.0);

    for (const auto& entry : juce::RangedDirectoryIterator (options.soundsFolder, false, "*", juce::File::findFiles))
        if (entry.getModificationTime() < yesterday)
            entry.getFile().deleteFile();
}

juce::File Sharing::makeSoundFile() const
{
    makePrivateFolder (options.soundsFolder); // where that fails, the export says that it couldn't write there
    deleteOldSounds();
    return options.soundsFolder.getNonexistentChildFile ("Song", ".mp4"); // not user text: a file's name
}

Sharing::Sending::Sending (Sharing& s, std::shared_ptr<Work> w)
    : sharing (&s),
      work (std::move (w))
{
}

Sharing::Sending::~Sending()
{
    work->server->cancel();
    work->onSent = nullptr; // here, not on the jobs' thread, which may hold the work for longer

    // It got there before that, and nobody was told.
    if (work->isOver && ! work->isTold && work->result.wasOk() && sharing != nullptr)
        sharing->takeBack (work->made);
}

double Sharing::Sending::getProgress() const
{
    return work->progress;
}
} // namespace phazite
