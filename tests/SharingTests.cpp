// SPDX-License-Identifier: AGPL-3.0-or-later
// The songs shared by links (src/services/Sharing.h, SharingServer.h), against a stand-in for the sharing server at a port of
// this computer: what goes to it, a song's first mix and further ones, with their stems or without, how its answers and
// refusals are read, what happens to a mix whose sound doesn't get there or is cancelled, the list, and the key. The server
// itself has its tests where its code is (the website's repository); what a link says of a song is in SharedSongTests.cpp.
#include "SharingStandIn.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/RealPath.h"
#include "model/base/Utf8.h"
#include "model/engine/AppInfo.h"
#include "services/Download.h"
#include "services/Sharing.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using phazite::CommandValue;
using phazite::ListenerNote;
using phazite::ListenerReply;
using phazite::SharedLink;
using phazite::SharedLinks;
using phazite::SharedSong;
using phazite::Sharing;
using phazite::SharingServer;
using phazite::test::ChatServer;
using phazite::test::dispatchMessagesUntil;
using phazite::test::firstDay;
using phazite::test::linksPath;
using phazite::test::makeListOf;
using phazite::test::makeRecordOf;
using phazite::test::month;
using phazite::test::SharingStandIn;

namespace
{
// The app's service on the stand-in.
struct Setup
{
    const phazite::test::WithWeb web;
    phazite::test::TemporaryFolder temp;
    const juce::File keyFile = temp.folder.getChildFile ("Data").getChildFile ("sharing-key.txt");
    SharingStandIn server;
    std::unique_ptr<Sharing> sharing = makeService();

    std::unique_ptr<Sharing> makeService (int waitBetween = 1, int waitAtEnd = phazite::test::hangTimeout,
                                          int tryAgainEvery = phazite::test::hangTimeout) const
    {
        return std::make_unique<Sharing> (Sharing::Options { .server = server.getAddress(),
                                                             .keyFile = keyFile,
                                                             .soundsFolder = temp.folder.getChildFile ("Sounds"),
                                                             .waitBetween = waitBetween,
                                                             .waitAtEnd = waitAtEnd,
                                                             .tryAgainEvery = tryAgainEvery });
    }

    // Where the mixes are kept that nobody is to hear and that couldn't be taken down yet.
    juce::File getLeftoversFile() const
    {
        return temp.folder.getChildFile ("Sounds").getChildFile ("Links").getChildFile ("To take down.json");
    }

    void waitUntilNoneLeft() const
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! sharing->hasLeftovers(); }));
    }

    // For a sending to be over, which the sound's file goes after, and no message delivered yet that says so.
    static void waitUntilOver (const juce::File& sound)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

        while (sound.exists() && juce::Time::getMillisecondCounter() < deadline)
            juce::Thread::sleep (1);

        REQUIRE_FALSE (sound.exists());
    }

    // A song's sound, as an export leaves it, or that of its stems.
    juce::File makeSound (int bytes = 200'000, const char* of = "s") const
    {
        const auto file = sharing->makeSoundFile();
        REQUIRE (file.create().wasOk());
        REQUIRE (file.replaceWithText (juce::String::repeatedString (of, bytes)));
        return file;
    }

    juce::File makeStems (int bytes = 300'000) const { return makeSound (bytes, "t"); }

    struct Told
    {
        std::optional<juce::Result> result {};
        SharedLink link {};
    };

    // Sends it, to a link that is there if one is named, and waits for what comes of it, and for the list that is asked for then.
    Told send (const SharedSong& song, const juce::String& onLink = {})
    {
        Told told;
        const auto sound = makeSound(), stems = song.stems.empty() ? juce::File() : makeStems();
        const auto sending = sharing->send (song, { sound, stems }, onLink,
                                            [&told] (const juce::Result& result, const SharedLink& link)
                                            {
                                                told.result = result;
                                                told.link = link;
                                            });
        REQUIRE (dispatchMessagesUntil ([&told] { return told.result.has_value(); }));
        waitForList();
        CHECK (dispatchMessagesUntil ([&] { return ! sound.exists() && ! stems.exists(); })); // which go just after that is told
        return told;
    }

    void waitForList()
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! sharing->isAsking(); }));
    }

    const SharedLinks& list()
    {
        sharing->askForLinks();
        waitForList();
        REQUIRE (sharing->getLinks().has_value());
        return *sharing->getLinks();
    }
};

SharedSong makeSong (const juce::String& version = "First mix")
{
    SharedSong song;
    song.title = juce::String::fromUTF8 ("K\xc3\xbc"
                                         "che \"3 am\"");
    song.version = version;
    song.bars = { 0.0, 1.9355, 3.871 };
    song.seconds = 4.25;
    song.waveform = { 0, 16, 32, 255 };

    for (const auto& colour : phazite::getTrackColours())
        song.sections.push_back ({ colour.word, (int) song.sections.size() + 1, colour.key });

    return song;
}

// With two stems, one of a name that no file could have.
SharedSong withStems (SharedSong song)
{
    song.stems = { { .name = "Drums", .colour = phazite::TrackColourKey::orange, .track = phazite::TrackID::fromRaw (7) },
                   { .name = juce::String::fromUTF8 ("K\xc3\xbc"
                                                     "che \"2/3\""),
                     .colour = phazite::TrackColourKey::bluishGreen,
                     .track = phazite::TrackID::fromRaw (9) } };
    return song;
}

juce::String getText (const CommandValue& record, const char* name)
{
    const auto* found = record.find (name);
    return found != nullptr ? found->asText().value_or ("(no text)") : "(none)";
}

juce::StringArray getVersions (const SharedLink& link)
{
    juce::StringArray versions;

    for (const auto& mix : link.mixes)
        versions.add (mix.version);

    return versions;
}

juce::StringArray getIDs (const SharedLinks& links)
{
    juce::StringArray ids;

    for (const auto& link : links.links)
        ids.add (link.id);

    return ids;
}
} // namespace

TEST_CASE ("A song goes to the sharing server as it takes one, and its link comes back")
{
    Setup setup;
    setup.server.soundPath = "/sound-of-it"; // as the server says, wherever it is
    const auto dayBefore = juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    const auto told = setup.send (makeSong());
    REQUIRE (told.result->wasOk());
    CHECK (told.link.id == "link-1");
    CHECK (told.link.page == setup.server.getAddress() + "/s/link-1");
    CHECK (told.link.ends == juce::Time (firstDay + month));
    REQUIRE (told.link.mixes.size() == 1);
    CHECK (told.link.mixes[0].number == 1);
    CHECK (told.link.mixes[0].title == makeSong().title);
    CHECK (told.link.mixes[0].version == "First mix");
    CHECK (told.link.mixes[0].ends == told.link.ends);
    CHECK (std::abs ((juce::Time::getCurrentTime() - told.link.mixes[0].made).inHours()) < 1.0);
    CHECK (told.link.mixes[0].isReady);

    // What is said of it, in the names the server reads (its README has a song written so).
    const auto made = setup.server.getRequests ("POST");
    REQUIRE (made.size() == 1);
    CHECK (made[0].path == linksPath);
    CHECK (made[0].getHeader ("Content-Type") == "application/json");
    const auto song = made[0].readBody();
    CHECK (getText (song, "title") == makeSong().title);
    CHECK (getText (*song.find ("version"), "name") == "First mix");
    const auto date = getText (*song.find ("version"), "date"), dayAfter = juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    CHECK ((date == dayBefore || date == dayAfter)); // which differ at midnight
    CHECK (song.find ("seconds")->asNumber() == 4.25);
    CHECK (phazite::writeJson (*song.find ("bars")) == "[0.0,1.9355,3.871]");
    CHECK (getText (song, "waveform") == "ABAg/w==");
    CHECK (
        *song.find ("sound")
        == makeRecordOf ({ { "bytes", 200'000 },
                           { "sha256", juce::SHA256 (juce::String::repeatedString ("s", 200'000).toRawUTF8(), 200'000).toHexString() } }));

    juce::StringArray colours;

    for (int i = 0; i < song.find ("sections")->size(); ++i)
    {
        const auto& section = (*song.find ("sections"))[i];
        colours.add (getText (section, "colour"));
        CHECK (section.find ("bar")->asInteger() == i + 1);
        CHECK (getText (section, "name") == colours[i]);
    }

    CHECK (colours.joinIntoString (" ") == "orange skyBlue bluishGreen yellow blue vermilion reddishPurple gray");

    // Its sound, whole.
    const auto sent = setup.server.getRequests ("PUT");
    REQUIRE (sent.size() == 1);
    CHECK (sent[0].path == juce::String (linksPath) + "/link-1/sound-of-it");
    CHECK (sent[0].getHeader ("Content-Type") == "audio/mp4");
    CHECK (sent[0].getHeader ("Content-Length") == "200000");
    CHECK (sent[0].body == std::string (200'000, 's'));

    // Every request says whose it is, and that Phazite asks: a guard in front of the server turns nameless programs away.
    const auto key = setup.keyFile.loadFileAsString();
    CHECK (key.length() == 43);

    for (const auto& request : setup.server.server.getRequests())
    {
        INFO (request.head.toStdString());
        CHECK (request.getHeader ("Authorization") == "Bearer " + key);
        CHECK (request.getHeader ("User-Agent") == "Phazite/" + phazite::getVersionString());
    }

    // And the list that is asked for then has it.
    REQUIRE (setup.sharing->getLinks().has_value());
    CHECK (setup.sharing->getLinks()->links.size() == 1);
}

TEST_CASE ("A song's stems go beside it, in one file, and the server is told their names and colours")
{
    Setup setup;
    setup.server.stemsPath = "/its/stems"; // as the server says, wherever it is
    const auto song = withStems (makeSong());
    const auto told = setup.send (song);
    REQUIRE (told.result->wasOk());
    REQUIRE (told.link.mixes.size() == 1);
    CHECK (told.link.mixes[0].stems == 2);
    CHECK (told.link.mixes[0].isReady);

    // Nothing else of them, such as which tracks they are.
    const auto made = setup.server.getRequests ("POST");
    REQUIRE (made.size() == 1);
    const auto said = made[0].readBody();
    REQUIRE (said.find ("stems") != nullptr);
    const auto hash = juce::SHA256 (juce::String::repeatedString ("t", 300'000).toRawUTF8(), 300'000).toHexString();
    CHECK (*said.find ("stems")
           == makeRecordOf ({ { "tracks", makeListOf ({ makeRecordOf ({ { "name", "Drums" }, { "colour", "orange" } }),
                                                        makeRecordOf ({ { "name", song.stems[1].name }, { "colour", "bluishGreen" } }) }) },
                              { "sound", makeRecordOf ({ { "bytes", 300'000 }, { "sha256", hash } }) } }));
    CHECK (said.find ("sound")->find ("bytes")->asInteger() == 200'000);

    // Both files, whole, the song's first.
    const auto sent = setup.server.getRequests ("PUT");
    REQUIRE (sent.size() == 2);
    CHECK (sent[0].path == juce::String (linksPath) + "/link-1/mixes/1/sound");
    CHECK (sent[0].body == std::string (200'000, 's'));
    CHECK (sent[1].path == juce::String (linksPath) + "/link-1/its/stems");
    CHECK (sent[1].getHeader ("Content-Type") == "audio/mp4");
    CHECK (sent[1].getHeader ("Content-Length") == "300000");
    CHECK (sent[1].body == std::string (300'000, 't'));
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "First mix with 2 stems" });
    REQUIRE (setup.sharing->getLinks()->links.size() == 1);
    CHECK (setup.sharing->getLinks()->links[0].mixes[0].stems == 2);

    // A mix without any says nothing of them.
    REQUIRE (setup.send (makeSong ("Second mix"), "link-1").result->wasOk());
    CHECK (setup.server.getRequests ("POST").back().readBody().find ("stems") == nullptr);
    CHECK (setup.server.getRequests ("PUT").size() == 2 + 1);
    REQUIRE (setup.sharing->getLinks()->links[0].mixes.size() == 2);

    for (const auto& mix : setup.sharing->getLinks()->links[0].mixes) // the one before has them no more
        CHECK (mix.stems == 0);
}

TEST_CASE ("How much of a song and its stems has gone is told by their bytes, and a cancel between them sends no more")
{
    Setup setup;
    const phazite::SharedFiles files { .song = setup.makeSound (1'000'000), .stems = setup.makeStems (3'000'000) };
    const auto song = withStems (makeSong());
    SharedLink made;
    std::vector<double> told;
    SharingServer first (setup.server.getAddress(), "key");
    REQUIRE (first.share (song, files, {}, [&told] (double done) { told.push_back (done); }, made).wasOk());
    CHECK (std::is_sorted (told.begin(), told.end()));
    CHECK (std::ranges::any_of (told, [] (double done) { return juce::exactlyEqual (done, 0.25); })); // all of the song
    CHECK (std::ranges::any_of (told, [] (double done) { return done > 0.25 && done < 1.0; }));
    CHECK (told.back() == 1.0);
    CHECK (made.mixes[0].isReady);

    SharingServer second (setup.server.getAddress(), "key");
    const auto cancelOnceThere = [&second] (double done)
    {
        if (done >= 0.25)
            second.cancel();
    };
    CHECK (second.share (song, files, {}, cancelOnceThere, made).failed());
    CHECK (made.id == "link-2"); // to be taken down
    REQUIRE (made.mixes.size() == 1);
    CHECK_FALSE (made.mixes[0].isReady);
    CHECK (setup.server.getRequests ("PUT", "/stems").size() == 1); // the first one's
    CHECK (setup.server.getMixes ("link-2") == juce::StringArray { "(First mix with 2 stems)" });
}

TEST_CASE ("How much of a song has gone is told as it goes, and a cancel ends it wherever it is")
{
    Setup setup;
    const auto sound = setup.makeSound (1'000'000);
    SharedLink made;

    {
        std::vector<double> told;
        SharingServer server (setup.server.getAddress(), "key");
        REQUIRE (server.share (makeSong(), { sound }, {}, [&told] (double done) { told.push_back (done); }, made).wasOk());
        REQUIRE (told.size() > 1);
        CHECK (std::is_sorted (told.begin(), told.end()));
        CHECK (told.front() > 0.0);
        CHECK (told.back() == 1.0);
    }

    // As it goes, on the thread that sends; nothing is asked after.
    SharingServer server (setup.server.getAddress(), "key");
    const auto numAsked = setup.server.server.countRequests();
    const auto result = server.share (makeSong(), { sound }, {}, [&server] (double) { server.cancel(); }, made);
    CHECK (result.failed());
    CHECK (made.id == "link-2"); // which was made, for whoever asked to take it down
    REQUIRE (made.mixes.size() == 1);
    CHECK_FALSE (made.mixes[0].isReady);
    CHECK (server.isCancelled());
    CHECK (server.stopSharing (made.id, 1).failed());
    CHECK (setup.server.getRequests ("DELETE").empty());
    CHECK (setup.server.server.countRequests() <= numAsked + 2);
}

TEST_CASE ("Why a song isn't shared is said in words that help")
{
    struct Refused
    {
        juce::String method;
        int status;
        juce::String error, said;
    };

    // The server's words for why (its README's table), and what may answer in its place.
    const std::vector<Refused> all {
        { "POST", 409, "too_many", "as many songs as you can" },
        { "POST", 507, "full", "no room" },
        { "POST", 503, "uploads_off", "no new songs" },
        { "POST", 429, "too_much_today", "tomorrow" },
        { "POST", 429, "too_often", "in a few minutes" },
        { "POST", 503, "try_again", "in a few minutes" },
        { "POST", 502, {}, "in a few minutes" },
        { "POST", 413, "too_big", "45 minutes" },
        { "POST", 400, "bad_request", "newer Phazite" },
        { "POST", 302, {}, "newer Phazite" }, // which isn't followed
        { "PUT", 422, "not_opus", "newer Phazite" },
        { "PUT", 413, "too_big", "45 minutes" },
    };

    for (const auto& refused : all)
    {
        INFO (refused.method.toStdString(), " ", refused.status, " ", refused.error.toStdString());
        Setup setup;
        setup.server.refusals = { { .method = refused.method, .status = refused.status, .error = refused.error } };
        const auto told = setup.send (makeSong());
        REQUIRE (told.result->failed());
        INFO (told.result->getErrorMessage().toStdString());
        CHECK (told.result->getErrorMessage().contains (refused.said));
        CHECK (setup.server.getRequests ("POST").size() == 1);
        CHECK (setup.server.getSharedIDs().isEmpty()); // one without its sound takes no place
        CHECK (setup.sharing->getLinks()->links.empty());
    }

    // An answer that isn't the server's; and none at all.
    Setup setup;
    const ChatServer other ([] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "<html>Welcome</html>" } }; });
    SharedLink made;
    const auto sound = setup.makeSound();
    CHECK (
        SharingServer (other.getAddress(), "key").share (makeSong(), { sound }, {}, {}, made).getErrorMessage().contains ("newer Phazite"));
    CHECK (made.id.isEmpty());

    // One that says to go elsewhere, where neither the song nor its key goes.
    for (const auto status : { 302, 307 })
    {
        const ChatServer elsewhere ([] (const ChatServer::Request&) { return ChatServer::Answer(); });
        const ChatServer leading (
            [&elsewhere, status] (const ChatServer::Request& request)
            { return ChatServer::Answer { .status = status, .headers = "Location: " + elsewhere.getAddress() + request.path + "\r\n" }; });
        CAPTURE (status);
        CHECK (SharingServer (leading.getAddress(), "key").share (makeSong(), { sound }, {}, {}, made).failed());
        CHECK (leading.countRequests() == 1);
        CHECK (elsewhere.countRequests() == 0);
    }

    // Nor to the place a link gives for its sound, where that is another server's. The link made is known, to be taken down.
    const ChatServer another ([] (const ChatServer::Request&) { return ChatServer::Answer(); });
    juce::String ownAddress;
    const ChatServer sendingOff (
        [&another, &ownAddress] (const ChatServer::Request&)
        {
            return ChatServer::Answer { .status = 201,
                                        .pieces = { phazite::writeJson (
                                            makeRecordOf ({ { "id", "a" },
                                                            { "page", ownAddress + "/s/a" },
                                                            { "ends", firstDay },
                                                            { "mix", 1 },
                                                            { "upload", makeRecordOf ({ { "url", another.getAddress() + "/a" } }) } })) } };
        });
    ownAddress = sendingOff.getAddress();
    CHECK (SharingServer (ownAddress, "key").share (makeSong(), { sound }, {}, {}, made).getErrorMessage().contains ("newer Phazite"));
    CHECK (another.countRequests() == 0);
    CHECK (made.id == "a");
    CHECK (made.mixes.size() == 1);

    juce::String gone;

    {
        const ChatServer closed ([] (const ChatServer::Request&) { return ChatServer::Answer(); });
        gone = closed.getAddress();
    }

    CHECK (SharingServer (gone, "key")
               .share (makeSong(), { sound }, {}, {}, made)
               .getErrorMessage()
               .contains ("couldn't connect to 127.0.0.1"));
    CHECK (SharingServer (gone, "key").share (makeSong(), { setup.temp.folder.getChildFile ("None.mp4") }, {}, {}, made).failed());
}

TEST_CASE ("A sound that got no good answer is sent again, unless the server has it")
{
    Setup setup;

    // It is there, only the answer was lost.
    setup.server.refusals = { { .method = "PUT", .error = "try_again", .takesItFirst = true } };
    CHECK (setup.send (makeSong()).result->wasOk());
    CHECK (setup.server.getRequests ("PUT").size() == 1);
    CHECK (setup.server.getRequests ("GET", "/link-1").size() == 1);

    // It isn't, and the server can't say how the link stands at first.
    setup.server.refusals = { { .method = "PUT", .status = 500, .times = 2 }, { .method = "GET", .pathEnd = "/link-2", .status = 500 } };
    CHECK (setup.send (makeSong()).result->wasOk());
    CHECK (setup.server.getRequests ("PUT").size() == 1 + 3);
    CHECK (setup.server.getSharedIDs() == juce::StringArray { "link-1", "link-2" });

    // It never gets there: after three times Phazite gives up, and takes the link down.
    setup.server.refusals = { { .method = "PUT", .status = 500, .times = 100 } };
    CHECK (setup.send (makeSong()).result->failed());
    CHECK (setup.server.getRequests ("PUT").size() == 1 + 3 + 3);
    CHECK (setup.server.getRequests ("DELETE").size() == 1);

    // The link was taken down meanwhile.
    setup.server.refusals = { { .method = "PUT", .status = 500 }, { .method = "GET", .pathEnd = "/link-4", .status = 404 } };
    CHECK (setup.send (makeSong()).result->failed());
    CHECK (setup.server.getRequests ("PUT").size() == 1 + 3 + 3 + 1);
    CHECK (setup.server.getSharedIDs() == juce::StringArray { "link-1", "link-2" });
}

TEST_CASE ("The one of a mix's two files that got no good answer is sent again, unless the server has it, and not the other")
{
    struct Lost
    {
        juce::String file;
        bool isThere;     // only the answer got lost
        int songs, stems; // how often each is sent
    };

    for (const auto& lost : std::vector<Lost> { { "/sound", false, 2, 1 },
                                                { "/stems", false, 1, 2 }, // not there
                                                { "/sound", true, 1, 1 },
                                                { "/stems", true, 1, 1 } })
    {
        CAPTURE (lost.file.toStdString());
        CAPTURE (lost.isThere);
        Setup setup;
        setup.server.refusals = { { .method = "PUT", .pathEnd = lost.file, .status = 500, .takesItFirst = lost.isThere } };
        REQUIRE (setup.send (withStems (makeSong())).result->wasOk());
        CHECK ((int) setup.server.getRequests ("PUT", "/sound").size() == lost.songs);
        CHECK ((int) setup.server.getRequests ("PUT", "/stems").size() == lost.stems);
        CHECK (setup.server.getRequests ("GET", "/link-1").size() == 1);
        CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "First mix with 2 stems" });
    }

    // Stems that never get there: nobody would hear the mix, which goes.
    Setup setup;
    setup.server.refusals = { { .method = "PUT", .pathEnd = "/stems", .status = 500, .times = 100 } };
    CHECK (setup.send (withStems (makeSong())).result->failed());
    CHECK (setup.server.getRequests ("PUT", "/sound").size() == 1);
    CHECK (setup.server.getRequests ("PUT", "/stems").size() == 3);
    CHECK (setup.server.getRequests ("DELETE").size() == 1);
    CHECK (setup.server.getSharedIDs().isEmpty());
}

TEST_CASE ("Stems that can't go aren't left out in silence: the song isn't shared")
{
    const auto song = withStems (makeSong());

    SUBCASE ("The server says nothing of where they go")
    {
        Setup setup;
        setup.server.stemsPath = {};
        const auto told = setup.send (song);
        REQUIRE (told.result->failed());
        CHECK (told.result->getErrorMessage().contains ("newer Phazite"));
        CHECK (setup.server.getRequests ("PUT").empty()); // not the song alone either
        CHECK (setup.server.getSharedIDs().isEmpty());
    }

    SUBCASE ("Their file isn't there, or is too large")
    {
        const Setup setup;
        SharingServer server (setup.server.getAddress(), "key");
        SharedLink made;
        CHECK (server.share (song, { setup.makeSound() }, {}, {}, made).failed());
        const auto large = setup.sharing->makeSoundFile();

        {
            juce::FileOutputStream out (large);
            REQUIRE (out.setPosition (phazite::maxSharedStemsBytes));
            REQUIRE (out.writeByte (1));
        }

        CHECK (server.share (song, { setup.makeSound(), large }, {}, {}, made).getErrorMessage().contains ("too large for a link"));
        CHECK (setup.server.server.countRequests() == 0);
    }

    SUBCASE ("The server finds them too large, and not the song")
    {
        Setup setup;
        setup.server.refusals = { { .method = "PUT", .pathEnd = "/stems", .status = 413, .error = "too_big" } };
        const auto told = setup.send (song);
        REQUIRE (told.result->failed());
        CHECK (told.result->getErrorMessage().startsWith ("The stems are too large for a link."));
        CHECK (setup.server.getSharedIDs().isEmpty());
    }
}

TEST_CASE ("A new mix goes to the link its song has, with the ones before and the notes")
{
    Setup setup;
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.server.setNotes ("link-1", { { .id = "note-1", .text = "Too loud" }, { .id = "note-2", .text = "Nice", .isDone = true } });
    setup.server.now += month / 2;
    const auto told = setup.send (makeSong ("Second mix"), "link-1");
    REQUIRE (told.result->wasOk());
    CHECK (told.link.id == "link-1");
    CHECK (told.link.page == setup.server.getAddress() + "/s/link-1");
    CHECK (told.link.ends == juce::Time (firstDay + month / 2 + month)); // with its newest mix, as the server says
    REQUIRE (told.link.mixes.size() == 1);
    CHECK (told.link.mixes[0].number == 2);
    CHECK (told.link.mixes[0].version == "Second mix");
    CHECK (told.link.mixes[0].isReady);

    const auto asked = setup.server.getRequests ("POST");
    REQUIRE (asked.size() == 2);
    CHECK (asked[1].path == juce::String (linksPath) + "/link-1/mixes");
    CHECK (getText (*asked[1].readBody().find ("version"), "name") == "Second mix");
    CHECK (setup.server.getRequests ("PUT").back().path == juce::String (linksPath) + "/link-1/mixes/2/sound");

    // The list has both on one link, the newest first.
    const auto& links = setup.sharing->getLinks()->links;
    REQUIRE (links.size() == 1);
    CHECK (links[0].notes == 2);
    CHECK (links[0].openNotes == 1);
    CHECK (links[0].getNumHeard() == 2);
    REQUIRE (links[0].mixes.size() == 2);
    CHECK (links[0].mixes[0].version == "Second mix");
    CHECK (links[0].mixes[1].version == "First mix");
    CHECK (links[0].findHeard() == &links[0].mixes[0]);
    CHECK (links[0].findMix (1) == &links[0].mixes[1]);
    CHECK (links[0].findMix (3) == nullptr);

    // Where the newest one's sound isn't there, listeners hear the one before, by whose title the link goes.
    setup.server.addMix ("link-1", "Third mix", 20, false);
    const auto waiting = setup.list().links[0];
    CHECK (waiting.getNumHeard() == 2);
    REQUIRE (waiting.findHeard() != nullptr);
    CHECK (waiting.findHeard()->version == "Second mix");
    CHECK (waiting.getTitle() == makeSong().title);
    const SharedLink silent { .mixes = { { .number = 1, .title = "Lullaby", .isReady = false } } };
    CHECK (silent.findHeard() == nullptr);
    CHECK (silent.getTitle() == "Lullaby");
    CHECK (SharedLink().getTitle().isEmpty());
}

TEST_CASE ("The sound of a further mix that got no good answer is sent again, though the ones before are there")
{
    Setup setup;
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.server.refusals = { { .method = "PUT", .status = 500 } };
    REQUIRE (setup.send (makeSong ("Second mix"), "link-1").result->wasOk());
    CHECK (setup.server.getRequests ("PUT").size() == 1 + 2);
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "Second mix", "First mix" });

    // Only its answer was lost.
    setup.server.refusals = { { .method = "PUT", .status = 500, .takesItFirst = true } };
    REQUIRE (setup.send (makeSong ("Third mix"), "link-1").result->wasOk());
    CHECK (setup.server.getRequests ("PUT").size() == 1 + 2 + 1);
    CHECK (setup.server.getMixes ("link-1").size() == 3);
}

TEST_CASE ("A further mix that doesn't get there, or is cancelled, is taken down alone")
{
    Setup setup;
    setup.server.now = juce::Time::currentTimeMillis(); // one whose days are over isn't asked for
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.server.setNotes ("link-1", { { .id = "note-1", .text = "Too loud" } });

    // Its sound was refused.
    setup.server.refusals = { { .method = "PUT", .status = 422, .error = "not_opus" } };
    const auto told = setup.send (makeSong ("Second mix"), "link-1");
    REQUIRE (told.result->failed());
    REQUIRE (setup.server.getRequests ("DELETE").size() == 1);
    CHECK (setup.server.getRequests ("DELETE")[0].path == juce::String (linksPath) + "/link-1/mixes/2");
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "First mix" });
    CHECK (setup.server.getNotes ("link-1").size() == 1);
    CHECK (setup.sharing->getLinks()->links.size() == 1);

    // It arrived, and its user had stopped it: it goes from what they see at once, and the link stays.
    const auto sent = setup.send (makeSong ("Third mix"), "link-1");
    REQUIRE (sent.result->wasOk());
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "Third mix", "First mix" });
    setup.sharing->takeBack (sent.link);
    REQUIRE (setup.sharing->getLinks()->links.size() == 1);
    CHECK (setup.sharing->getLinks()->links[0].mixes.size() == 1);
    CHECK (setup.sharing->getLinks()->links[0].mixes[0].version == "First mix");
    setup.waitForList();
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "First mix" });
    CHECK (setup.server.getNotes ("link-1").size() == 1);

    // Cancelled as it is sent.
    setup.server.refusals = { { .method = "PUT", .status = 500, .times = 100 } };
    setup.sharing = setup.makeService (phazite::test::hangTimeout); // before the sound is sent again: cancelled as it waits
    const auto numSent = setup.server.getRequests ("PUT").size(), numGone = setup.server.getRequests ("DELETE").size();
    auto sending = setup.sharing->send (makeSong ("Fourth mix"), { setup.makeSound() }, "link-1", {});
    REQUIRE (dispatchMessagesUntil ([&] { return setup.server.getRequests ("PUT").size() > numSent; }));
    sending = nullptr;
    REQUIRE (dispatchMessagesUntil ([&] { return setup.server.getRequests ("DELETE").size() > numGone; }));
    REQUIRE (dispatchMessagesUntil ([&] { return setup.sharing->getLinks().has_value(); }));
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "First mix" });
}

TEST_CASE ("A mix for a link that has ended isn't sent, and that is said")
{
    Setup setup;
    const juce::String said ("This link has ended, or was taken down. Share the song on a new one.");
    const auto told = setup.send (makeSong ("Second mix"), "gone");
    REQUIRE (told.result->failed());
    CHECK (told.result->getErrorMessage() == said);
    CHECK (setup.server.getRequests ("PUT").empty());
    CHECK (setup.server.getRequests ("DELETE").empty()); // there is nothing of it

    // Or that ended while its sound was on its way: at the server, which says so, or as Phazite asks how it stands.
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.server.refusals = { { .method = "PUT", .status = 404, .error = "not_found" } };
    CHECK (setup.send (makeSong ("Second mix"), "link-1").result->getErrorMessage() == said);
    setup.server.refusals = { { .method = "PUT", .status = 500 },
                              { .method = "GET", .pathEnd = "/link-1", .status = 404, .error = "not_found" } };
    CHECK (setup.send (makeSong ("Second mix"), "link-1").result->getErrorMessage() == said);

    // Or this mix alone, while the link has others.
    juce::String address;
    const ChatServer without (
        [&address] (const ChatServer::Request& request)
        {
            if (request.method == "PUT")
                return ChatServer::Answer { .status = 500 };

            const auto place = address + linksPath + "/a/mixes/2/sound";
            const auto link = makeRecordOf ({ { "id", "a" },
                                              { "page", address + "/s/a" },
                                              { "ends", firstDay },
                                              { "mix", 2 },
                                              { "upload", makeRecordOf ({ { "url", place } }) },
                                              { "mixes", makeListOf ({ makeRecordOf ({ { "number", 1 }, { "ends", firstDay } }) }) } });
            return ChatServer::Answer { .status = 201, .pieces = { phazite::writeJson (link) } };
        });
    address = without.getAddress();
    SharingServer server (address, "key");
    server.waitBetween = 1;
    SharedLink made;
    CHECK (server.share (makeSong ("Second mix"), { setup.makeSound() }, "a", {}, made).getErrorMessage() == said);
    CHECK (without.countRequests() == 3); // for a mix, its sound, and how the link stands
}

TEST_CASE ("A song cancelled as it is sent is taken down again, and nobody hears of it")
{
    Setup setup;
    setup.server.now = juce::Time::currentTimeMillis();
    setup.server.refusals = { { .method = "PUT", .status = 500, .times = 100 } };
    setup.sharing = setup.makeService (phazite::test::hangTimeout); // before the sound is sent again: cancelled as it waits
    auto isTold = false;
    const auto sound = setup.makeSound();
    auto sending = setup.sharing->send (makeSong(), { sound }, {}, [&isTold] (const juce::Result&, const SharedLink&) { isTold = true; });
    CHECK (sending->getProgress() >= 0.0);
    REQUIRE (dispatchMessagesUntil ([&setup] { return ! setup.server.getRequests ("PUT").empty(); }));
    sending = nullptr;

    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getRequests ("DELETE").size() == 1; }));
    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.sharing->getLinks().has_value(); })); // asked for after that
    CHECK (setup.sharing->getLinks()->links.empty());
    CHECK (setup.server.getSharedIDs().isEmpty());
    CHECK_FALSE (sound.exists());
    CHECK_FALSE (isTold);

    // And the service can go with one under way, which it takes down first, and one waiting.
    sending = setup.sharing->send (makeSong(), { setup.makeSound() }, {}, {});
    const auto waiting = setup.makeSound();
    const auto another = setup.sharing->send (makeSong(), { waiting }, {}, {});
    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getRequests ("PUT").size() == 2; }));
    setup.sharing = nullptr;
    CHECK (setup.server.getSharedIDs().isEmpty());
    CHECK (setup.server.getRequests ("POST").size() == 2);
    CHECK_FALSE (waiting.exists());
}

TEST_CASE ("A song cancelled just as the server had all of it is taken down again too")
{
    Setup setup;
    setup.server.now = juce::Time::currentTimeMillis();
    const auto sound = setup.makeSound();
    auto told = false;
    auto sending = setup.sharing->send (makeSong(), { sound }, {}, [&told] (const juce::Result&, const SharedLink&) { told = true; });
    Setup::waitUntilOver (sound);
    REQUIRE (setup.server.getSharedIDs().size() == 1);
    sending = nullptr;
    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getSharedIDs().isEmpty(); }));
    setup.waitForList();
    CHECK (setup.sharing->getLinks()->links.empty());
    CHECK_FALSE (told);

    // Also where Phazite quits right then.
    const auto last = setup.makeSound();
    sending = setup.sharing->send (makeSong(), { last }, {}, {});
    Setup::waitUntilOver (last);
    REQUIRE (setup.server.getSharedIDs().size() == 1);
    sending = nullptr;
    setup.sharing = nullptr;
    CHECK (setup.server.getSharedIDs().isEmpty());
    CHECK_FALSE (setup.getLeftoversFile().exists());
}

TEST_CASE ("A song cancelled that couldn't be taken down is, before the songs shared are listed next")
{
    Setup setup;
    setup.server.now = juce::Time::currentTimeMillis();
    setup.server.refusals = { { .method = "PUT", .status = 422, .error = "not_opus" },
                              { .method = "DELETE", .error = "try_again", .times = 2 } };
    CHECK (setup.send (makeSong()).result->failed()); // whose place isn't free, nor as the list is asked for then
    CHECK (setup.server.getRequests ("DELETE").size() == 2);
    CHECK (setup.sharing->getLinks()->links.size() == 1);
    CHECK (setup.sharing->getLinksProblem().isEmpty()); // nobody asked for it to be taken down
    CHECK (setup.list().links.empty());
    CHECK (setup.server.getSharedIDs().isEmpty());
    CHECK (setup.list().links.empty());
    CHECK (setup.server.getRequests ("DELETE").size() == 3); // done, it isn't asked for again

    // Nor does one stay whose user stopped it as it got there.
    const auto sent = setup.send (makeSong());
    REQUIRE (sent.result->wasOk());
    CHECK (sent.link.id == "link-2");
    setup.server.refusals = { { .method = "DELETE", .error = "try_again" } };
    setup.sharing->takeBack (sent.link);
    CHECK (setup.sharing->getLinks()->links.empty()); // as far as its user can see; the server says more
    setup.waitForList();
    CHECK (setup.sharing->getLinks()->links.size() == 1);
    CHECK (setup.sharing->getLinksProblem().isEmpty());
    CHECK (setup.list().links.empty());

    // And where no mix was sent, there is none to take back: never the whole link.
    setup.server.add ("older", "House Groove", 3, 12);
    setup.sharing->takeBack ({ .id = "older" });
    CHECK (setup.list().links.size() == 1);
    CHECK (setup.list().links.size() == 1);
    CHECK (setup.server.getSharedIDs() == juce::StringArray { "older" });
}

TEST_CASE ("A mix that nobody is to hear and that couldn't be taken down before Phazite quit is as it runs next")
{
    Setup setup;
    setup.server.now = juce::Time::currentTimeMillis();
    const auto runAgain = [&setup]
    {
        setup.server.refusals.clear();
        const auto numAsked = setup.server.server.countRequests();
        setup.sharing = setup.makeService();
        setup.waitUntilNoneLeft();
        CHECK (setup.server.getSharedIDs().isEmpty());
        CHECK_FALSE (setup.getLeftoversFile().exists());
        CHECK_FALSE (setup.sharing->isAsking()); // nothing else is asked for before the user does
        CHECK (setup.server.server.countRequests() == numAsked + 1);
    };

    // Every answer was lost once the server had it: its user was told that it isn't shared.
    setup.server.refusals = { { .method = "PUT", .status = 500, .times = 100, .takesItFirst = true },
                              { .method = "GET", .pathEnd = "/link-1", .status = 500, .times = 100 },
                              { .method = "DELETE", .status = 500, .times = 100 } };
    CHECK (setup.send (makeSong()).result->failed());
    CHECK (setup.server.getMixes ("link-1") == juce::StringArray { "First mix" });
    CHECK (setup.sharing->hasLeftovers());
    setup.sharing = nullptr;
    CHECK (setup.getLeftoversFile().existsAsFile());
    runAgain();
    CHECK (setup.server.getRequests ("DELETE").back().path == juce::String (linksPath) + "/link-1/mixes/1");

    // Its user stopped it as it got there, and quit while the server took too long.
    setup.sharing = setup.makeService (1, 1);
    const auto sent = setup.send (makeSong());
    REQUIRE (sent.result->wasOk());
    setup.server.refusals = { { .method = "DELETE", .status = 500, .holds = true } };
    setup.sharing->takeBack (sent.link);
    CHECK (setup.getLeftoversFile().existsAsFile()); // at once, as Phazite may end before the server answers
    setup.sharing = nullptr;
    CHECK (setup.server.getSharedIDs() == juce::StringArray { "link-2" });
    runAgain();
}

TEST_CASE ("What is left to take down is asked for until the server has done it, refuses it for good, or its days are over")
{
    Setup setup;
    setup.sharing = nullptr;
    const auto kept = setup.getLeftoversFile();
    const auto now = juce::Time::getCurrentTime();
    REQUIRE (setup.keyFile.create().wasOk());
    REQUIRE (setup.keyFile.replaceWithText (juce::String::repeatedString ("k", 43)));
    REQUIRE (kept.getParentDirectory().createDirectory().wasOk());

    // The second mix of each of these links, and in how many days its own are over.
    const auto write = [&] (const std::vector<std::pair<juce::String, double>>& left)
    {
        SharedLinks links;

        for (const auto& [id, days] : left)
        {
            const auto ends = now + juce::RelativeTime::days (days);
            links.links.push_back ({ .id = id,
                                     .page = setup.server.getAddress() + "/s/" + id,
                                     .ends = ends,
                                     .mixes = { { .number = 2, .title = "Song", .version = "Mix 2", .made = now, .ends = ends } } });
        }

        return juce::String (phazite::writeJson (SharingServer::writeLinks (links)));
    };
    const auto getAsked = [&setup]
    {
        juce::StringArray links;

        for (const auto& request : setup.server.getRequests ("DELETE"))
            links.add (request.path.fromLastOccurrenceOf ("links/", false, false).upToFirstOccurrenceOf ("/", false, false));

        return links;
    };

    SUBCASE ("Its days are over: nobody is asked")
    {
        REQUIRE (kept.replaceWithText (write ({ { "over", -1.0 } })));
        setup.sharing = setup.makeService();
        setup.waitUntilNoneLeft();
        CHECK (setup.server.server.countRequests() == 0);
        CHECK_FALSE (kept.exists());
    }

    SUBCASE ("Refused for good, it keeps none after it")
    {
        setup.server.add ("ours", "Song", 0.0, 0);
        setup.server.addMix ("ours", "Mix 2", 0.0);
        setup.server.refusals = { { .method = "DELETE", .pathEnd = "/theirs/mixes/2", .status = 403, .error = "not_yours" } };
        REQUIRE (kept.replaceWithText (write ({ { "theirs", 3.0 }, { "ours", 3.0 } })));
        setup.sharing = setup.makeService();
        setup.waitUntilNoneLeft();
        CHECK (getAsked() == juce::StringArray { "theirs", "ours" });
        CHECK (setup.server.getMixes ("ours") == juce::StringArray { "Mix" });
    }

    SUBCASE ("One that the server has trouble with is asked for again by itself, another first")
    {
        setup.server.refusals = { { .method = "DELETE", .pathEnd = "/a/mixes/2", .status = 500 },
                                  { .method = "DELETE", .pathEnd = "/a/mixes/2", .status = 429, .error = "too_often" },
                                  { .method = "DELETE", .pathEnd = "/a/mixes/2", .status = 503, .error = "try_again" } };
        REQUIRE (kept.replaceWithText (write ({ { "a", 3.0 }, { "b", 3.0 } })));
        setup.sharing = setup.makeService (1, phazite::test::hangTimeout, 1);
        setup.waitUntilNoneLeft();
        CHECK (getAsked() == juce::StringArray { "a", "b", "a", "a", "a" });
        CHECK_FALSE (kept.exists());
        CHECK (setup.server.getRequests ("GET").empty()); // nobody looks at the songs shared

        // Whoever does sees it go.
        setup.server.add ("c", "Song", 0.0, 0);
        CHECK (setup.list().links.size() == 1);
        setup.server.refusals = { { .method = "DELETE", .status = 503, .error = "try_again", .times = 2 } };
        setup.sharing->takeBack (setup.sharing->getLinks()->links[0]);
        REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getSharedIDs().isEmpty(); }));
        REQUIRE (dispatchMessagesUntil ([&setup] { return ! setup.sharing->isAsking() && setup.sharing->getLinks()->links.empty(); }));

        // So does one that failed though the server had it: asked for as it failed, before the list, and then by itself.
        setup.server.refusals = { { .method = "PUT", .status = 500, .times = 100, .takesItFirst = true },
                                  { .method = "GET", .pathEnd = "/link-1", .status = 500, .times = 100 },
                                  { .method = "DELETE", .status = 503, .error = "try_again", .times = 5 } };
        CHECK (setup.send (makeSong()).result->failed());
        REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getSharedIDs().isEmpty(); }));
    }

    SUBCASE ("Those of another server, and a file that can't be read, are none")
    {
        const auto good = write ({ { "ours", 3.0 } });

        for (const auto& text : { good.replace (setup.server.getAddress(), "https://share.example.com"), good.dropLastCharacters (1),
                                  good + juce::String::repeatedString (" ", 1024 * 1024), juce::String ("null"), juce::String() })
        {
            REQUIRE (kept.replaceWithText (text));
            setup.sharing = setup.makeService();
            CHECK_FALSE (setup.sharing->hasLeftovers());
            setup.sharing = nullptr;
            CHECK (setup.server.server.countRequests() == 0);
        }

        // Nor is anybody asked without the key that they are under.
        REQUIRE (kept.replaceWithText (good));
        REQUIRE (setup.keyFile.deleteFile());
        setup.sharing = setup.makeService();
        CHECK (setup.sharing->hasLeftovers());
        setup.sharing = nullptr;
        CHECK (setup.server.server.countRequests() == 0);
        CHECK_FALSE (setup.keyFile.exists());
    }
}

TEST_CASE ("A mix that was sent is known on its link before the server lists it, and where it can't")
{
    Setup setup;
    setup.server.add ("older", "House Groove", -3, 12);
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.server.setNotes ("link-1", { { .id = "a", .text = "Too loud" }, { .id = "b", .text = "Nice", .isDone = true } });
    setup.list();

    // A further one, and one on a new link.
    setup.server.refusals = { { .method = "GET", .pathEnd = "/links", .error = "try_again", .times = 2 } };
    REQUIRE (setup.send (makeSong ("Second mix"), "link-1").result->wasOk());
    CHECK (setup.sharing->getLinksProblem().isNotEmpty());
    CHECK (getIDs (*setup.sharing->getLinks()) == juce::StringArray { "link-1", "older" });
    CHECK (getVersions (setup.sharing->getLinks()->links[0]) == juce::StringArray { "Second mix", "First mix" });
    CHECK (setup.sharing->getLinks()->links[0].notes == 2);
    CHECK (setup.sharing->getLinks()->links[0].openNotes == 1);
    setup.server.now += 60 * 1000; // a minute later
    REQUIRE (setup.send (makeSong ("For Anna")).result->wasOk());
    CHECK (setup.sharing->getLinksProblem().isNotEmpty());
    CHECK (getIDs (*setup.sharing->getLinks()) == juce::StringArray { "link-2", "link-1", "older" });

    // As the server says it too, once it can.
    CHECK (getIDs (setup.list()) == juce::StringArray { "link-2", "link-1", "older" });
    CHECK (getVersions (setup.sharing->getLinks()->links[1]) == juce::StringArray { "Second mix", "First mix" });
}

TEST_CASE ("A mix sent joins what is known of its link as it does on the server")
{
    const auto makeMix = [] (int number, bool isReady = true, int stems = 0)
    { return phazite::SharedMix { .number = number, .version = "Mix " + juce::String (number), .stems = stems, .isReady = isReady }; };
    SharedLinks known { .most = 25,
                        .mostMixes = 3,
                        .links = { { .id = "a", .mixes = { makeMix (1) } },
                                   { .id = "b",
                                     .page = "before",
                                     .notes = 4,
                                     .openNotes = 1,
                                     .mixes = { makeMix (4, false), makeMix (3, true, 8), makeMix (2) } } } };

    // Of its link's others those that are heard: one that waited for its sound went as this one was sent. And only this one has
    // its stems.
    known.addMix ({ .id = "b", .page = "now", .mixes = { makeMix (5, true, 2) } });
    CHECK (getIDs (known) == juce::StringArray { "b", "a" });
    CHECK (getVersions (known.links[0]) == juce::StringArray { "Mix 5", "Mix 3", "Mix 2" });
    CHECK (known.links[0].mixes[0].stems == 2);
    CHECK (known.links[0].mixes[1].stems == 0);
    CHECK (known.links[0].page == "now");
    CHECK (known.links[0].notes == 4);
    CHECK (known.links[0].openNotes == 1);

    // The oldest makes room for one that is too many; the same one told of again takes none.
    for (int i = 0; i < 2; ++i)
    {
        known.addMix ({ .id = "b", .mixes = { makeMix (6) } });
        CHECK (getVersions (known.links[0]) == juce::StringArray { "Mix 6", "Mix 5", "Mix 3" });
    }

    // How many a link holds isn't known: it keeps all. And another link is the first from then on.
    known.mostMixes = 0;
    known.addMix ({ .id = "b", .mixes = { makeMix (7) } });
    CHECK (getVersions (known.links[0]) == juce::StringArray { "Mix 7", "Mix 6", "Mix 5", "Mix 3" });
    known.addMix ({ .id = "c", .mixes = { makeMix (1) } });
    CHECK (getIDs (known) == juce::StringArray { "c", "b", "a" });
    CHECK_FALSE (known.links[0].notes.has_value());
}

TEST_CASE ("A song being taken down as Phazite quits still is, unless the server takes too long")
{
    Setup setup;
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.sharing->stopSharing ("link-1");
    setup.sharing = nullptr;
    CHECK (setup.server.getSharedIDs().isEmpty());

    // This answer never ends.
    setup.server.refusals = { { .method = "DELETE", .error = "try_again", .holds = true } };
    setup.server.add ("song", "Night Drive", 0, 0);
    setup.sharing = setup.makeService (1, 1);
    setup.sharing->stopSharing ("song");
    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getRequests ("DELETE").size() == 2; }));
    setup.sharing = nullptr;
    CHECK (setup.server.getSharedIDs() == juce::StringArray { "song" });
}

TEST_CASE ("The songs shared are listed as the server says, and one is taken down")
{
    Setup setup;
    struct Counter final : public juce::ChangeListener
    {
        int count = 0;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
    } changes;
    setup.sharing->addChangeListener (&changes);
    CHECK_FALSE (setup.sharing->getLinks().has_value()); // nothing is asked by itself

    // Before a song is shared there are none, and the server isn't told that somebody looked.
    CHECK (setup.list().links.empty());
    CHECK (setup.server.server.countRequests() == 0);
    CHECK_FALSE (setup.keyFile.exists());
    REQUIRE (setup.send (makeSong()).result->wasOk());

    setup.server.add ("older", "House Groove", 3, 12);
    setup.server.add ("oldest", "Lullaby", 0, 0);
    const auto listed = setup.list();
    CHECK (listed.most == 25);
    CHECK (listed.mostMixes == 5);
    REQUIRE (listed.links.size() == 3);
    const auto older = std::find_if (listed.links.begin(), listed.links.end(), [] (const auto& link) { return link.id == "older"; });
    REQUIRE (older != listed.links.end());
    CHECK (older->getTitle() == "House Groove");
    CHECK (older->notes == 12);
    CHECK (older->openNotes == 12);
    CHECK (older->ends == juce::Time (firstDay + 33 * (month / 30)));
    REQUIRE (older->mixes.size() == 1);
    CHECK (older->mixes[0].version == "Mix");
    CHECK (older->mixes[0].made == juce::Time (firstDay + 3 * (month / 30)));

    // While it is asked and once it has answered, those who show it hear of it.
    REQUIRE (dispatchMessagesUntil ([&changes] { return changes.count > 0; }));
    changes.count = 0;
    setup.sharing->stopSharing ("older");
    CHECK (setup.sharing->isAsking());
    CHECK (setup.sharing->getLinks()->links.size() == 3); // as it was said last
    setup.waitForList();
    REQUIRE (dispatchMessagesUntil ([&changes] { return changes.count > 0; }));
    CHECK (setup.sharing->getLinks()->links.size() == 2);
    CHECK (setup.server.getRequests ("DELETE").back().path == juce::String (linksPath) + "/older");

    setup.sharing->stopSharing ("older"); // which is over already
    setup.waitForList();
    CHECK (setup.sharing->getLinksProblem().isEmpty());

    // One that can't be taken down is still there; and a list that doesn't come leaves the last one, with why.
    setup.server.refusals = { { .method = "DELETE", .error = "try_again" } };
    setup.sharing->stopSharing ("oldest");
    setup.waitForList();
    CHECK (setup.sharing->getLinksProblem().contains ("in a few minutes"));
    CHECK (setup.sharing->getLinks()->links.size() == 2);
    CHECK (setup.list().links.size() == 2);
    CHECK (setup.sharing->getLinksProblem().isEmpty());

    // The latest list alone counts: the one before it is given up as it comes, and its end tells nothing.
    setup.server.answerListWith (ChatServer::Answer { .pieces = { R"({"most":25,)" }, .holds = true, .rest = { R"("links":[]})" } });
    const auto numAsked = setup.server.server.countRequests();
    setup.sharing->askForLinks();
    REQUIRE (dispatchMessagesUntil ([&setup, numAsked] { return setup.server.server.countRequests() == numAsked + 1; }));
    setup.sharing->askForLinks();
    REQUIRE (dispatchMessagesUntil ([&setup, numAsked] { return setup.server.server.countRequests() == numAsked + 2; }));
    phazite::test::dispatchPendingMessages(); // the first one's end, which came before the second was asked for
    CHECK (setup.server.server.countGone() == 1);
    CHECK (setup.sharing->isAsking());
    CHECK (setup.sharing->getLinksProblem().isEmpty());
    CHECK (setup.sharing->getLinks()->links.size() == 2);
    setup.server.server.release();
    setup.waitForList();
    CHECK (setup.sharing->getLinksProblem().isEmpty());
    CHECK (setup.sharing->getLinks()->links.empty());
    setup.sharing->removeChangeListener (&changes);
}

TEST_CASE ("What the server answers is read only where it is a link of its own")
{
    const juce::String address ("https://share.example.com");
    const std::string mix = R"({"number":1,"ends":1801092000000})";
    const auto readWith = [&address] (const std::string& id, const std::string& page, const std::string& rest)
    { return SharingServer::readLink ("{\"id\":\"" + id + "\",\"page\":\"" + page + "\"," + rest + "}", address); };
    const auto read = [&readWith, &mix] (const std::string& id, const std::string& page)
    { return readWith (id, page, R"("ends":1801092000000,"mixes":[)" + mix + "]"); };
    const auto readRest = [&readWith] (const std::string& rest) { return readWith ("a", "https://share.example.com/s/a", rest); };

    const auto link = read ("aB3-_x", "https://share.example.com/s/aB3-_x");
    REQUIRE (link.has_value());
    CHECK (link->ends == juce::Time (1'801'092'000'000));
    CHECK_FALSE (link->notes.has_value());
    CHECK_FALSE (link->openNotes.has_value());
    REQUIRE (link->mixes.size() == 1);
    CHECK (link->mixes[0].isReady);
    CHECK (link->mixes[0].stems == 0);

    const auto full =
        readRest (R"("ends":1,"notes":3,"openNotes":2,"mixes":[{"number":2,"ends":1,"stems":8,"isReady":false,"title":" A\u0007\nB "}])");
    REQUIRE (full.has_value());
    CHECK (full->mixes[0].title == "A B");
    CHECK (full->mixes[0].stems == 8);
    CHECK_FALSE (full->mixes[0].isReady);
    CHECK (full->notes == 3);
    CHECK (full->openNotes == 2);
    const auto odd = readRest (R"("ends":1,"notes":4294967299,"openNotes":-3,"mixes":[)" + mix + "]");
    CHECK (odd->notes == 1'000'000);
    CHECK (odd->openNotes == 0);
    CHECK (readRest (R"("ends":1,"mixes":[{"number":1,"ends":1,"stems":4294967299}])")->mixes[0].stems == phazite::maxSharedStems);
    CHECK (readRest (R"("ends":1,"mixes":[{"number":1,"ends":1,"stems":-3}])")->mixes[0].stems == 0);
    CHECK (readRest (R"("ends":1,"mixes":[{"number":1,"ends":1,"stems":[{}]}])")->mixes[0].stems == 0);

    // Its mixes come the newest first, whatever order they were said in, and it is called as the one its listeners hear first.
    const std::string first = R"({"number":1,"ends":1,"title":"Slow Burn"})", second = R"({"number":2,"ends":1,"title":"Night Drive"})",
                      waiting = R"({"number":3,"ends":1,"title":"Third","isReady":false})";
    const auto several = readRest (R"("ends":1,"mixes":[)" + first + "," + waiting + "," + second + "]");
    REQUIRE (several.has_value());
    REQUIRE (several->mixes.size() == 3);
    CHECK (several->mixes[0].number == 3);
    CHECK (several->mixes[1].number == 2);
    CHECK (several->mixes[2].number == 1);
    CHECK (several->getTitle() == "Night Drive");
    CHECK (readRest (R"("ends":1,"mixes":[)" + waiting + "]")->getTitle() == "Third");

    // A moment that can't be shown as a day everywhere is the nearest that can: Windows has none after the year 3000.
    CHECK (readRest (R"("ends":9000000000000000000,"mixes":[)" + mix + "]")->ends == juce::Time (32'503'679'999'000));
    const auto early = readRest (R"("ends":-5,"mixes":[{"number":1,"ends":-5,"made":-5}])");
    CHECK (early->ends == juce::Time (0));
    CHECK (early->mixes[0].ends == juce::Time (0));
    CHECK (early->mixes[0].made == juce::Time (0));

    // Its page opens in the browser, and its ID and its mixes' numbers go into addresses.
    CHECK_FALSE (read ("a", "https://elsewhere.example.com/s/a").has_value());
    CHECK_FALSE (read ("a", "https://share.example.com.elsewhere.com/s/a").has_value());
    CHECK_FALSE (read ("a", "http://share.example.com/s/a").has_value());
    CHECK_FALSE (read ("a", "file:///C:/Windows/System32/calc.exe").has_value());
    CHECK_FALSE (read ("a", R"(https://share.example.com/s/a\" & calc)").has_value());
    CHECK_FALSE (read ("../notes", "https://share.example.com/s/a").has_value());
    CHECK_FALSE (read ("", "https://share.example.com/s/a").has_value());
    CHECK_FALSE (read (std::string (101, 'a'), "https://share.example.com/s/a").has_value());
    CHECK_FALSE (readRest (R"("ends":"soon","mixes":[)" + mix + "]").has_value());
    CHECK_FALSE (SharingServer::readLink ("[]", address).has_value());
    CHECK_FALSE (SharingServer::readLink ("", address).has_value());

    // A link always has a mix, and each of its mixes a number and an end.
    CHECK (readRest (R"("ends":1,"mixes":[)" + mix + "]").has_value());

    for (const auto* wrong : { R"("ends":1)", R"("ends":1,"mixes":[])", R"("ends":1,"mixes":{})", R"("ends":1,"mixes":[{"ends":1}])",
                               R"("ends":1,"mixes":[{"number":1}])", R"("ends":1,"mixes":[{"number":0,"ends":1}])",
                               R"("ends":1,"mixes":[{"number":-1,"ends":1}])", R"("ends":1,"mixes":[{"number":4294967297,"ends":1}])",
                               R"("ends":1,"mixes":[{"number":"1/../..","ends":1}])", R"("ends":1,"mixes":[{"number":2,"ends":1},{}])" })
    {
        CAPTURE (std::string (wrong));
        CHECK_FALSE (readRest (wrong).has_value());
    }

    const auto good = R"({"id":"a","page":"https://share.example.com/s/a","ends":1,"mixes":[)" + mix + "]}";
    CHECK (SharingServer::readLinks (R"({"most":25,"links":[)" + good + "]}", address)->links.size() == 1);
    CHECK (SharingServer::readLinks (R"({"most":25,"links":[]})", address)->most == 25);
    CHECK (SharingServer::readLinks (R"({"most":25,"links":[]})", address)->mostMixes == 0); // which nobody says then
    CHECK (SharingServer::readLinks (R"({"most":25,"mostMixes":5,"links":[]})", address)->mostMixes == 5);
    CHECK_FALSE (SharingServer::readLinks (R"({"most":25,"links":[)" + good + ",{}]}", address).has_value());
    CHECK_FALSE (SharingServer::readLinks (R"({"links":[]})", address).has_value());
    CHECK_FALSE (SharingServer::readLinks (R"({"most":25,"links":{}})", address).has_value());

    // What is written of links, for a file that keeps some, is read back as it was.
    const phazite::SharedLinks written { .most = 25,
                                         .mostMixes = 5,
                                         .links = { { .id = "a",
                                                      .page = "https://share.example.com/s/a",
                                                      .ends = juce::Time (9),
                                                      .notes = 3,
                                                      .openNotes = 2,
                                                      .mixes = { { .number = 4,
                                                                   .title = "Night Drive",
                                                                   .version = "Mix 4",
                                                                   .made = juce::Time (8),
                                                                   .ends = juce::Time (10),
                                                                   .stems = 8,
                                                                   .isReady = false },
                                                                 { .number = 2, .made = juce::Time (7), .ends = juce::Time (9) } } },
                                                    { .id = "b",
                                                      .page = "https://share.example.com/s/b",
                                                      .ends = juce::Time (1),
                                                      .mixes = { { .number = 1, .ends = juce::Time (1) } } } } };
    const auto readBack = SharingServer::readLinks (phazite::writeJson (SharingServer::writeLinks (written)), address);
    REQUIRE (readBack.has_value());
    CHECK (readBack->most == 25);
    CHECK (readBack->mostMixes == 5);
    CHECK (readBack->links == written.links);

    // A mix just made: its number, and where its sound goes, and its stems', with the key to all the songs shared.
    const auto readMade = [&address] (const std::string& rest)
    { return SharingServer::readMade (R"({"id":"a","page":"https://share.example.com/s/a","ends":7)" + rest + "}", address); };
    const auto made = readMade (R"(,"mix":3,"upload":{"method":"PUT","url":"https://share.example.com/api/v1/links/a/mixes/3/sound"})");
    REQUIRE (made.has_value());
    CHECK (made->soundAddress == "https://share.example.com/api/v1/links/a/mixes/3/sound");
    CHECK (made->link.id == "a");
    REQUIRE (made->link.mixes.size() == 1);
    CHECK (made->link.mixes[0].number == 3);
    CHECK (made->link.mixes[0].ends == juce::Time (7));
    CHECK_FALSE (made->link.mixes[0].isReady);
    CHECK (readMade (R"(,"mix":3,"upload":{"url":"https://elsewhere.example.com/a"})")->soundAddress.isEmpty());
    CHECK (readMade (R"(,"mix":3)")->soundAddress.isEmpty());
    CHECK (made->stemsAddress.isEmpty());
    const auto parts =
        readMade (R"(,"mix":3,"stemsUpload":{"method":"PUT","url":"https://share.example.com/api/v1/links/a/mixes/3/stems"})");
    REQUIRE (parts.has_value());
    CHECK (parts->soundAddress.isEmpty());
    CHECK (parts->stemsAddress == "https://share.example.com/api/v1/links/a/mixes/3/stems");
    CHECK (readMade (R"(,"mix":3,"stemsUpload":{"url":"https://elsewhere.example.com/a"})")->stemsAddress.isEmpty());
    CHECK_FALSE (readMade (R"(,"upload":{"url":"https://share.example.com/a"})").has_value());
    CHECK_FALSE (readMade (R"(,"mix":0)").has_value());

    for (const auto* right :
         { "https://share.example.com", "https://phazite-share.name.workers.dev", "http://localhost:8787", "http://127.0.0.1:80" })
        CHECK (SharingServer::isAddress (right));

    for (const auto* wrong : { "", "https://", "http://share.example.com", "http://localhost.example.com", "https://share.example.com/",
                               "ftp://localhost", "https://name:word@example.com", "share.example.com" })
        CHECK_FALSE (SharingServer::isAddress (wrong));
}

TEST_CASE ("What listeners wrote on a link is read without the key, and comes again only once it changed; the key ticks one off")
{
    const phazite::test::WithWeb web;
    SharingStandIn server;
    server.add ("a", "Night Drive", 0.0, 2);
    SharingServer asked (server.getAddress(), "the key");
    using Kind = SharingServer::Outcome::Kind;
    juce::String tag;
    std::vector<ListenerNote> notes;

    const auto countWithKey = [&server]
    {
        return std::ranges::count_if (server.server.getRequests(),
                                      [] (const auto& r) { return r.getHeader ("Authorization") == "Bearer the key"; });
    };

    CHECK (asked.getNotes ("a", tag, notes).kind == Kind::done);
    REQUIRE (notes.size() == 2);
    CHECK (notes[1]
           == ListenerNote { .id = "note-2",
                             .mix = 1,
                             .version = "Mix",
                             .seconds = 2.0,
                             .bar = 2.0,
                             .text = "Note 2",
                             .made = juce::Time (firstDay) });
    CHECK (tag == "\"0\"");
    REQUIRE (server.getRequests ("GET", "/a/notes").size() == 1);
    const auto first = server.getRequests ("GET", "/a/notes")[0];
    CHECK (first.getHeader ("Authorization").isEmpty());
    CHECK (first.getHeader ("If-None-Match").isEmpty());
    CHECK (first.getHeader ("User-Agent") == "Phazite/" + phazite::getVersionString());

    // As they were: what is known of them stays.
    notes[0].text = "As it is known";
    CHECK (asked.getNotes ("a", tag, notes).kind == Kind::done);
    CHECK (server.getRequests ("GET", "/a/notes")[1].getHeader ("If-None-Match") == "\"0\"");
    CHECK (notes[0].text == "As it is known");
    CHECK (countWithKey() == 0);

    // One ticked off, the tick taken away, and one deleted: that is the song's maker's to do, so the key goes along.
    CHECK (asked.tickNote ("a", "note-2", true).kind == Kind::done);
    CHECK (server.getRequests ("PUT", "/a/notes/note-2/done").size() == 1);
    CHECK (asked.getNotes ("a", tag, notes).kind == Kind::done);
    CHECK (notes[0].text == "Note 1");
    CHECK (notes[1].isDone);
    CHECK (asked.tickNote ("a", "note-2", false).kind == Kind::done);
    CHECK_FALSE (server.getNotes ("a")[1].isDone);
    CHECK (asked.removeNote ("a", "note-1").kind == Kind::done);
    CHECK (countWithKey() == 3);
    CHECK (asked.getNotes ("a", tag, notes).kind == Kind::done);
    REQUIRE (notes.size() == 1);
    CHECK (notes[0].id == "note-2");
}

TEST_CASE ("A reply goes under its note with the key, by an ID of its own; and is taken back")
{
    using Kind = SharingServer::Outcome::Kind;
    const phazite::test::WithWeb web;
    SharingStandIn server;
    server.add ("a", "Night Drive", 0.0, 2);
    server.now = firstDay + 5;
    SharingServer asked (server.getAddress(), "the key");
    ListenerReply reply { .id = "mine",
                          .text = juce::String::fromUTF8 ("The \"drums\"?\nGl\xc3\xa4"
                                                          "ttet \xf0\x9f\xa5\x81"),
                          .name = "August" };
    CHECK (asked.putReply ("a", "note-2", reply).kind == Kind::done);
    const auto sent = server.getRequests ("PUT", "/a/notes/note-2/replies/mine");
    REQUIRE (sent.size() == 1);
    CHECK (sent[0].getHeader ("Authorization") == "Bearer the key");
    CHECK (sent[0].getHeader ("Content-Type") == "application/json");
    CHECK (sent[0].readBody().size() == 2); // who wrote it is the key's to say, and when, the server's
    CHECK (sent[0].readBody().find ("text")->asText() == reply.text);
    CHECK (sent[0].readBody().find ("name")->asText() == reply.name);

    juce::String tag;
    std::vector<ListenerNote> notes;
    CHECK (asked.getNotes ("a", tag, notes).kind == Kind::done);
    REQUIRE (notes.size() == 2);
    CHECK (notes[0].replies.empty());
    reply.made = juce::Time (firstDay + 5);
    reply.isFromOwner = true;
    CHECK (notes[1].replies == std::vector<ListenerReply> { reply });

    // One of the same ID that says something else is the same one, changed; and it goes alone.
    reply.text = "The snare";
    CHECK (asked.putReply ("a", "note-2", reply).kind == Kind::done);
    CHECK (asked.getNotes ("a", tag, notes).kind == Kind::done);
    CHECK (notes[1].replies == std::vector<ListenerReply> { reply });
    CHECK (asked.removeReply ("a", "note-2", "mine").kind == Kind::done);
    REQUIRE (server.getRequests ("DELETE", "/a/notes/note-2/replies/mine").size() == 1);
    CHECK (server.getRequests ("DELETE")[0].getHeader ("Authorization") == "Bearer the key");
    CHECK (server.getNotes ("a").size() == 2);
    CHECK (server.getNotes ("a")[1].replies.empty());

    // Under a note that has gone there is no room; nor is there a reply to take back.
    CHECK (asked.putReply ("a", "note-3", reply).kind == Kind::gone);
    CHECK (asked.putReply ("a", "note-3", reply).problem == "The note isn't there any more.");
    CHECK (asked.removeReply ("a", "note-3", "mine").kind == Kind::done);

    // Too many are on the link: for good, not for now.
    server.refusals = { { .method = "PUT", .status = 409, .error = "too_many" } };
    const auto full = asked.putReply ("a", "note-1", reply);
    CHECK (full.kind == Kind::refused);
    CHECK (full.problem == "There's no room for more replies on this link.");
}

TEST_CASE ("Whoever listens to links hears of each as it begins and as it changes, without the key, until that ends")
{
    using Kind = SharingServer::Outcome::Kind;
    using Heard = SharingServer::Heard;
    const phazite::test::WithWeb web;

    SUBCASE ("Of each as it changes")
    {
        SharingStandIn server;
        server.add ("a", "Night Drive", 0.0, 2);
        server.add ("b", "Slow Burn", 0.0, 0);
        SharingServer asked (server.getAddress(), "the key");
        std::vector<Heard> heard;
        const auto answer = asked.listen ({ "a", "gone", "b" },
                                          [&] (const Heard& one)
                                          {
                                              heard.push_back (one);

                                              // What happens then on the server's side, and what is heard of it before the next.
                                              if (heard.size() == 3)
                                                  server.setNotes ("a", {});
                                              else if (heard.size() == 4)
                                                  server.end ("b");
                                              else if (heard.size() == 5)
                                                  server.endListening();
                                          });
        CHECK (answer.kind == Kind::done);
        CHECK (heard == std::vector<Heard> { { "a", 0 }, { "gone", std::nullopt }, { "b", 0 }, { "a", 1 }, { "b", std::nullopt } });
        const auto requests = server.server.getRequests();
        REQUIRE (requests.size() == 1);
        CHECK (requests[0].method == "GET");
        CHECK (requests[0].path.startsWith (phazite::test::livePath));
        CHECK (phazite::test::readLinksListened (requests[0].path) == juce::StringArray { "a", "gone", "b" });
        CHECK (requests[0].getHeader ("Authorization").isEmpty());
        CHECK_FALSE (requests[0].head.contains ("the key"));
    }

    SUBCASE ("Until it is cancelled, from another thread too")
    {
        SharingStandIn server;
        server.add ("a", "Night Drive", 0.0, 2);
        SharingServer asked (server.getAddress(), "the key");
        juce::WaitableEvent begun;
        phazite::BackgroundJobs elsewhere ("Test cancel", 1, juce::Thread::Priority::normal);
        elsewhere.add (
            [&] (const phazite::BackgroundJobs::ShouldStop&)
            {
                begun.wait (phazite::test::hangTimeout);
                asked.cancel();
            });
        auto numHeard = 0;
        asked.listen ({ "a" },
                      [&] (const Heard&)
                      {
                          ++numHeard;
                          begun.signal();
                      });
        CHECK (numHeard == 1);
        CHECK (asked.isCancelled());

        // The server sees it go.
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

        while (server.countListeners() > 0 && juce::Time::getMillisecondCounter() < deadline)
            juce::Thread::sleep (1);

        CHECK (server.countListeners() == 0);
    }

    SUBCASE ("Whatever pieces it comes in, and nothing that isn't asked for or isn't the server's")
    {
        const auto listen = [] (std::vector<std::string> pieces, std::vector<Heard>& heard)
        {
            const ChatServer server ([&pieces] (const ChatServer::Request&)
                                     { return ChatServer::Answer { .pieces = pieces, .headers = "Content-Type: text/event-stream\r\n" }; });
            return SharingServer (server.getAddress(), "key").listen ({ "a", "b" }, [&heard] (const Heard& one) { heard.push_back (one); });
        };

        std::vector<Heard> heard;
        const auto answer =
            listen ({ "retry: 20", "00\n\nda", "ta: {\"id\":\"a\",\"chan", "ges\":17}\n", "\ndata: {\"id\":\"c\",\"changes\":1}\n\n",
                      ": a word between\n\ndata:{\"id\":\"b\"}\r\n\r\ndata: nothing\n\ndata: {\"id\":\"a\",\"changes\":18}" },
                    heard);
        CHECK (answer.kind == Kind::done);
        CHECK (heard == std::vector<Heard> { { "a", 17 }, { "b", std::nullopt } }); // the last one's line never ended

        // A page that something on the way answers with, or a line without an end: neither is the server's.
        for (const auto& other : { std::string ("<html>\n<p>Welcome</p>\n</html>\n"), std::string (100'000, 'a'), std::string() })
        {
            CAPTURE (other.substr (0, 20));
            heard.clear();
            const auto wrong = listen ({ other }, heard);
            CHECK (wrong.kind == Kind::later);
            CHECK (wrong.problem.isNotEmpty());
            CHECK (heard.empty());
        }

        // Nor is a line longer than any of the server's, after which nothing is heard.
        heard.clear();
        const auto tooLong = listen ({ "data: {\"id\":\"a\",\"changes\":1,\"more\":\"" + std::string (2000, 'a') + "\"}\n\n",
                                       "data: {\"id\":\"a\",\"changes\":2}\n\n" },
                                     heard);
        CHECK (tooLong.kind == Kind::later);
        CHECK (heard.empty());
    }
}

TEST_CASE ("While Phazite listens the server is asked and answers as ever")
{
    // On Windows a program has two connections to a server unless it asks for more: one that listens would keep one of them.
    using Kind = SharingServer::Outcome::Kind;
    const phazite::test::WithWeb web;
    SharingStandIn server;
    server.add ("a", "Night Drive", 0.0, 2);
    std::vector<std::unique_ptr<SharingServer>> listening;
    std::atomic<int> numHeard { 0 };
    phazite::BackgroundJobs elsewhere ("Test listening", 3, juce::Thread::Priority::normal);

    for (int i = 0; i < 3; ++i)
    {
        listening.push_back (std::make_unique<SharingServer> (server.getAddress(), "the key"));
        elsewhere.add ([&numHeard, &asked = *listening.back()] (const phazite::BackgroundJobs::ShouldStop&)
                       { asked.listen ({ "a" }, [&numHeard] (const SharingServer::Heard&) { ++numHeard; }); });
    }

    // Without asking for more the third would hear nothing before one of the others ends, nor would anything be answered.
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

    while (numHeard < 3 && juce::Time::getMillisecondCounter() < deadline)
        juce::Thread::sleep (1);

    CHECK (numHeard == 3);
    juce::String tag;
    std::vector<phazite::ListenerNote> notes;
    CHECK (SharingServer (server.getAddress(), "the key").getNotes ("a", tag, notes).kind == Kind::done);
    CHECK (notes.size() == 2);

    for (const auto& asked : listening)
        asked->cancel();

    elsewhere.waitForAll();
}

TEST_CASE ("How Phazite was used, and where it stopped, go word for word, with nothing that says whose they are")
{
    using Kind = SharingServer::Outcome::Kind;
    const phazite::test::WithWeb web;
    ChatServer server ([] (const ChatServer::Request&) { return ChatServer::Answer { .status = 204 }; });
    SharingServer asked (server.getAddress(), "the key");
    const juce::String day ("{\n  \"day\": \"2026-12-29\"\n}");
    const auto report = juce::String::fromUTF8 ("Phazite crash report\nSystem: Windows 11 \xc2\xb7 x64\n");
    CHECK (asked.sendUsage (day).kind == Kind::done);
    CHECK (asked.sendCrash (report).kind == Kind::done);

    const auto requests = server.getRequests();
    REQUIRE (requests.size() == 2);
    CHECK (requests[0].path == "/api/v1/usage");
    CHECK (requests[0].getHeader ("Content-Type") == "application/json");
    CHECK (phazite::toString (requests[0].body) == day);
    CHECK (requests[1].path == "/api/v1/crashes");
    CHECK (requests[1].getHeader ("Content-Type") == "text/plain; charset=utf-8");
    CHECK (phazite::toString (requests[1].body) == report);

    for (const auto& request : requests)
    {
        CHECK (request.method == "POST");
        CHECK (request.getHeader ("Authorization").isEmpty());
        CHECK_FALSE (request.head.contains ("the key"));
    }
}

TEST_CASE ("What the server says to a question about notes means that they are gone, that it won't, or that it may work later")
{
    using Kind = SharingServer::Outcome::Kind;

    struct Case
    {
        int status;
        juce::String error;
        Kind kind;
    };

    // By its own word for why: what else is on the way, a hotel's page before one signs in, say, may answer with a 404 too.
    const std::vector<Case> all {
        { 404, "not_found", Kind::gone },
        { 410, "note_gone", Kind::gone },
        { 403, "not_yours", Kind::refused },
        { 401, "no_key", Kind::refused },
        { 400, "bad_request", Kind::refused },
        { 405, "not_allowed", Kind::refused },
        { 413, "too_big", Kind::refused },
        { 429, "too_often", Kind::later },
        { 503, "try_again", Kind::later },
        { 404, {}, Kind::later },
        { 403, {}, Kind::later },
        { 500, {}, Kind::later },
        { 302, {}, Kind::later },
    };

    const phazite::test::WithWeb web;

    for (const auto& answered : all)
    {
        INFO (answered.status, " ", answered.error.toStdString());
        SharingStandIn server;
        server.add ("a", "Night Drive", 0.0, 1);
        server.refusals = {
            { .method = "GET", .status = answered.status, .error = answered.error, .times = 2 },
            { .method = "PUT", .status = answered.status, .error = answered.error, .times = 2 },
            { .method = "DELETE", .status = answered.status, .error = answered.error, .times = 3 },
            { .method = "POST", .status = answered.status, .error = answered.error, .times = 2 },
        };
        SharingServer asked (server.getAddress(), "the key");
        juce::String tag ("\"known\"");
        std::vector<ListenerNote> notes { { .id = "known", .mix = 1 } };

        for (const auto& answer :
             { asked.getNotes ("a", tag, notes), asked.tickNote ("a", "note-1", true), asked.tickNote ("a", "note-1", false),
               asked.removeNote ("a", "note-1"), asked.putReply ("a", "note-1", { .id = "mine", .text = "Yes" }),
               asked.removeReply ("a", "note-1", "mine"), asked.listen ({ "a" }, [] (const SharingServer::Heard&) { CHECK (false); }),
               asked.sendUsage ("{}"), asked.sendCrash ("Phazite crash report") })
        {
            CHECK (answer.kind == answered.kind);
            CHECK (answer.problem.isNotEmpty());
        }

        // What was known of them is still.
        CHECK (tag == "\"known\"");
        REQUIRE (notes.size() == 1);
        CHECK (notes[0].id == "known");
        CHECK (server.getNotes ("a").size() == 1);
    }

    // An answer that says all is well and isn't the server's.
    for (const std::string body : { "<html>Welcome</html>", "{}", "{\"notes\":{}}", "{\"notes\":[{\"id\":\"a\"}]}",
                                    R"({"notes":[{"id":"a","mix":1,"at":1,"bar":1,"replies":[{"text":"Yes"}]}]})" })
    {
        CAPTURE (body);
        const ChatServer other ([&body] (const ChatServer::Request&)
                                { return ChatServer::Answer { .pieces = { body }, .headers = "ETag: \"new\"\r\n" }; });
        juce::String tag;
        std::vector<ListenerNote> notes { { .id = "known", .mix = 1 } };
        const auto answer = SharingServer (other.getAddress(), "key").getNotes ("a", tag, notes);
        CHECK (answer.kind == Kind::later);
        CHECK (answer.problem.isNotEmpty());
        CHECK (tag.isEmpty());
        CHECK (notes.size() == 1);
    }
}

TEST_CASE ("What a listener wrote is read as words that can be shown, at a place in the song")
{
    const auto read = [] (const std::string& rest) -> std::optional<ListenerNote>
    {
        const auto record = phazite::readJson (R"({"id":"a-1")" + rest + "}").value;
        REQUIRE (record.has_value());
        return SharingServer::readNote (*record);
    };

    const std::string placed = R"(,"mix":2,"at":3.5,"bar":2.75)";
    const auto plain = read (placed);
    REQUIRE (plain.has_value());
    CHECK (*plain == ListenerNote { .id = "a-1", .mix = 2, .seconds = 3.5, .bar = 2.75 });

    // Its words keep their lines, no more than one of them empty in a row, and nothing in them that shows nothing or turns the
    // text around it; who wrote it, and what its mix was called, are one line.
    const auto full =
        read (placed + R"(,"text":"  Too\tloud \r\n\n\r\n here\u0007\u202e!\n\n","name":" Mia\n\u200fK. ","version":"Mix\n2",)"
              + R"("made":1798500000000,"isDone":true,"stem":" Slap\n\u202ebass ")");
    REQUIRE (full.has_value());
    CHECK (full->stem == "Slap bass");
    CHECK (full->text == "Too loud\n\nhere!");
    CHECK (full->name == "Mia K.");
    CHECK (full->version == "Mix 2");
    CHECK (full->made == juce::Time (firstDay));
    CHECK (full->isDone);
    CHECK (read (placed + R"(,"text":")" + std::string (3000, 'a') + "\"")->text.length() == 2000);
    CHECK (read (placed + R"(,"name":")" + std::string (3000, 'a') + "\"")->name.length() == 60);
    CHECK (read (placed + R"(,"stem":")" + std::string (3000, 'a') + "\"")->stem.length() == phazite::maxSharedName);
    CHECK (*read (placed + R"(,"stem":"Bass")") != *plain); // about a part of the song, it is another

    // A place that no song has is the nearest that one can.
    const auto far = read (R"(,"mix":1,"at":1e300,"bar":1e300)"), before = read (R"(,"mix":1,"at":-3,"bar":0.2)");
    REQUIRE (far.has_value());
    REQUIRE (before.has_value());
    CHECK (far->seconds == doctest::Approx (phazite::maxSharedSeconds));
    CHECK (far->bar == doctest::Approx (phazite::maxSharedBars + 1.0));
    CHECK (before->seconds == doctest::Approx (0.0));
    CHECK (before->bar == doctest::Approx (1.0));

    // One that says no place, no mix, or a name that would lead elsewhere in an address isn't one; and a list with such a one
    // isn't a list.
    for (const std::string wrong : { R"(,"mix":2,"at":3.5)", R"(,"mix":2,"bar":3)", R"(,"at":1,"bar":3)", R"(,"mix":0,"at":1,"bar":3)",
                                     R"(,"mix":2,"at":"soon","bar":3)", R"(,"mix":2,"at":1,"bar":null)" })
    {
        CAPTURE (wrong);
        CHECK_FALSE (read (wrong).has_value());
    }

    const auto readList = [&placed] (const std::string& ids)
    {
        std::string list;

        for (const auto& id : juce::StringArray::fromTokens (juce::String (ids), " ", {}))
            list += (list.empty() ? "" : ",") + ("{\"id\":\"" + id.toStdString() + "\"") + placed + "}";

        const auto record = phazite::readJson ("{\"notes\":[" + list + "]}").value;
        REQUIRE (record.has_value());
        const auto notes = SharingServer::readNotes (*record);
        return notes.has_value() ? (int) notes->size() : -1;
    };

    CHECK (readList ("a b c") == 3);
    CHECK (readList ("") == 0);
    CHECK (readList ("a ../b c") == -1);
    CHECK (readList ("a b?c") == -1);

    // The replies to one are read as it is, the first written first; without its list of them there are none.
    const auto replied =
        read (placed + R"(,"replies":[{"id":"r-1","text":" Which\n\n\n drum?\u202e ","name":" August\n","made":1798500000001,)"
              + R"("isMine":false,"isFromOwner":true},{"id":"r-2","text":"The snare"}])");
    REQUIRE (replied.has_value());
    CHECK (replied->replies
           == std::vector<ListenerReply> {
               { .id = "r-1", .text = "Which\n\ndrum?", .name = "August", .made = juce::Time (firstDay + 1), .isFromOwner = true },
               { .id = "r-2", .text = "The snare" } });
    CHECK (*replied != *plain); // a note is another with them, though it says the same

    // One without an ID that can be asked for makes the note one that can't be read, as does what isn't a list.
    for (const std::string wrong : { R"([{"text":"Yes"}])", R"([{"id":"../b","text":"Yes"}])", R"([7])", "{}", "7" })
    {
        CAPTURE (wrong);
        CHECK_FALSE (read (placed + ",\"replies\":" + wrong).has_value());
    }

    // Written for a file, one is read back as it was.
    CHECK (SharingServer::readNote (SharingServer::writeNote (*full)) == full);
    CHECK (SharingServer::readNote (SharingServer::writeNote (*replied)) == replied);
    CHECK (SharingServer::readReply (SharingServer::writeReply (replied->replies[0])) == replied->replies[0]);
}

TEST_CASE ("Words for a note are as the server keeps them: no longer than it takes them, by its own count")
{
    const auto drum = juce::String::fromUTF8 ("\xf0\x9f\xa5\x81"); // which counts as two
    const auto count = [] (const juce::String& text)
    { return (int) juce::CharPointer_UTF16::getBytesRequiredFor (text.getCharPointer()) / 2; };
    CHECK (SharingServer::toNoteText (" One \r\n\r\n\n two\t ") == "One\n\ntwo");
    CHECK (SharingServer::toNoteText (juce::String::repeatedString (drum, 1500)) == juce::String::repeatedString (drum, 1000));
    CHECK (count (SharingServer::toNoteText ("a" + juce::String::repeatedString (drum, 1500))) == 1999);
    CHECK (count (SharingServer::toNoteText (juce::String::repeatedString ("a\n", 1500))) == 1999);
    CHECK (SharingServer::toNoteName (juce::String::repeatedString (drum, 40)) == juce::String::repeatedString (drum, 30));
    CHECK (SharingServer::toNoteName (" August\nB. ") == "August B.");

    // What joins emoji, or parts the letters of a word in Persian, stays between those it stands between: not at an end, beside
    // a space, nor twice.
    const auto singer = juce::String::fromUTF8 ("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x8e\xa4"); // a woman, joined to a microphone
    const auto goes =
        juce::String::fromUTF8 ("\xd9\x85\xdb\x8c\xe2\x80\x8c\xd8\xb1\xd9\x88\xd8\xaf"); // "mi-ravad", with what parts its letters
    const auto joiner = juce::String::charToString (0x200d);

    for (const auto& shown : { singer, goes, "One " + singer + ", " + goes + "\n" + singer + singer })
    {
        CHECK (SharingServer::toNoteText (shown) == shown);
        CHECK (SharingServer::toNoteName (shown) == shown.replace ("\n", " "));
    }

    CHECK (SharingServer::toNoteText (joiner + "a" + joiner + joiner + "b" + joiner) == "a" + joiner + "b");
    CHECK (SharingServer::toNoteText ("a" + joiner + " b " + joiner + "c" + joiner + " " + joiner + "d") == "a b c d");
    CHECK (SharingServer::toNoteText ("a " + joiner + juce::String::charToString (0x200b) + joiner + "b") == "a b");
    CHECK (SharingServer::toNoteName (juce::String::repeatedString ("n", 59) + joiner + "m") == juce::String::repeatedString ("n", 59));
    CHECK (SharingServer::toNoteText (joiner + "\n" + joiner).isEmpty());

    // Where nothing shows there is nothing.
    for (const auto* empty : { "", " \n ", "\xe2\x80\x8b", "\xe3\x85\xa4\n\xe2\x80\xae" })
    {
        CHECK (SharingServer::toNoteText (juce::String::fromUTF8 (empty)).isEmpty());
        CHECK (SharingServer::toNoteName (juce::String::fromUTF8 (empty)).isEmpty());
    }
}

TEST_CASE ("What comes to one who listens is a link that has changed so often, or one that nothing is told of")
{
    using Heard = SharingServer::Heard;
    CHECK (SharingServer::readHeard ("data: {\"id\":\"a-1\",\"changes\":17}\n") == Heard { "a-1", 17 });
    CHECK (SharingServer::readHeard ("data:{\"changes\":0,\"id\":\"a-1\"}\r\n") == Heard { "a-1", 0 });

    for (const auto* untold :
         { "data: {\"id\":\"a-1\"}\n", "data: {\"id\":\"a-1\",\"changes\":null}\n", "data: {\"id\":\"a-1\",\"changes\":-1}\n" })
        CHECK (SharingServer::readHeard (untold) == Heard { "a-1", std::nullopt });

    for (const auto* nothing :
         { "", "\n", "retry: 2000\n", ": hello\n", "data:\n", "data: 17\n", "data: {}\n", "data: {\"id\":7}\n",
           "data: {\"id\":\"../a\",\"changes\":1}\n", "id: {\"id\":\"a-1\",\"changes\":1}\n", "data: {\"id\":\"a-1\"" })
    {
        CAPTURE (std::string (nothing));
        CHECK_FALSE (SharingServer::readHeard (nothing).has_value());
    }

    // The same number begins what the server calls the notes, whoever it called them so for, and whatever carried that.
    CHECK (SharingServer::countChanges ("\"17-abcdefgh\"") == 17);
    CHECK (SharingServer::countChanges ("\"0\"") == 0);
    CHECK (SharingServer::countChanges ("W/\"3-x\"") == 3);

    for (const auto* other : { "", "17", "\"\"", "\"abc-17\"", "\"1234567890123456\"" })
        CHECK_FALSE (SharingServer::countChanges (other).has_value());
}

TEST_CASE ("The key to the songs shared is made once, kept in a file of its own, and never replaced")
{
    Setup setup;
    REQUIRE (setup.send (makeSong()).result->wasOk());
    const auto key = setup.keyFile.loadFileAsString();
    REQUIRE (key.length() == 43);

#if ! JUCE_WINDOWS
    // On Windows the folder is the user's alone.
    CHECK (setup.keyFile.getFileIdentifier() != 0);
    CHECK (std::filesystem::status (setup.keyFile.getFullPathName().toStdString()).permissions()
           == (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif

    // The next start has it, and lists the songs with it.
    setup.sharing = nullptr;
    setup.sharing = setup.makeService();
    CHECK (setup.list().links.size() == 1);
    CHECK (setup.server.server.getRequests().back().getHeader ("Authorization") == "Bearer " + key);

    // One that can't be read is said, and stays: with another the songs could never be taken down.
    setup.sharing = nullptr;
    REQUIRE (setup.keyFile.replaceWithText ("half a k"));
    setup.sharing = setup.makeService();
    setup.sharing->askForLinks();
    CHECK_FALSE (setup.sharing->isAsking());
    CHECK (setup.sharing->getLinksProblem().contains (setup.keyFile.getFullPathName()));
    CHECK (setup.sharing->getProblem (true) == setup.sharing->getLinksProblem()); // so that no song is made for nothing
    CHECK (setup.sharing->getProblem (false) == setup.sharing->getLinksProblem());
    CHECK (setup.send (makeSong()).result->getErrorMessage().contains (setup.keyFile.getFullPathName()));
    CHECK (setup.keyFile.loadFileAsString() == "half a k");
    CHECK (setup.server.getRequests ("POST").size() == 1);

    // Put right, it is read as the songs are asked for next.
    REQUIRE (setup.keyFile.replaceWithText (key));
    CHECK (setup.list().links.size() == 1);
    CHECK (setup.sharing->getProblem (true).isEmpty());

    // Nor is a song sent with one that couldn't be kept.
    setup.sharing = nullptr;
    REQUIRE (setup.keyFile.deleteFile());
    REQUIRE (setup.keyFile.getParentDirectory().deleteRecursively());
    REQUIRE (setup.keyFile.getParentDirectory().replaceWithText ("a file in the folder's place"));
    setup.sharing = setup.makeService();
    CHECK (setup.send (makeSong()).result->getErrorMessage().contains (setup.keyFile.getFullPathName()));
    CHECK (setup.server.getRequests ("POST").size() == 1);
}

TEST_CASE (
    "As many songs shared as there can be is a reason why no other can, until one is taken down; one that is there still takes a mix")
{
    Setup setup;
    REQUIRE (setup.send (makeSong()).result->wasOk());

    for (int i = 0; i < 24; ++i)
        setup.server.add ("song-" + juce::String (i), "Song", i, 0);

    CHECK (setup.sharing->getProblem (true).isEmpty());
    CHECK (setup.list().links.size() == 25);
    CHECK (setup.sharing->getProblem (true)
           == "You already share as many songs as you can at a time. Stop sharing one, or wait until one ends.");
    CHECK (setup.sharing->getProblem (false).isEmpty());
    CHECK (setup.sharing->getLinksProblem().isEmpty()); // the list is still asked for
    REQUIRE (setup.send (makeSong ("Second mix"), "link-1").result->wasOk());
    CHECK (setup.sharing->getLinks()->links.size() == 25);
    setup.sharing->stopSharing ("song-3");
    setup.waitForList();
    CHECK (setup.sharing->getProblem (true).isEmpty());
}

TEST_CASE ("Without a web nothing is shared, and that is said; without a server nothing speaks of it")
{
    Setup setup;
    CHECK (setup.sharing->hasServer());
    CHECK (setup.sharing->getProblem (true).isEmpty());
    phazite::Download::setActingWithoutWeb (true);
    CHECK (setup.sharing->getProblem (true).contains ("libcurl"));
    CHECK (setup.sharing->getProblem (false).contains ("libcurl"));
    setup.sharing->askForLinks();
    CHECK_FALSE (setup.sharing->isAsking());
    CHECK (setup.sharing->getLinksProblem() == setup.sharing->getProblem (true));
    phazite::Download::setActingWithoutWeb (false);

    CHECK_FALSE (Sharing ({ .server = {} }).hasServer());
}

TEST_CASE ("Sounds that an earlier Phazite left as it was sending them go")
{
    Setup setup;
    const auto first = setup.makeSound(), second = setup.makeSound();
    CHECK (first != second);
    REQUIRE (first.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (2.0)));
    const auto next = setup.sharing->makeSoundFile();
    CHECK_FALSE (first.exists());
    CHECK (second.exists()); // another Phazite may be sending it now
    CHECK (next != second);
    CHECK_FALSE (next.exists());
    CHECK (next.hasFileExtension ("mp4"));

    // And as Phazite starts, whatever they are called: what is played of a song with many stems, until it is coded, is gigabytes.
    const auto played = second.getSiblingFile ("Song_temp7a.wav"), now = second.getSiblingFile ("Song_temp7b.wav");
    REQUIRE (second.copyFileTo (played));
    REQUIRE (second.copyFileTo (now));
    REQUIRE (played.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (2.0)));
    setup.sharing = setup.makeService();
    CHECK_FALSE (played.exists());
    CHECK (now.exists());
}

TEST_CASE ("The sound of a song to share is made where nobody else on the computer can hear it")
{
    // Not in the system's temporary folder, which on Linux is everyone's.
    CHECK_FALSE (Sharing::getDefaultSoundsFolder().isAChildOf (phazite::getTemporaryFolder()));

    const Setup setup;
    const auto folder = setup.sharing->makeSoundFile().getParentDirectory();
    CHECK (folder.isDirectory());

#if ! JUCE_WINDOWS
    const auto getPermissions = [&folder] { return std::filesystem::status (folder.getFullPathName().toStdString()).permissions(); };
    CHECK (getPermissions() == std::filesystem::perms::owner_all);

    // One that was there, too.
    std::filesystem::permissions (folder.getFullPathName().toStdString(), std::filesystem::perms::all);
    CHECK (setup.sharing->makeSoundFile().getParentDirectory() == folder);
    CHECK (getPermissions() == std::filesystem::perms::owner_all);
#endif
}
