// SPDX-License-Identifier: AGPL-3.0-or-later
// A small Phazite Sounds for tests: a pack's folder, zipped as the release zips it, and a release that pins the zip.
#pragma once

#include "TestHelpers.h"
#include "services/SoundPack.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace phazite::test
{
// The id a pack of this name has, as Phazite's own two have theirs: "Phazite Sounds" is "phazite-sounds".
inline juce::String getPackId (const juce::String& name)
{
    return name.toLowerCase().replaceCharacter (' ', '-');
}

// What Phazite writes of a pack it installed (SoundPack::Record), in its folder: of the pack of this name and version, with
// these programs and instruments' folders. A pack written by hand is installed so.
inline void markInstalled (const juce::File& folder, const juce::String& name, int version = 1, const juce::StringArray& programs = {},
                           const juce::StringArray& instrumentFolders = {})
{
    SoundPack::writeRecord (folder, { .id = getPackId (name),
                                      .version = juce::String (version),
                                      .sha256 = juce::String::repeatedString ("a", 64),
                                      .programs = programs,
                                      .instrumentFolders = instrumentFolders,
                                      .licenceFile = {} });
}

// A pack's folder: two sounds, and the sources.json that names the pack and its version; and, for one installed by hand
// (not one to zip), Phazite's record of it.
inline juce::File writePack (const juce::File& folder, const juce::String& name = "Phazite Sounds", int version = 1, bool installed = false)
{
    writeSound (folder.getChildFile ("Drums/Kick.wav"), 0.3);
    writeSound (folder.getChildFile ("Loops/Break 120 BPM.wav"), 4.0);
    folder.getChildFile ("sources.json").replaceWithText ("{ \"pack\": \"" + name + "\", \"version\": " + juce::String (version) + " }");

    if (installed)
        markInstalled (folder, name, version);

    return folder;
}

// Zips a folder's files, each under the prefix, as phazite_soundkit --zip does with "Phazite Sounds/".
inline juce::File zipFolder (const juce::File& folder, const juce::File& zip, const juce::String& prefix)
{
    juce::ZipFile::Builder builder;

    for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        builder.addFile (entry.getFile(), 0, prefix + entry.getFile().getRelativePathFrom (folder).replaceCharacter ('\\', '/'));

    zip.deleteFile();
    juce::FileOutputStream out (zip);
    builder.writeToStream (out, nullptr);
    return zip;
}

// The release a zip is: its address (a local file), size and SHA-256.
inline SoundPack::Release makeRelease (const juce::File& zip)
{
    return { .name = "Phazite Sounds",
             .version = "1",
             .zip = juce::URL (zip),
             .page = juce::URL ("https://example.com/phazite-sounds"),
             .size = zip.getSize(),
             .sha256 = juce::SHA256 (zip).toHexString(),
             .about = {},
             .id = "phazite-sounds",
             .maker = {},
             .licence = {},
             .licenceUrl = {},
             .topFolder = "Phazite Sounds",
             .licenceFile = {},
             .programs = {},
             .instrumentFolders = {},
             .catalogued = false };
}

// A pack in a zip, as the release has it, and the release that pins it.
struct PackRelease
{
    TemporaryFolder temp;
    const juce::File folder = writePack (temp.folder.getChildFile ("pack"));
    const juce::File zip = zipFolder (folder, temp.folder.getChildFile ("Phazite-Sounds-1.zip"), "Phazite Sounds/");
    const SoundPack::Release release = makeRelease (zip);
};

// A stand-in for the web, for a pack's download: each address answers a status and a file's bytes (404 for one it doesn't
// know), and a held address keeps its download waiting after its first bytes until it is cancelled. The job's thread
// opens through it while the test's thread changes it: what it holds is guarded, for as long as each call lasts.
struct PackServer
{
    struct Connection final : Download::Connection
    {
        Connection (int s, juce::MemoryBlock bytes, bool h, std::shared_ptr<std::atomic<bool>> flag = nullptr)
            : status (s),
              held (h),
              body (std::move (bytes), true),
              letGo (std::move (flag))
        {
        }

        bool connect() override { return status > 0; }
        int getStatusCode() override { return status; }
        juce::String getLocation() override { return {}; }

        juce::InputStream& getBody() override
        {
            return held ? heldBody : letGo != nullptr ? (juce::InputStream&) halfwayBody : (juce::InputStream&) body;
        }

        void cancel() override { cancelled.signal(); }

        // Sends the first half of its bytes, then waits until the server lets it go (or it is cancelled), then the rest.
        struct HalfwayBody final : juce::InputStream
        {
            explicit HalfwayBody (Connection& c)
                : connection (c)
            {
            }
            juce::int64 getTotalLength() override { return connection.body.getTotalLength(); }
            bool isExhausted() override { return connection.body.isExhausted(); }
            juce::int64 getPosition() override { return connection.body.getPosition(); }
            bool setPosition (juce::int64) override { return false; }

            int read (void* destination, int wanted) override
            {
                const auto half = connection.body.getTotalLength() / 2;
                auto& source = connection.body;

                if (source.getPosition() < half)
                    return source.read (destination, (int) std::min<juce::int64> (wanted, half - source.getPosition()));

                // Halfway: until let go or cancelled, a condition the test sets, each looked at a millisecond apart.
                const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) hangTimeout;

                while (! connection.letGo->load() && ! connection.cancelled.wait (1) && juce::Time::getMillisecondCounter() < until)
                {
                }

                return connection.cancelled.wait (0) ? 0 : source.read (destination, wanted);
            }

            Connection& connection;
        };

        // Sends a few bytes, then waits for the cancel, then ends.
        struct HeldBody final : juce::InputStream
        {
            explicit HeldBody (Connection& c)
                : connection (c)
            {
            }
            juce::int64 getTotalLength() override { return -1; }
            bool isExhausted() override { return sent && connection.cancelled.wait (0); }
            juce::int64 getPosition() override { return sent ? 1 : 0; }
            bool setPosition (juce::int64) override { return false; }

            int read (void* destination, int) override
            {
                if (! sent)
                {
                    sent = true;
                    *static_cast<char*> (destination) = 'P';
                    return 1;
                }

                connection.cancelled.wait (hangTimeout);
                return 0;
            }

            Connection& connection;
            bool sent = false;
        };

        const int status;
        const bool held;
        juce::MemoryInputStream body;
        const std::shared_ptr<std::atomic<bool>> letGo; // the server's, for a download held halfway; none for none
        juce::WaitableEvent cancelled { true };
        HeldBody heldBody { *this };
        HalfwayBody halfwayBody { *this };
    };

    void answer (const juce::URL& address, const juce::File& file)
    {
        const std::scoped_lock lock (guard);
        juce::MemoryBlock bytes;
        file.loadFileAsData (bytes);
        answers[address.toString (false)] = std::move (bytes);
    }

    void hold (const juce::URL& address)
    {
        const std::scoped_lock lock (guard);
        held.insert (address.toString (false));
    }

    // An address it answers whose download waits halfway, its first half sent, until letGo().
    void holdHalfway (const juce::URL& address)
    {
        const std::scoped_lock lock (guard);
        halfway.insert (address.toString (false));
        letGoFlag->store (false);
    }

    void letGo() { letGoFlag->store (true); }

    // An address it answers no more, nor holds: 404 from now on.
    void forget (const juce::URL& address)
    {
        const std::scoped_lock lock (guard);
        const auto text = address.toString (false);
        held.erase (text);
        halfway.erase (text);
        answers.erase (text);
    }

    Download::Opener getOpener()
    {
        return [this] (const juce::URL& address) -> std::unique_ptr<Download::Connection>
        {
            const std::scoped_lock lock (guard);
            const auto text = address.toString (false);
            asked.add (text);

            if (held.count (text) > 0)
                return std::make_unique<Connection> (200, juce::MemoryBlock(), true);

            const auto found = answers.find (text);

            if (found == answers.end())
                return std::make_unique<Connection> (404, juce::MemoryBlock(), false);

            return std::make_unique<Connection> (200, found->second, false, halfway.count (text) > 0 ? letGoFlag : nullptr);
        };
    }

    juce::StringArray getAsked()
    {
        const std::scoped_lock lock (guard);
        return asked;
    }

private:
    std::mutex guard;
    std::map<juce::String, juce::MemoryBlock> answers;
    std::set<juce::String> held, halfway;
    const std::shared_ptr<std::atomic<bool>> letGoFlag = std::make_shared<std::atomic<bool>> (false);
    juce::StringArray asked;
};

// For as long as it lives, the tests act as where Phazite can't use the web (a Linux without libcurl), on any system
// (Download::setActingWithoutWeb()); then as before.
struct WithoutWeb
{
    WithoutWeb() = default;
    ~WithoutWeb() { Download::setActingWithoutWeb (before); }

    const bool before = Download::setActingWithoutWeb (true);

    JUCE_DECLARE_NON_COPYABLE (WithoutWeb)
};

// Waits for a download, an installation or a removal to end, as the message thread would.
inline bool waitForSoundPack (const SoundPack& pack)
{
    return runTimersUntil ([&pack] { return ! pack.isBusy(); });
}

// The same with the message thread held meanwhile, as something long holds it: who follows the pack hears of the whole of
// its work at once, after it.
inline bool waitForSoundPackSilently (const SoundPack& pack)
{
    const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) hangTimeout;

    while (pack.isBusy() && juce::Time::getMillisecondCounter() < until)
        juce::Thread::sleep (1);

    return ! pack.isBusy();
}

// Holds the pack's installs as each begins to unpack, its first file open, until it is told to stop (or a hang's limit
// passes); unpacking is set once one holds there. The flag outlives the pack's work.
inline void holdUnpacking (SoundPack& pack, std::atomic<bool>& unpacking)
{
    pack.setBeforeUnpacking (
        [&unpacking] (const std::function<bool()>& shouldStop)
        {
            unpacking = true;
            const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) hangTimeout;

            while (! shouldStop() && juce::Time::getMillisecondCounter() < until)
                juce::Thread::sleep (1);
        });
}
} // namespace phazite::test
