// SPDX-License-Identifier: AGPL-3.0-or-later
// One download, as the sound pack and the update check make theirs (src/services/Download.h): a local file's address, and
// stand-ins for what servers answer (their statuses, redirects and bodies), into a temporary folder. Nothing here reaches
// the internet.
#include "TestHelpers.h"
#include "services/Download.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <thread>
#include <vector>

namespace
{
using phazite::Download;
using Problem = Download::Problem;

// Bytes that aren't all alike, several reads of a download long.
juce::MemoryBlock makeBytes (size_t size)
{
    juce::MemoryBlock bytes (size);
    juce::Random random (7);

    for (size_t i = 0; i < size; ++i)
        bytes[i] = (char) random.nextInt (256);

    return bytes;
}

// What a stand-in server answers at an address: a status, a redirect's Location, and a body.
struct Answer
{
    int status = 200;
    juce::String location {};
    juce::MemoryBlock body {};
};

struct StandInConnection final : Download::Connection
{
    StandInConnection (Answer a, std::unique_ptr<juce::InputStream> b)
        : answer (std::move (a)),
          body (std::move (b))
    {
    }

    bool connect() override { return answer.status > 0; } // a status of 0: no answer
    int getStatusCode() override { return answer.status; }
    juce::String getLocation() override { return answer.location; }
    juce::InputStream& getBody() override { return *body; }

    void cancel() override
    {
        if (onCancel != nullptr)
            onCancel();
    }

    Answer answer;
    std::unique_ptr<juce::InputStream> body;
    std::function<void()> onCancel;
};

// Addresses and what each answers, and every address asked for, in order.
struct Server
{
    std::map<juce::String, Answer> answers;
    juce::StringArray asked;

    Download::Opener getOpener()
    {
        return [this] (const juce::URL& address) -> std::unique_ptr<Download::Connection>
        {
            const auto text = address.toString (false);
            asked.add (text);
            const auto found = answers.find (text);
            auto answer = found != answers.end() ? found->second : Answer { 404 };
            auto body = std::make_unique<juce::MemoryInputStream> (answer.body, true);
            return std::make_unique<StandInConnection> (std::move (answer), std::move (body));
        };
    }
};

// Files left in a folder.
juce::StringArray listFiles (const juce::File& folder)
{
    juce::StringArray names;

    for (const auto& file : folder.findChildFiles (juce::File::findFiles, false))
        names.add (file.getFileName());

    return names;
}
} // namespace

TEST_CASE ("A download arrives whole in a temporary file beside the file it is for, with its size and SHA-256, and goes unless "
           "moved there")
{
    phazite::test::TemporaryFolder temp;
    const auto source = temp.folder.getChildFile ("Source.bin");
    const auto bytes = makeBytes (200 * 1024 + 17);
    REQUIRE (source.replaceWithData (bytes.getData(), bytes.getSize()));
    const auto folder = temp.folder.getChildFile ("Downloads");
    REQUIRE (folder.createDirectory().wasOk());
    const auto target = folder.getChildFile ("Kept.bin");

    std::vector<double> progress;
    Download download;
    auto result = download.fetch (juce::URL (source), target,
                                  { .maxSize = (juce::int64) bytes.getSize(),
                                    .expectedSize = (juce::int64) bytes.getSize(),
                                    .onProgress = [&progress] (double done) { progress.push_back (done); } });
    REQUIRE (result.arrived());
    REQUIRE (result.file != nullptr);
    CHECK (result.size == (juce::int64) bytes.getSize());
    CHECK (result.sha256 == juce::SHA256 (bytes).toHexString());
    CHECK (result.file->getFile() == folder.getChildFile ("Kept.bin.part"));
    CHECK (result.file->getFile().hasIdenticalContentTo (source));
    CHECK_FALSE (target.exists());

    // Its progress, a read at a time, up to all of it.
    REQUIRE (progress.size() >= 4);
    CHECK (std::is_sorted (progress.begin(), progress.end()));
    CHECK (progress.back() == doctest::Approx (1.0));

    // Moved into place, it stays; otherwise it goes with the result.
    REQUIRE (result.file->overwriteTargetFileWithTemporary());
    CHECK (target.hasIdenticalContentTo (source));
    CHECK (listFiles (folder) == juce::StringArray ("Kept.bin"));

    auto again = download.fetch (juce::URL (source), folder.getChildFile ("Dropped.bin"), { .maxSize = (juce::int64) bytes.getSize() });
    REQUIRE (again.arrived());
    again.file = nullptr;
    CHECK (listFiles (folder) == juce::StringArray ("Kept.bin"));

    // An address that names no file.
    CHECK (download.fetch (juce::URL (temp.folder.getChildFile ("Missing.bin")), target, { .maxSize = 1 }).problem == Problem::noFile);
}

TEST_CASE ("A download larger than its cap stops, and nothing of it is kept")
{
    phazite::test::TemporaryFolder temp;
    const auto source = temp.folder.getChildFile ("Source.bin");
    const auto bytes = makeBytes (300 * 1024);
    REQUIRE (source.replaceWithData (bytes.getData(), bytes.getSize()));
    const auto folder = temp.folder.getChildFile ("Downloads");
    REQUIRE (folder.createDirectory().wasOk());

    Download download;
    const auto result = download.fetch (juce::URL (source), folder.getChildFile ("Capped.bin"), { .maxSize = 100 * 1024 });
    CHECK (result.problem == Problem::tooLarge);
    CHECK (result.file == nullptr);
    CHECK (listFiles (folder).isEmpty());

    // Exactly the cap arrives.
    CHECK (download.fetch (juce::URL (source), folder.getChildFile ("Whole.bin"), { .maxSize = (juce::int64) bytes.getSize() }).arrived());
}

TEST_CASE ("A download cancelled from another thread while it waits for the network stops, and nothing of it is kept")
{
    phazite::test::TemporaryFolder temp;

    // A body that gives a block, then waits as a network does until its connection is cancelled, then ends as a cancelled
    // read does.
    struct Stalling final : juce::InputStream
    {
        int read (void* destination, int wanted) override
        {
            if (! gaveBlock)
            {
                gaveBlock = true;
                std::memset (destination, 1, (size_t) wanted);
                return wanted;
            }

            waiting = true;
            woken.wait (phazite::test::hangTimeout);
            return 0;
        }

        juce::int64 getTotalLength() override { return -1; }
        bool isExhausted() override { return false; }
        juce::int64 getPosition() override { return 0; }
        bool setPosition (juce::int64) override { return false; }

        bool gaveBlock = false;
        std::atomic<bool> waiting { false };
        juce::WaitableEvent woken;
    };

    auto stalling = std::make_unique<Stalling>();
    auto& body = *stalling;
    auto connection = std::make_unique<StandInConnection> (Answer {}, std::move (stalling));
    connection->onCancel = [&body] { body.woken.signal(); };
    auto given = std::move (connection);

    Download download;
    Download::Result result;
    std::thread reader (
        [&]
        {
            result = download.fetch (juce::URL ("https://example.com/sounds.zip"), temp.folder.getChildFile ("Sounds.zip"),
                                     { .maxSize = 1024 * 1024,
                                       .open = [&given] (const juce::URL&) -> std::unique_ptr<Download::Connection>
                                       { return std::move (given); } });
        });

    // Nothing that can end the test stands between starting the reader and joining it.
    CHECK (phazite::test::runTimersUntil ([&body] { return body.waiting.load(); }));
    CHECK (temp.folder.getChildFile ("Sounds.zip.part").existsAsFile()); // what arrived so far, written as it came
    download.cancel();
    reader.join();

    CHECK (result.problem == Problem::cancelled);
    CHECK (result.file == nullptr);
    CHECK (listFiles (temp.folder).isEmpty());

    // Cancelled, it reads nothing more.
    Server server;
    server.answers["https://example.com/sounds.zip"] = { 200, {}, makeBytes (10) };
    CHECK (download
               .fetch (juce::URL ("https://example.com/sounds.zip"), temp.folder.getChildFile ("Sounds.zip"),
                       { .maxSize = 100, .open = server.getOpener() })
               .problem
           == Problem::cancelled);
    CHECK (server.asked.isEmpty());
}

TEST_CASE ("A download follows redirects to HTTPS only, and no more than five")
{
    phazite::test::TemporaryFolder temp;
    const auto target = temp.folder.getChildFile ("Setup.exe");
    const auto bytes = makeBytes (5000);

    // GitHub's: one redirect to where the release's files are.
    {
        Server server;
        server.answers["https://github.com/release/Setup.exe"] = { 302, "https://assets.example.com/1/2" };
        server.answers["https://assets.example.com/1/2"] = { 200, {}, bytes };
        Download download;
        const auto result =
            download.fetch (juce::URL ("https://github.com/release/Setup.exe"), target, { .maxSize = 5000, .open = server.getOpener() });
        REQUIRE (result.arrived());
        CHECK (result.sha256 == juce::SHA256 (bytes).toHexString());
        CHECK (result.address.toString (false) == "https://assets.example.com/1/2");
        CHECK (server.asked == juce::StringArray { "https://github.com/release/Setup.exe", "https://assets.example.com/1/2" });
    }

    // To HTTP, to an address without its host, or with white space or a control character in it: refused, and never asked
    // for.
    for (const auto* location : { "http://assets.example.com/1/2", "/release/Setup.exe", "ftp://assets.example.com/1/2", "https://",
                                  "https://assets.example.com/1/2 http://elsewhere", "https://assets.example.com/1/2\r\nX: y",
                                  "https://assets.example.com/\t1", "https://assets.example.com/1\x7f" })
    {
        CAPTURE (location);
        Server server;
        server.answers["https://github.com/release/Setup.exe"] = { 301, location };
        Download download;
        const auto result =
            download.fetch (juce::URL ("https://github.com/release/Setup.exe"), target, { .maxSize = 5000, .open = server.getOpener() });
        CHECK (result.problem == Problem::refusedRedirect);
        CHECK (server.asked.size() == 1);
        CHECK (listFiles (temp.folder).isEmpty());
    }

    // Five followed; a sixth refused.
    for (const auto hops : { Download::maxRedirects, Download::maxRedirects + 1 })
    {
        CAPTURE (hops);
        Server server;

        for (int i = 0; i < hops; ++i)
            server.answers["https://example.com/" + juce::String (i)] = { 307, "https://example.com/" + juce::String (i + 1) };

        server.answers["https://example.com/" + juce::String (hops)] = { 200, {}, bytes };
        Download download;
        const auto result = download.fetch (juce::URL ("https://example.com/0"), target, { .maxSize = 5000, .open = server.getOpener() });
        CHECK (result.problem == (hops <= Download::maxRedirects ? Problem::none : Problem::refusedRedirect));
        CHECK (server.asked.size() == juce::jmin (hops, Download::maxRedirects) + 1);
    }

    // An address that isn't HTTPS is never asked for.
    Server server;
    Download download;
    CHECK (download.fetch (juce::URL ("http://example.com/Setup.exe"), target, { .maxSize = 5000, .open = server.getOpener() }).problem
           == Problem::notHttps);
    CHECK (server.asked.isEmpty());
}

TEST_CASE ("A download says what answered instead of the file: no answer, or another status")
{
    phazite::test::TemporaryFolder temp;
    const auto target = temp.folder.getChildFile ("phazite-update.json");
    Server server;
    server.answers["https://example.com/silent"] = { 0 };
    server.answers["https://example.com/gone"] = { 302, "https://example.com/missing" };
    server.answers["https://example.com/busy"] = { 503 };

    Download download;
    const auto fetch = [&] (const char* address)
    { return download.fetch (juce::URL (address), target, { .maxSize = 100, .open = server.getOpener() }); };

    CHECK (fetch ("https://example.com/silent").problem == Problem::noConnection);

    const auto gone = fetch ("https://example.com/gone");
    CHECK (gone.problem == Problem::badStatus);
    CHECK (gone.status == 404);
    CHECK (gone.address.getDomain() == "example.com");

    const auto busy = fetch ("https://example.com/busy");
    CHECK (busy.problem == Problem::badStatus);
    CHECK (busy.status == 503);
    CHECK (listFiles (temp.folder).isEmpty());
}

TEST_CASE ("Redirects are followed to HTTPS only")
{
    CHECK (Download::isAllowedRedirect ("https://release-assets.githubusercontent.com/github-production-release-asset/1/2"));
    CHECK (Download::isAllowedRedirect ("HTTPS://example.com/a"));
    CHECK_FALSE (Download::isAllowedRedirect ("http://example.com/Phazite-0.2.0-Setup.exe"));
    CHECK_FALSE (Download::isAllowedRedirect ("ftp://example.com/Phazite-0.2.0-Setup.exe"));
    CHECK_FALSE (Download::isAllowedRedirect ("/august-byrne/Phazite/releases/download/v0.2.0/Phazite-0.2.0-Setup.exe"));
    CHECK_FALSE (Download::isAllowedRedirect ("https://"));
    CHECK_FALSE (Download::isAllowedRedirect ({}));

    // White space or a control character anywhere, not only before the scheme, and nothing but ASCII, as an address is
    // written (other characters percent-encoded).
    CHECK_FALSE (Download::isAllowedRedirect (" https://example.com/a"));
    CHECK_FALSE (Download::isAllowedRedirect ("https://example.com/a b"));
    CHECK_FALSE (Download::isAllowedRedirect ("https://example.com/a\n"));
    CHECK_FALSE (Download::isAllowedRedirect ("https://example.com/a\x01"));
    CHECK_FALSE (Download::isAllowedRedirect (juce::String::fromUTF8 ("https://example.com/a\xc2\x85")));     // NEL, a C1 control
    CHECK_FALSE (Download::isAllowedRedirect (juce::String::fromUTF8 ("https://example.com/a\xe2\x80\xa8"))); // a line separator
    CHECK (Download::isAllowedRedirect ("https://example.com/a%20b"));
}

TEST_CASE ("A download into memory takes the same redirects and cap, and writes nothing")
{
    phazite::test::TemporaryFolder temp;
    const auto bytes = makeBytes (3000);
    Server server;
    server.answers["https://example.com/latest/phazite-update.json"] = { 302, "https://assets.example.com/update" };
    server.answers["https://assets.example.com/update"] = { 200, {}, bytes };
    server.answers["https://example.com/insecure"] = { 302, "http://assets.example.com/update" };

    Download download;
    const auto fetchUpdate = [&] (const char* address, juce::int64 cap)
    { return download.fetchToMemory (juce::URL (address), { .maxSize = cap, .open = server.getOpener() }); };

    const auto whole = fetchUpdate ("https://example.com/latest/phazite-update.json", 3000);
    REQUIRE (whole.arrived());
    CHECK (whole.bytes == bytes);
    CHECK (whole.size == 3000);
    CHECK (whole.sha256 == juce::SHA256 (bytes).toHexString());
    CHECK (whole.file == nullptr);

    // Past the cap: stopped, and nothing kept.
    const auto large = fetchUpdate ("https://example.com/latest/phazite-update.json", 2999);
    CHECK (large.problem == Problem::tooLarge);
    CHECK (large.bytes.isEmpty());

    // A redirect to HTTP: refused, and never asked for.
    server.asked.clear();
    CHECK (fetchUpdate ("https://example.com/insecure", 3000).problem == Problem::refusedRedirect);
    CHECK (server.asked == juce::StringArray ("https://example.com/insecure"));

    // A local file's address, as the tests of the update check give one.
    const auto source = temp.folder.getChildFile ("phazite-update.json");
    REQUIRE (source.replaceWithData (bytes.getData(), bytes.getSize()));
    CHECK (download.fetchToMemory (juce::URL (source), { .maxSize = 3000 }).bytes == bytes);
    CHECK (listFiles (temp.folder) == juce::StringArray ("phazite-update.json"));
}

TEST_CASE ("A part file left by a download that didn't finish ends as exactly the bytes downloaded")
{
    phazite::test::TemporaryFolder temp;
    const auto source = temp.folder.getChildFile ("Source.bin");
    const auto bytes = makeBytes (70 * 1024);
    REQUIRE (source.replaceWithData (bytes.getData(), bytes.getSize()));
    const auto folder = temp.folder.getChildFile ("Downloads");
    REQUIRE (folder.createDirectory().wasOk());
    const auto target = folder.getChildFile ("Sounds.zip");

    // Longer than the download, and different.
    const auto leftover = makeBytes (200 * 1024);
    std::vector<char> reversed (static_cast<const char*> (leftover.getData()),
                                static_cast<const char*> (leftover.getData()) + leftover.getSize());
    std::reverse (reversed.begin(), reversed.end());
    REQUIRE (folder.getChildFile ("Sounds.zip.part").replaceWithData (reversed.data(), reversed.size()));

    Download download;
    const auto result = download.fetch (juce::URL (source), target, { .maxSize = (juce::int64) bytes.getSize() });
    REQUIRE (result.arrived());
    CHECK (result.file->getFile().getSize() == (juce::int64) bytes.getSize());
    CHECK (result.file->getFile().hasIdenticalContentTo (source));
    CHECK (result.sha256 == juce::SHA256 (result.file->getFile()).toHexString());
}
