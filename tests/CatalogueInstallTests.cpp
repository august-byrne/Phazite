// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue's installs (services/CatalogueInstalls.h): the unpacker alone, refusing an archive for each thing a zip from
// the network could say of itself; an install from a local file (as tests give downloads) or a stand-in server, checked
// byte for byte, all or nothing; Remove and Update; and, end to end, the tests' real VST3 zipped as a maker's release,
// installed, found by the plug-in scan in a helper, and removed. Nothing here reaches the internet; the catalogue's own
// archives are downloaded by the catalogue-online suite alone, which ctest skips.
#include "CatalogueTestHelpers.h"
#include "HeldFile.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "model/project/internal/ProjectContext.h"
#include "player/engine/EngineContext.h"
#include "player/plugins/PluginFiles.h"
#include "player/plugins/internal/PluginInstances.h"
#include "services/CatalogueInstalls.h"
#include "vst3/TestVst3s.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <optional>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <winioctl.h>
#endif

using phazite::CatalogueArchive;
using phazite::PluginInstalls;
using phazite::test::makeArchive;
using phazite::test::makeEntry;
using phazite::test::writeZip;
using phazite::test::ZipItem;
using Work = PluginInstalls::Work;

namespace
{
juce::Result unpack (const juce::File& zipFile, const CatalogueArchive& archive, const juce::File& into, phazite::UnpackLimits limits = {})
{
    juce::ZipFile zip (zipFile);
    return phazite::unpackArchive (zip, archive, into, {}, limits);
}

// A release's zip with one more entry, or one of its entries changed.
std::vector<ZipItem> withItem (ZipItem item)
{
    auto items = phazite::test::makeReleaseItems();
    items.push_back (std::move (item));
    return items;
}

// What every refusal must leave: nothing written but in the folder it unpacked into. A refusal by the archive's list alone
// (its names, links, counts and declared sizes) writes nothing there either, and checkArchive() refuses the same; one by
// what a file holds, found only as it is read, may leave what came before it there (which an install throws away with its
// staging folder), and checkArchive(), which reads no file, passes it.
void checkRefused (const std::vector<ZipItem>& items, const juce::String& why, bool byItsList = true, phazite::UnpackLimits limits = {})
{
    phazite::test::TemporaryFolder temp;
    const auto zip = writeZip (temp.folder.getChildFile ("Release.zip"), items);
    const auto into = temp.folder.getChildFile ("Into");
    REQUIRE (into.createDirectory().wasOk());

    const auto result = unpack (zip, makeArchive (zip), into, limits);
    CHECK (result.failed());
    CHECK_MESSAGE (result.getErrorMessage().contains (why), result.getErrorMessage());

    // Nothing beside it, and nothing above.
    CHECK (temp.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 2);
    CHECK_FALSE (temp.folder.getChildFile ("Evil.txt").exists());
    CHECK_FALSE (temp.folder.getParentDirectory().getChildFile ("Evil.txt").exists());

    if (byItsList)
        CHECK (phazite::test::listFiles (into).isEmpty());

    juce::ZipFile again (zip);
    CHECK (phazite::checkArchive (again, makeArchive (zip), limits).failed() == byItsList);
}

struct StandInConnection final : phazite::Download::Connection
{
    StandInConnection (int s, std::unique_ptr<juce::InputStream> b)
        : status (s),
          body (std::move (b))
    {
    }

    bool connect() override { return true; }
    int getStatusCode() override { return status; }
    juce::String getLocation() override { return {}; }
    juce::InputStream& getBody() override { return *body; }

    // As a web connection's cancel ends a read that waits: the body's wait (Stalling) wakes.
    void cancel() override
    {
        if (wakes != nullptr)
            wakes->signal();
    }

    int status;
    std::unique_ptr<juce::InputStream> body;
    juce::WaitableEvent* wakes = nullptr; // what a cancel signals, if anything
};

// A body that gives a block, then waits as a network does until its connection is cancelled.
struct Stalling final : juce::InputStream
{
    explicit Stalling (juce::WaitableEvent& c)
        : cancelled (c)
    {
    }

    int read (void* destination, int wanted) override
    {
        if (! gaveBlock)
        {
            gaveBlock = true;
            std::memset (destination, 1, (size_t) wanted);
            return wanted;
        }

        waiting = true;
        cancelled.wait (phazite::test::hangTimeout);
        return 0;
    }

    juce::int64 getTotalLength() override { return -1; }
    bool isExhausted() override { return false; }
    juce::int64 getPosition() override { return 0; }
    bool setPosition (juce::int64) override { return false; }

    juce::WaitableEvent& cancelled;
    bool gaveBlock = false;
    std::atomic<bool> waiting { false };
};

bool waitForInstalls (const PluginInstalls& installs)
{
    return phazite::test::runTimersUntil ([&installs] { return installs.getWork() == Work::none; });
}

// A test's own folder of installs, the zip of a release in it, and its entry.
struct Release
{
    phazite::test::TemporaryFolder temp;
    const juce::File folder = temp.folder.getChildFile ("Plug-ins");
    const juce::File work = temp.folder.getChildFile ("Plug-ins (work)"); // where it works, by default
    const juce::File zip = writeZip (temp.folder.getChildFile ("Release.zip"), phazite::test::makeReleaseItems());
    const phazite::CatalogueEntry entry = makeEntry ("test-plugin", { makeArchive (zip) });

    PluginInstalls::Options getOptions() const
    {
        return { .folder = folder,
                 .catalogue = { .entries = { entry }, .leftOut = 0, .problems = {} },
                 .discard = phazite::PluginInstalls::deleteInstead };
    }
};

// What the row says when a file of what it would remove or replace is held open.
constexpr const char* inUse =
    "Phazite or another program has one of its files open: close the projects that use it and any window on its folder, "
    "and try again.";

#if JUCE_WINDOWS
// A reparse point's header of a tag that is neither a junction's nor a symbolic link's: a third party's, as a cloud file's
// placeholder has (which a test can't make), with a GUID of the test's own.
REPARSE_GUID_DATA_BUFFER makeOtherReparseHeader()
{
    REPARSE_GUID_DATA_BUFFER header {};
    header.ReparseTag = 0x00003456; // not Microsoft's (bit 31), no name surrogate (bit 29)
    header.ReparseDataLength = 0;
    header.ReparseGuid = { 0x6c0c8a2e, 0x4a4d, 0x4f6b, { 0x9e, 0x1d, 0x50, 0x68, 0x61, 0x7a, 0x69, 0x74 } };
    return header;
}

// Makes an empty folder such a reparse point (set == true), or takes it off: whether it worked.
bool setOtherReparsePoint (const juce::File& folder, bool set)
{
    const auto handle = CreateFileW (folder.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);

    if (handle == INVALID_HANDLE_VALUE)
        return false;

    auto header = makeOtherReparseHeader();
    DWORD returned = 0;
    const auto done = DeviceIoControl (handle, set ? FSCTL_SET_REPARSE_POINT : FSCTL_DELETE_REPARSE_POINT, &header,
                                       REPARSE_GUID_DATA_BUFFER_HEADER_SIZE, nullptr, 0, &returned, nullptr)
                      != 0;
    CloseHandle (handle);
    return done;
}
#endif

// What an install of the release writes, in listFiles()'s order.
const juce::StringArray installedFiles { "LICENSE", "Other.vst3", "Test Plugin.vst3/Contents/Resources/moduleinfo.json",
                                         "Test Plugin.vst3/Contents/x86_64-win/Test Plugin.vst3", "installed.json" };

// A server whose answer gives a block, then waits as a network does until it is cancelled.
struct StallingServer
{
    juce::WaitableEvent cancelled;
    Stalling* body = nullptr;
    std::unique_ptr<phazite::Download::Connection> connection;

    StallingServer()
    {
        auto stalling = std::make_unique<Stalling> (cancelled);
        body = stalling.get();
        auto standIn = std::make_unique<StandInConnection> (200, std::move (stalling));
        standIn->wakes = &cancelled;
        connection = std::move (standIn);
    }

    phazite::Download::Opener getOpener()
    {
        return [this] (const juce::URL&) { return std::move (connection); };
    }

    bool waitUntilWaiting() const
    {
        return phazite::test::runTimersUntil ([this] { return body->waiting.load(); });
    }
};

// The release's entry at a GitHub address, of a size larger than any block.
phazite::CatalogueEntry atServer (const phazite::CatalogueEntry& entry)
{
    auto archive = entry.archives.front();
    archive.url = juce::URL ("https://github.com/maker/test-plugin/releases/download/v1.0/test.zip");
    archive.size = 10 << 20;
    return makeEntry (entry.id, { archive });
}

// What the plug-in list's scan finds in a folder: every VST3 under it, at any depth, as JUCE's VST3 format walks it.
juce::StringArray scanFinds (const juce::File& folder)
{
    juce::VST3PluginFormat format;
    return format.searchPathsForPlugins (juce::FileSearchPath (folder.getFullPathName()), true, false);
}

// Waits on the job's thread, as a step of an install that takes long, until the job is asked to stop.
void waitUntilAskedToStop()
{
    const auto since = juce::Time::getMillisecondCounter();

    while (! juce::Thread::currentThreadShouldExit()
           && juce::Time::getMillisecondCounter() - since < (juce::uint32) phazite::test::hangTimeout)
        juce::Thread::sleep (1);
}

// The tests' real VST3 effect, zipped as a maker's release: the plug-in under a folder, beside a program that is never
// written; and its entry.
phazite::CatalogueEntry zipTestEffect (const juce::File& zipFile)
{
    const juce::File plugin (PHAZITE_TEST_VST3_EFFECT);
    REQUIRE (plugin.exists());
    juce::ZipFile::Builder builder;
    const auto inZip = "Effect-1.0/VST3/" + plugin.getFileName();

    if (plugin.isDirectory())
        for (const auto& each : juce::RangedDirectoryIterator (plugin, true, "*", juce::File::findFiles))
            builder.addFile (each.getFile(), 0, inZip + "/" + each.getFile().getRelativePathFrom (plugin).replaceCharacter ('\\', '/'));
    else
        builder.addFile (plugin, 0, inZip);

    builder.addEntry (std::make_unique<juce::MemoryInputStream> ("a program", 9, false), 0, "Effect-1.0/Effect.exe",
                      juce::Time::getCurrentTime());

    {
        juce::FileOutputStream out (zipFile);
        REQUIRE (builder.writeToStream (out, nullptr));
    }

    return makeEntry ("test-effect", { makeArchive (zipFile, { inZip }, {}) });
}

// The type of the tests' effect installed in the folder, as the device lists offer it: its file; none if it isn't offered.
juce::String findOfferedIn (phazite::EngineContext& engine, const juce::File& folder)
{
    for (const auto& type : engine.getDeviceTypes())
        if (type.name == phazite::test::vst3::effect::name && juce::File (type.identity.identifier).isAChildOf (folder))
            return type.identity.identifier;

    return {};
}
} // namespace

//==============================================================================
TEST_CASE ("The unpacker writes only the archive's listed plug-ins and its licence, each by its last name, and nothing else")
{
    phazite::test::TemporaryFolder temp;
    const auto zip = writeZip (temp.folder.getChildFile ("Release.zip"), phazite::test::makeReleaseItems());
    const auto into = temp.folder.getChildFile ("Into");
    REQUIRE (into.createDirectory().wasOk());

    const auto result = unpack (zip, makeArchive (zip), into);
    REQUIRE_MESSAGE (result.wasOk(), result.getErrorMessage());

    auto expected = installedFiles;
    expected.removeString ("installed.json");
    CHECK (phazite::test::listFiles (into) == expected);
    CHECK (into.getChildFile ("Test Plugin.vst3/Contents/x86_64-win/Test Plugin.vst3").loadFileAsString() == "the binary");
    CHECK (into.getChildFile ("Other.vst3").loadFileAsString() == "a single file");
    CHECK (into.getChildFile ("LICENSE").loadFileAsString() == "the licence's text");
    CHECK_FALSE (into.getChildFile ("Test Plugin.exe").exists()); // the program and the installer stay in the zip
    CHECK_FALSE (into.getChildFile ("Setup.exe").exists());

    // Without a licence file listed, none is written.
    const auto plain = temp.folder.getChildFile ("Plain");
    REQUIRE (plain.createDirectory().wasOk());
    REQUIRE (unpack (zip, makeArchive (zip, { "Test/VST3/Other.vst3" }, {}), plain).wasOk());
    CHECK (phazite::test::listFiles (plain) == juce::StringArray ("Other.vst3"));
}

TEST_CASE ("The unpacker reads '\\' in an entry's name as a separator, as zips made on Windows write it")
{
    auto items = phazite::test::makeReleaseItems();

    for (auto& item : items)
        item.name = item.name.replaceCharacter ('/', '\\');

    phazite::test::TemporaryFolder temp;
    const auto zip = writeZip (temp.folder.getChildFile ("Release.zip"), items);
    const auto into = temp.folder.getChildFile ("Into");
    REQUIRE (into.createDirectory().wasOk());
    REQUIRE (unpack (zip, makeArchive (zip), into).wasOk());

    auto expected = installedFiles;
    expected.removeString ("installed.json");
    CHECK (phazite::test::listFiles (into) == expected);
}

TEST_CASE ("The unpacker refuses a whole archive for any name, link, count or size in it it can't trust")
{
    using phazite::test::textBytes;

    SUBCASE ("a name that climbs out of the folder")
    {
        checkRefused (withItem ({ .name = "../Evil.txt", .data = textBytes ("x") }), "leads outside");
        checkRefused (withItem ({ .name = "Test/../../Evil.txt", .data = textBytes ("x") }), "leads outside");
        checkRefused (withItem ({ .name = "Test\\..\\..\\Evil.txt", .data = textBytes ("x") }), "leads outside");
        checkRefused (withItem ({ .name = "Test/VST3/Test Plugin.vst3/../../../../Evil.txt", .data = textBytes ("x") }), "leads outside");
    }

    SUBCASE ("a full path, a drive or a stream")
    {
        checkRefused (withItem ({ .name = "/Evil.txt", .data = textBytes ("x") }), "full path");
        checkRefused (withItem ({ .name = "\\Evil.txt", .data = textBytes ("x") }), "full path");
        checkRefused (withItem ({ .name = "C:/Evil.txt", .data = textBytes ("x") }), "full path");
        checkRefused (withItem ({ .name = "C:Evil.txt", .data = textBytes ("x") }), "full path");
        checkRefused (withItem ({ .name = "Test/LICENSE:stream", .data = textBytes ("x") }), "full path");
        checkRefused (withItem ({ .name = "\\\\server\\share\\Evil.txt", .data = textBytes ("x") }), "full path");
    }

    SUBCASE ("a device's name, or a part that ends in a dot or a space")
    {
        checkRefused (withItem ({ .name = "Test/CON", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/nul.txt", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/COM1/a", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/CONIN$", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/conout$", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/CONIN$.txt", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/a.", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/a /b", .data = textBytes ("x") }), "device");
        checkRefused (withItem ({ .name = "Test/.../b", .data = textBytes ("x") }), "leads outside");
    }

    SUBCASE ("a control character, or no name")
    {
        checkRefused (withItem ({ .name = "Test/a\x01"
                                          "b",
                                  .data = textBytes ("x") }),
                      "control character");
        checkRefused (withItem ({ .name = "", .data = textBytes ("x") }), "no name");
    }

    SUBCASE ("a link, even one never taken")
    {
        checkRefused (withItem ({ .name = "Test/Link", .data = textBytes ("../../Evil"), .link = true }), "is a link");
        checkRefused (withItem ({ .name = "Test/VST3/Test Plugin.vst3/Contents/Link", .data = textBytes ("/etc"), .link = true }),
                      "is a link");
    }

    SUBCASE ("two files of one name, in any case")
    {
        checkRefused (withItem ({ .name = "Test/LICENSE", .data = textBytes ("again") }), "two files");
        checkRefused (withItem ({ .name = "test/license", .data = textBytes ("again") }), "two files");
        checkRefused (withItem ({ .name = "Test/./LICENSE", .data = textBytes ("again") }), "two files");
    }

    SUBCASE ("a file taken over what says what is installed")
    {
        phazite::test::TemporaryFolder temp;
        const auto zip =
            writeZip (temp.folder.getChildFile ("Release.zip"), withItem ({ .name = "Test/installed.json", .data = textBytes ("{}") }));
        const auto into = temp.folder.getChildFile ("Into");
        REQUIRE (into.createDirectory().wasOk());
        CHECK (unpack (zip, makeArchive (zip, { "Test/VST3/Other.vst3" }, "Test/installed.json"), into).failed());
        CHECK (phazite::test::listFiles (into).isEmpty());
    }

    SUBCASE ("more entries than the limit")
    {
        checkRefused (phazite::test::makeReleaseItems(), "more than 5 files", true, { .maxEntries = 5 });

        // At the limit of 20,000 itself, with entries of no bytes.
        auto items = phazite::test::makeReleaseItems();

        while ((int) items.size() <= phazite::UnpackLimits {}.maxEntries)
            items.push_back ({ .name = "Test/Many/" + juce::String ((int) items.size()), .data = {} });

        checkRefused (items, "more than 20000 files");
    }

    SUBCASE ("more bytes, as the archive says, than the limit")
    {
        checkRefused (phazite::test::makeReleaseItems(), "larger than", true, { .maxBytes = 20 });

        // What it says of an entry never taken doesn't count.
        auto items = withItem ({ .name = "Test/Large.bin", .data = textBytes ("x"), .declaredSize = 1000000 });
        phazite::test::TemporaryFolder temp;
        const auto zip = writeZip (temp.folder.getChildFile ("Release.zip"), items);
        const auto into = temp.folder.getChildFile ("Into");
        REQUIRE (into.createDirectory().wasOk());
        juce::ZipFile reading (zip);
        CHECK (phazite::checkArchive (reading, makeArchive (zip), { .maxBytes = 1000 }).wasOk());
    }

    SUBCASE ("an entry that holds more than the archive says, stored or deflated: refused where it goes past")
    {
        const auto binary = "Test/VST3/Test Plugin.vst3/Contents/x86_64-win/Test Plugin.vst3";

        for (const auto deflated : { false, true })
        {
            CAPTURE (deflated);
            auto items = phazite::test::makeReleaseItems();

            for (auto& item : items)
            {
                if (item.name == binary)
                {
                    item.data = textBytes (juce::String::repeatedString ("more than it says ", 1000));
                    item.deflated = deflated;
                    item.declaredSize = 10;
                }
            }

            checkRefused (items, "holds more than the archive says", false);
        }
    }

    SUBCASE ("an entry that holds less than the archive says")
    {
        auto items = phazite::test::makeReleaseItems();

        for (auto& item : items)
            if (item.name == "Test/LICENSE")
                item.declaredSize = 100000;

        checkRefused (items, "cut short", false);
    }

    SUBCASE ("a listed plug-in or licence the archive doesn't hold")
    {
        phazite::test::TemporaryFolder temp;
        const auto zip = writeZip (temp.folder.getChildFile ("Release.zip"), phazite::test::makeReleaseItems());
        const auto into = temp.folder.getChildFile ("Into");
        REQUIRE (into.createDirectory().wasOk());

        auto result = unpack (zip, makeArchive (zip, { "Test/VST3/Other.vst3", "Test/VST3/Missing.vst3" }), into);
        CHECK (result.getErrorMessage().contains ("doesn't hold Test/VST3/Missing.vst3"));
        result = unpack (zip, makeArchive (zip, { "Test/VST3/Other.vst3" }, "Test/COPYING"), into);
        CHECK (result.getErrorMessage().contains ("doesn't hold Test/COPYING"));
        result = unpack (zip, makeArchive (zip, { "test/vst3/other.vst3" }), into); // a path is matched as it is written
        CHECK (result.failed());
        CHECK (phazite::test::listFiles (into).isEmpty());
    }
}

TEST_CASE ("The unpacker stops when asked, between blocks")
{
    phazite::test::TemporaryFolder temp;
    const auto zip = writeZip (temp.folder.getChildFile ("Release.zip"), phazite::test::makeReleaseItems());
    const auto into = temp.folder.getChildFile ("Into");
    REQUIRE (into.createDirectory().wasOk());

    juce::ZipFile reading (zip);
    const auto result = phazite::unpackArchive (reading, makeArchive (zip), into, [] { return true; });
    CHECK (result.getErrorMessage().contains ("stopped"));
}

//==============================================================================
TEST_CASE ("An install downloads the archive, checks it byte for byte, and puts its plug-ins in a folder of their own, all or "
           "nothing")
{
    Release release;
    PluginInstalls installs (release.getOptions());
    CHECK (installs.getInstalled().empty());
    CHECK_FALSE (installs.hasInstalledThisSession());
    REQUIRE (installs.canInstall (release.entry));

    installs.install (release.entry);
    CHECK (installs.getWork() == Work::downloading);
    CHECK (installs.getWorkId() == "test-plugin");
    REQUIRE (waitForInstalls (installs));
    CHECK (installs.getError() == "");

    const auto target = release.folder.getChildFile ("test-plugin");
    CHECK (phazite::test::listFiles (target) == installedFiles);
    CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1); // no zip, .part or staging
    CHECK (installs.hasInstalledThisSession());

    const auto installed = installs.findInstalled ("test-plugin");
    REQUIRE (installed.has_value());
    CHECK (installed->version == "1.0");
    CHECK (installed->sha256 == release.entry.archives.front().sha256);
    CHECK (installed->plugins == juce::StringArray { "Test Plugin.vst3", "Other.vst3" });

    // What is installed is what installed.json says, read again by another.
    PluginInstalls later (release.getOptions());
    CHECK (later.findInstalled ("test-plugin").has_value());
    CHECK_FALSE (later.hasInstalledThisSession());

    // An installed.json that says what isn't so is read as nothing installed.
    const auto record = target.getChildFile ("installed.json");
    const auto saved = record.loadFileAsString();

    for (const auto& wrong : { saved.replace ("\"test-plugin\"", "\"other\""), saved.replace ("Other.vst3", "../Other.vst3"),
                               saved.replace (installed->sha256, "nothing"), juce::String ("[]"), juce::String ("not JSON") })
    {
        CAPTURE (wrong);
        REQUIRE (record.replaceWithText (wrong));
        CHECK_FALSE (PluginInstalls::readInstalled (target).has_value());
    }
}

TEST_CASE ("An install whose download isn't the archive the catalogue pins installs nothing, and says why")
{
    Release release;
    const auto check = [&release] (const phazite::CatalogueEntry& entry, const juce::String& why)
    {
        PluginInstalls installs (release.getOptions());
        installs.install (entry);
        REQUIRE (waitForInstalls (installs));
        CHECK_MESSAGE (installs.getError().contains (why), installs.getError());
        CHECK (installs.getErrorId() == "test-plugin");
        CHECK (installs.getInstalled().empty());
        CHECK (phazite::test::listFiles (release.folder).isEmpty()); // no zip, no .part, no plug-in
        CHECK_FALSE (release.folder.getChildFile ("test-plugin").exists());
        CHECK_FALSE (release.folder.getChildFile ("test-plugin (installing)").exists());
    };

    auto archive = release.entry.archives.front();

    archive.size = release.zip.getSize() + 10;
    check (makeEntry ("test-plugin", { archive }), "stopped before it finished");

    archive.size = release.zip.getSize() - 10;
    check (makeEntry ("test-plugin", { archive }), "larger than Test Plugin");

    archive.size = release.zip.getSize();
    archive.sha256 = juce::String::repeatedString ("0", 64);
    check (makeEntry ("test-plugin", { archive }), "damaged");

    archive = release.entry.archives.front();
    archive.url = juce::URL (release.temp.folder.getChildFile ("Missing.zip"));
    check (makeEntry ("test-plugin", { archive }), "There is no");

    // The right bytes, but an archive Phazite won't unpack.
    const auto evil = writeZip (release.temp.folder.getChildFile ("Evil.zip"),
                                withItem ({ .name = "../Evil.txt", .data = phazite::test::textBytes ("x") }));
    check (makeEntry ("test-plugin", { makeArchive (evil) }), "Phazite didn't install Test Plugin");
    CHECK_FALSE (release.temp.folder.getChildFile ("Evil.txt").exists());
}

TEST_CASE ("An install answered by a server that refuses says so, and one cancelled while it downloads installs nothing")
{
    Release release;
    const auto entry = atServer (release.entry);

    SUBCASE ("a refusal")
    {
        auto options = release.getOptions();
        options.open = [] (const juce::URL&) -> std::unique_ptr<phazite::Download::Connection>
        { return std::make_unique<StandInConnection> (404, std::make_unique<juce::MemoryInputStream> (nullptr, 0, false)); };
        PluginInstalls installs (std::move (options));
        installs.install (entry);
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError() == "github.com answered 404 instead of sending Test Plugin. Try again later, or open its page.");
        CHECK (phazite::test::listFiles (release.folder).isEmpty());
    }

    SUBCASE ("Cancel")
    {
        StallingServer server;
        auto options = release.getOptions();
        options.open = server.getOpener();
        PluginInstalls installs (std::move (options));

        installs.install (entry);
        REQUIRE (server.waitUntilWaiting());
        CHECK (installs.getWork() == Work::downloading);
        CHECK (phazite::test::runTimersUntil ([&installs] { return installs.getProgress() > 0.0; }));
        installs.cancel();
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError() == ""); // cancelled: nothing is wrong
        CHECK (installs.getInstalled().empty());
        CHECK (phazite::test::listFiles (release.folder).isEmpty());
        CHECK (phazite::test::listFiles (release.work).isEmpty());
    }
}

TEST_CASE ("A Cancel that comes once the download has arrived, as it is unpacked, is a cancel: nothing installed, nothing wrong")
{
    Release release;
    PluginInstalls* installing = nullptr;
    auto options = release.getOptions();
    options.hooks.downloaded = [&installing] { installing->cancel(); }; // between the download's check and the unpacking
    PluginInstalls installs (std::move (options));
    installing = &installs;

    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));
    CHECK_MESSAGE (installs.getError() == "", installs.getError());
    CHECK (installs.getErrorId() == "");
    CHECK (installs.getInstalled().empty());
    CHECK (phazite::test::listFiles (release.folder).isEmpty());
    CHECK (phazite::test::listFiles (release.work).isEmpty());
}

//==============================================================================
TEST_CASE ("A scan while an install unpacks finds nothing of it: the install works in a folder beside the plug-ins' that no "
           "scan looks in")
{
    Release release;
    std::atomic<bool> paused { false };
    juce::WaitableEvent resume;
    auto options = release.getOptions();
    options.hooks.unpacked = [&paused, &resume]
    {
        paused = true;
        resume.wait (phazite::test::hangTimeout);
    };

    PluginInstalls installs (std::move (options));
    CHECK (installs.getWorkFolder() == release.work);
    const juce::ScopeGuard goOn { [&resume] { resume.signal(); } }; // before the installs go, whatever fails

    installs.install (release.entry);
    REQUIRE (phazite::test::runTimersUntil ([&paused] { return paused.load(); }));

    // Unpacked whole, but where no scan looks.
    CHECK (scanFinds (release.folder).isEmpty());
    CHECK (phazite::test::listFiles (release.folder).isEmpty());
    CHECK (scanFinds (release.work).size() == 2);

    resume.signal();
    REQUIRE (waitForInstalls (installs));
    CHECK (installs.getError() == "");
    CHECK (scanFinds (release.folder).size() == 2);
    CHECK (phazite::test::listFiles (release.work).isEmpty());
}

TEST_CASE ("What a run that was stopped by force left in the work folder is thrown away off the message thread, as Phazite starts "
           "and before each job, and is never scanned")
{
    Release release;

    // As a crash leaves them: an unpacking, a download, a copy set aside to be thrown away (two of them for one entry).
    const auto plant = [&release]
    {
        for (const auto* name : { "test-plugin (installing)/Test Plugin.vst3/Contents/half", "test-plugin (removing)/Other.vst3",
                                  "other (removing) (2)/Other.vst3/x", "test-plugin.zip.part", "test-plugin.zip" })
        {
            const auto file = release.work.getChildFile (name);
            REQUIRE (file.getParentDirectory().createDirectory().wasOk());
            REQUIRE (file.replaceWithText ("left"));
        }
    };

    std::atomic<bool> onMessageThread { false };
    auto options = release.getOptions();
    options.discard = [&onMessageThread] (const juce::File& old)
    {
        if (juce::MessageManager::getInstance()->isThisTheMessageThread())
            onMessageThread = true;

        return old.deleteRecursively();
    };

    plant();

    {
        PluginInstalls starting (options);
        CHECK (phazite::test::runTimersUntil ([&release] { return phazite::test::listFiles (release.work).isEmpty(); }));
        CHECK (scanFinds (release.folder).isEmpty());
    }

    plant();
    PluginInstalls installs (options);
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));
    CHECK (installs.getError() == "");
    CHECK (phazite::test::listFiles (release.work).isEmpty());
    CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
    CHECK (scanFinds (release.folder).size() == 2); // the new version's plug-ins alone
    CHECK_FALSE (onMessageThread.load());
}

TEST_CASE ("What can't go to the recycle bin stays whole in the work folder, which no scan looks in, and the page says where")
{
    Release release;
    auto options = release.getOptions();
    options.discard = [] (const juce::File&) { return false; };
    PluginInstalls installs (std::move (options));
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));
    REQUIRE (installs.getError() == "");
    const auto aside = release.work.getChildFile ("test-plugin (removing)");

    SUBCASE ("Remove")
    {
        installs.remove ("test-plugin");
        REQUIRE (waitForInstalls (installs));
        CHECK_MESSAGE (installs.getError().contains ("Test Plugin is removed, but its files couldn't go to the recycle bin: they are in"),
                       installs.getError());
        CHECK (installs.getError().contains (aside.getFullPathName()));
        CHECK (installs.getErrorId() == "test-plugin");
        CHECK (installs.getInstalled().empty());
        CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).isEmpty());
    }

    SUBCASE ("Update")
    {
        installs.install (makeEntry ("test-plugin", { makeArchive (release.zip) }, "2.0"));
        REQUIRE (waitForInstalls (installs));
        CHECK_MESSAGE (installs.getError().contains ("Test Plugin is installed, but the files of the version before couldn't go to "
                                                     "the recycle bin: they are in"),
                       installs.getError());
        CHECK (installs.getError().contains (aside.getFullPathName()));
        CHECK (installs.findInstalled ("test-plugin").value_or (PluginInstalls::Installed {}).version == "2.0");
        CHECK (phazite::test::listFiles (release.folder.getChildFile ("test-plugin")) == installedFiles);
    }

    // Whole, never half deleted; and a next job, which tries the bin again, leaves it whole while it still can't.
    CHECK (phazite::test::listFiles (aside) == installedFiles);
    CHECK (scanFinds (release.folder).size() == (installs.findInstalled ("test-plugin").has_value() ? 2 : 0)); // what is installed alone
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));
    CHECK (phazite::test::listFiles (aside) == installedFiles);
}

TEST_CASE ("Remove and Update refuse an entry's folder that is a link to another place (a junction another program made), and "
           "follow nothing")
{
    Release release;
    PluginInstalls installs (release.getOptions());
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));

    const auto target = release.folder.getChildFile ("test-plugin");
    const auto elsewhere = release.temp.folder.getChildFile ("Elsewhere");
    REQUIRE (target.moveFileTo (elsewhere));
    REQUIRE (phazite::test::linkFolder (target, elsewhere));
    REQUIRE (target.isSymbolicLink());

    for (const auto update : { false, true })
    {
        CAPTURE (update);

        if (update)
            installs.install (makeEntry ("test-plugin", { makeArchive (release.zip) }, "2.0"));
        else
            installs.remove ("test-plugin");

        REQUIRE (waitForInstalls (installs));
        CHECK_MESSAGE (installs.getError().contains ("is a link to another place"), installs.getError());
        CHECK (target.isSymbolicLink());
        CHECK (phazite::test::listFiles (elsewhere) == installedFiles);
        CHECK (phazite::test::listFiles (release.work).isEmpty());
        CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
    }
}

TEST_CASE ("A link to another place is a junction or a symbolic link: never a folder or a file of its own, nor a reparse point "
           "of another kind (a cloud file's placeholder)")
{
    phazite::test::TemporaryFolder temp;
    const auto folder = temp.folder.getChildFile ("Folder");
    const auto file = temp.folder.getChildFile ("File.txt");
    const auto link = temp.folder.getChildFile ("Link");
    REQUIRE (folder.createDirectory().wasOk());
    REQUIRE (file.replaceWithText ("text"));
    REQUIRE (phazite::test::linkFolder (link, folder));

    CHECK (phazite::isLinkElsewhere (link));
    CHECK_FALSE (phazite::isLinkElsewhere (folder));
    CHECK_FALSE (phazite::isLinkElsewhere (file));
    CHECK_FALSE (phazite::isLinkElsewhere (temp.folder.getChildFile ("Missing")));

#if JUCE_WINDOWS
    // A reparse point of a third party's tag, as OneDrive's folders are: JUCE calls it a link; it is the folder itself.
    const auto other = temp.folder.getChildFile ("Placeholder");
    REQUIRE (other.createDirectory().wasOk());
    REQUIRE (setOtherReparsePoint (other, true));
    CHECK (other.isSymbolicLink());
    CHECK_FALSE (phazite::isLinkElsewhere (other));
    CHECK (setOtherReparsePoint (other, false));
#endif
}

TEST_CASE ("A work folder that is a link to another place is tidied of nothing: what it leads to keeps all it holds")
{
    Release release;
    const auto elsewhere = release.temp.folder.getChildFile ("Elsewhere");
    const juce::StringArray held { "other (installing)/x", "other (removing)/y", "other.zip", "other.zip.part" };

    for (const auto& name : held)
    {
        const auto file = elsewhere.getChildFile (name);
        REQUIRE (file.getParentDirectory().createDirectory().wasOk());
        REQUIRE (file.replaceWithText ("someone else's"));
    }

    REQUIRE (phazite::test::linkFolder (release.work, elsewhere));
    PluginInstalls installs (release.getOptions());
    installs.remove ("test-plugin"); // nothing installed: a job all the same, after the start's tidy and with its own
    REQUIRE (waitForInstalls (installs));
    CHECK (phazite::test::listFiles (elsewhere) == held);
}

#if JUCE_WINDOWS
TEST_CASE ("Remove judges the files of an entry's own folder alone: a junction inside it is followed neither by the look for "
           "files held open nor by the removal")
{
    Release release;
    PluginInstalls installs (release.getOptions());
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));

    // A file of another's, held open without sharing: opened by the look, it would refuse the removal.
    const auto elsewhere = release.temp.folder.getChildFile ("Elsewhere");
    const auto held = elsewhere.getChildFile ("Held.bin");
    REQUIRE (elsewhere.createDirectory().wasOk());
    REQUIRE (held.replaceWithText ("someone else's"));
    REQUIRE (phazite::test::linkFolder (release.folder.getChildFile ("test-plugin/Inside"), elsewhere));

    {
        phazite::test::HeldFile holding (held);
        REQUIRE (holding.works());
        installs.remove ("test-plugin");
        REQUIRE (waitForInstalls (installs));
        CHECK_MESSAGE (installs.getError() == "", installs.getError());
    }

    CHECK_FALSE (release.folder.getChildFile ("test-plugin").exists());
    CHECK (held.loadFileAsString() == "someone else's");
    CHECK (phazite::test::listFiles (release.work).isEmpty());
}

// It leaves a folder of the test's own in the bin of whoever runs it, so ctest skips it: --test-suite=catalogue-recycle
// --no-skip runs it. The other tests give a discard of their own, which covers what calls it.
TEST_CASE ("Remove sends an entry's folder to the recycle bin (a folder of the test's own: it leaves \"test-plugin (removing)\" "
           "there, of 5 small files)"
           * doctest::test_suite ("catalogue-recycle") * doctest::skip())
{
    Release release;
    auto options = release.getOptions();
    options.discard = {};
    PluginInstalls installs (std::move (options));
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));

    installs.remove ("test-plugin");
    REQUIRE (waitForInstalls (installs));
    CHECK_MESSAGE (installs.getError() == "", installs.getError());
    CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).isEmpty());
    CHECK (release.work.findChildFiles (juce::File::findFilesAndDirectories, false).isEmpty());
}
#endif

TEST_CASE ("Phazite quitting in the middle of an install stops it there, leaves nothing where the scan looks but what is "
           "installed whole, and waits for nothing more")
{
    Release release;
    std::atomic<bool> reached { false };
    auto options = release.getOptions();
    const auto stopHere = [&reached]
    {
        reached = true;
        waitUntilAskedToStop();
    };

    SUBCASE ("as it unpacks")
    {
        options.hooks.downloaded = stopHere;
        std::optional<PluginInstalls> installs (std::in_place, options);
        installs->install (release.entry);
        REQUIRE (phazite::test::runTimersUntil ([&reached] { return reached.load(); }));
        installs.reset();

        CHECK (scanFinds (release.folder).isEmpty());
        CHECK (phazite::test::listFiles (release.folder).isEmpty());
        CHECK (phazite::test::listFiles (release.work).isEmpty());
    }

    // What it shows: the quit is heard while the job waits at the scan, the destructor returns, and what was put in place
    // stays whole. Not whether a scan begins after the quit: a scan of these files, which hold no plug-in, finds nothing
    // either way.
    SUBCASE ("as it scans")
    {
        options.engine = &phazite::test::getEngineContext();
        options.hooks.scanning = stopHere;
        std::optional<PluginInstalls> installs (std::in_place, options);
        installs->install (release.entry);
        REQUIRE (phazite::test::runTimersUntil ([&reached] { return reached.load(); }));
        installs.reset();

        CHECK (phazite::test::listFiles (release.folder.getChildFile ("test-plugin")) == installedFiles);
        CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
        CHECK (phazite::test::listFiles (release.work).isEmpty());
        CHECK (phazite::findPluginsIn (phazite::test::getEngineContext(), release.folder).isEmpty());
    }
}

TEST_CASE ("Remove takes an installed entry's folder away whole; an Update installs the new version, then removes the old")
{
    Release release;
    PluginInstalls installs (release.getOptions());
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));
    REQUIRE (installs.findInstalled ("test-plugin").has_value());

    SUBCASE ("Update")
    {
        // The new version: another zip, in which one of the plug-ins is gone.
        auto items = phazite::test::makeReleaseItems();
        items.erase (std::remove_if (items.begin(), items.end(), [] (const ZipItem& item) { return item.name == "Test/VST3/Other.vst3"; }),
                     items.end());
        const auto zip = writeZip (release.temp.folder.getChildFile ("Release 2.zip"), items);
        const auto newer = makeEntry ("test-plugin", { makeArchive (zip, { "Test/VST3/Test Plugin.vst3" }) }, "2.0");

        installs.install (newer);
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError() == "");
        const auto installed = installs.findInstalled ("test-plugin");
        REQUIRE (installed.has_value());
        CHECK (installed->version == "2.0");
        CHECK (installed->plugins == juce::StringArray ("Test Plugin.vst3"));
        CHECK_FALSE (release.folder.getChildFile ("test-plugin/Other.vst3").exists()); // the old version's whole folder went
        CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);

        // An update that fails leaves the version before as it was.
        auto broken = newer;
        broken.archives.front().sha256 = juce::String::repeatedString ("0", 64);
        installs.install (broken);
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError().contains ("damaged"));
        CHECK (installs.findInstalled ("test-plugin").value_or (PluginInstalls::Installed {}).version == "2.0");
        CHECK (release.folder.getChildFile ("test-plugin/Test Plugin.vst3").isDirectory());
    }

    SUBCASE ("Remove")
    {
        // The removal runs on a thread of its own and may be over before the next line: what it works on stays said.
        installs.remove ("test-plugin");
        CHECK (installs.getWorkId() == "test-plugin");
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError() == "");
        CHECK (installs.getInstalled().empty());
        CHECK (phazite::test::listFiles (release.folder).isEmpty());
        CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).isEmpty());
    }

#if JUCE_WINDOWS
    SUBCASE ("Remove and Update, while a file in it is held as a loaded plug-in's is: nothing half removed, and the page says why")
    {
        const auto held = release.folder.getChildFile ("test-plugin/Test Plugin.vst3/Contents/x86_64-win/Test Plugin.vst3");
        phazite::test::HeldFile holding (held);
        REQUIRE (holding.works());

        installs.remove ("test-plugin");
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError().contains (inUse));
        CHECK (installs.findInstalled ("test-plugin").has_value());

        installs.install (release.entry);
        REQUIRE (waitForInstalls (installs));
        CHECK (installs.getError().contains (inUse));
        CHECK (installs.findInstalled ("test-plugin").has_value());
        CHECK (release.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
        CHECK (phazite::test::listFiles (release.folder.getChildFile ("test-plugin")) == installedFiles);
    }
#endif
}

TEST_CASE ("An install does nothing while another is under way, nor for a link or an entry without a download here")
{
    Release release;
    StallingServer server;
    auto options = release.getOptions();
    options.open = server.getOpener();
    PluginInstalls installs (std::move (options));

    auto link = release.entry;
    link.kind = phazite::CatalogueEntry::Kind::link;
    link.archives.clear();
    CHECK_FALSE (installs.canInstall (link));
    installs.install (link);
    CHECK (installs.getWork() == Work::none);

    auto elsewhere = release.entry;
    elsewhere.archives.front().platform = "macos-arm64";
    CHECK_FALSE (installs.canInstall (elsewhere));

    // While one downloads, another install or a removal does nothing.
    installs.install (atServer (release.entry));
    REQUIRE (server.waitUntilWaiting());
    installs.remove ("test-plugin");
    installs.install (release.entry);
    CHECK (installs.getWork() == Work::downloading);
    installs.cancel();
    REQUIRE (waitForInstalls (installs));
    CHECK (installs.getInstalled().empty());

    // Once it is over, the next begins.
    installs.install (release.entry);
    REQUIRE (waitForInstalls (installs));
    CHECK (installs.findInstalled ("test-plugin").has_value());
}

//==============================================================================
TEST_CASE ("End to end: the tests' real VST3, zipped as a maker's release, installs, the plug-in scan finds it in a helper, "
           "and Remove takes it away")
{
    namespace vst3 = phazite::test::vst3;
    auto& engine = phazite::test::getEngineContext();
    phazite::test::TemporaryFolder temp;
    const auto entry = zipTestEffect (temp.folder.getChildFile ("Effect.zip"));
    const auto folder = temp.folder.getChildFile ("Plug-ins");
    PluginInstalls installs ({ .folder = folder,
                               .catalogue = { .entries = { entry }, .leftOut = 0, .problems = {} },
                               .engine = &engine,
                               .discard = PluginInstalls::deleteInstead });

    installs.install (entry);
    REQUIRE (waitForInstalls (installs));
    REQUIRE_MESSAGE (installs.getError() == "", installs.getError());
    CHECK_FALSE (folder.getChildFile ("test-effect/Effect.exe").exists());
    CHECK (phazite::findPluginsIn (engine, folder.getChildFile ("test-effect")) == juce::StringArray (vst3::effect::name));
    CHECK (findOfferedIn (engine, folder).isNotEmpty());

    installs.remove ("test-effect");
    REQUIRE (waitForInstalls (installs));
    CHECK (installs.getError() == "");
    CHECK_FALSE (folder.getChildFile ("test-effect").exists());
    CHECK (phazite::findPluginsIn (engine, folder).isEmpty());
    CHECK (findOfferedIn (engine, folder).isEmpty());
}

TEST_CASE ("End to end: Remove and Update, while a song's helper has the installed plug-in loaded, change nothing and say to "
           "close the projects that use it; once the song is closed, Remove takes it away")
{
    auto& engine = phazite::test::getEngineContext();
    phazite::test::TemporaryFolder temp;
    const auto entry = zipTestEffect (temp.folder.getChildFile ("Effect.zip"));
    const auto folder = temp.folder.getChildFile ("Plug-ins");
    const auto work = temp.folder.getChildFile ("Plug-ins (work)");
    const auto target = folder.getChildFile ("test-effect");
    PluginInstalls installs ({ .folder = folder,
                               .catalogue = { .entries = { entry }, .leftOut = 0, .problems = {} },
                               .engine = &engine,
                               .discard = PluginInstalls::deleteInstead });

    installs.install (entry);
    REQUIRE (waitForInstalls (installs));
    REQUIRE_MESSAGE (installs.getError() == "", installs.getError());
    const auto type = findOfferedIn (engine, folder);
    REQUIRE (type.isNotEmpty());
    const auto files = phazite::test::listFiles (target);

    {
        phazite::test::TestSong song;
        const auto effect = song.addEffect (song.firstTrack, type.toRawUTF8());
        const auto* loaded = phazite::findSong (song.context);
        REQUIRE (loaded != nullptr);
        REQUIRE (phazite::findPluginInstance (*loaded, effect) != nullptr); // made in the tests' helper, from the installed file

        installs.remove ("test-effect");
        REQUIRE (waitForInstalls (installs));
        const auto removing = installs.getError();
        MESSAGE ("Remove, while a helper has it loaded: " << (removing.isEmpty() ? juce::String ("removed") : removing));

        installs.install (makeEntry ("test-effect", entry.archives, "2.0"));
        REQUIRE (waitForInstalls (installs));
        const auto updating = installs.getError();
        MESSAGE ("Update, while a helper has it loaded: " << (updating.isEmpty() ? juce::String ("updated") : updating));

#if JUCE_WINDOWS
        // Windows keeps a loaded plug-in's folder where it is: nothing moves, nothing is half removed.
        CHECK (removing.contains (inUse));
        CHECK (updating.contains (inUse));
        CHECK (phazite::test::listFiles (target) == files);
        CHECK (installs.findInstalled ("test-effect").value_or (PluginInstalls::Installed {}).version == "1.0");
#endif
        CHECK (phazite::test::listFiles (work).isEmpty());
        CHECK (folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() <= 1);
    }

    // The song closed: its helper ends on a thread of its own, and lets go of the file as it ends. Remove, until it can.
    REQUIRE (phazite::test::runTimersUntil (
        [&installs, &target]
        {
            if (installs.getWork() != Work::none)
                return false;

            if (! target.exists())
                return true;

            installs.remove ("test-effect");
            return false;
        }));

    CHECK (installs.getError() == "");
    CHECK (installs.getInstalled().empty());
    CHECK (phazite::findPluginsIn (engine, folder).isEmpty());
    CHECK (phazite::test::listFiles (work).isEmpty());
}
