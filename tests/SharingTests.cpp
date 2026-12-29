// SPDX-License-Identifier: AGPL-3.0-or-later
// The songs shared by links (src/services/Sharing.h, SharingServer.h), against a stand-in for the sharing server at a port of
// this computer: what goes to it, how its answers and refusals are read, what happens to a song whose sound doesn't get there
// or is cancelled, the list, and the key. The server itself has its tests where its code is (the website's repository); what a
// link says of a song is in SharedSongTests.cpp.
#include "SharingStandIn.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/RealPath.h"
#include "model/engine/AppInfo.h"
#include "services/Download.h"
#include "services/Sharing.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using phazite::CommandValue;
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

    std::unique_ptr<Sharing> makeService (int waitBetween = 1, int waitAtEnd = phazite::test::hangTimeout) const
    {
        return std::make_unique<Sharing> (Sharing::Options { .server = server.getAddress(),
                                                             .keyFile = keyFile,
                                                             .soundsFolder = temp.folder.getChildFile ("Sounds"),
                                                             .waitBetween = waitBetween,
                                                             .waitAtEnd = waitAtEnd });
    }

    // A song's sound, as an export leaves it.
    juce::File makeSound (size_t bytes = 200'000) const
    {
        const auto file = sharing->makeSoundFile();
        REQUIRE (file.create().wasOk());
        REQUIRE (file.replaceWithText (juce::String::repeatedString ("s", (int) bytes)));
        return file;
    }

    struct Told
    {
        std::optional<juce::Result> result {};
        SharedLink link {};
    };

    // Sends it and waits for what comes of it, and for the list that is asked for then.
    Told send (const SharedSong& song)
    {
        Told told;
        const auto sound = makeSound();
        const auto sending = sharing->send (song, sound,
                                            [&told] (const juce::Result& result, const SharedLink& link)
                                            {
                                                told.result = result;
                                                told.link = link;
                                            });
        REQUIRE (dispatchMessagesUntil ([&told] { return told.result.has_value(); }));
        waitForList();
        CHECK (dispatchMessagesUntil ([&sound] { return ! sound.exists(); })); // which goes just after that is told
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

SharedSong makeSong()
{
    SharedSong song;
    song.title = juce::String::fromUTF8 ("K\xc3\xbc"
                                         "che \"3 am\"");
    song.version = "First mix";
    song.bars = { 0.0, 1.9355, 3.871 };
    song.seconds = 4.25;
    song.waveform = { 0, 16, 32, 255 };

    for (const auto& colour : phazite::getTrackColours())
        song.sections.push_back ({ colour.word, (int) song.sections.size() + 1, colour.key });

    return song;
}

juce::String getText (const CommandValue& record, const char* name)
{
    const auto* found = record.find (name);
    return found != nullptr ? found->asText().value_or ("(no text)") : "(none)";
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
    CHECK (told.link.title == makeSong().title);
    CHECK (told.link.isReady);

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

TEST_CASE ("How much of a song has gone is told as it goes, and a cancel ends it wherever it is")
{
    Setup setup;
    const auto sound = setup.makeSound (1'000'000);
    SharedLink made;

    {
        std::vector<double> told;
        SharingServer server (setup.server.getAddress(), "key");
        REQUIRE (server.share (makeSong(), sound, [&told] (double done) { told.push_back (done); }, made).wasOk());
        REQUIRE (told.size() > 1);
        CHECK (std::is_sorted (told.begin(), told.end()));
        CHECK (told.front() > 0.0);
        CHECK (told.back() == 1.0);
    }

    // As it goes, on the thread that sends; nothing is asked after.
    SharingServer server (setup.server.getAddress(), "key");
    const auto numAsked = setup.server.server.countRequests();
    const auto result = server.share (makeSong(), sound, [&server] (double) { server.cancel(); }, made);
    CHECK (result.failed());
    CHECK (made.id == "link-2"); // which was made, for whoever asked to take it down
    CHECK_FALSE (made.isReady);
    CHECK (server.isCancelled());
    CHECK (server.stopSharing (made.id).failed());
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
    CHECK (SharingServer (other.getAddress(), "key").share (makeSong(), sound, {}, made).getErrorMessage().contains ("newer Phazite"));
    CHECK (made.id.isEmpty());

    // One that says to go elsewhere, where neither the song nor its key goes.
    for (const auto status : { 302, 307 })
    {
        const ChatServer elsewhere ([] (const ChatServer::Request&) { return ChatServer::Answer(); });
        const ChatServer leading (
            [&elsewhere, status] (const ChatServer::Request& request)
            { return ChatServer::Answer { .status = status, .headers = "Location: " + elsewhere.getAddress() + request.path + "\r\n" }; });
        CAPTURE (status);
        CHECK (SharingServer (leading.getAddress(), "key").share (makeSong(), sound, {}, made).failed());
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
                                                            { "upload", makeRecordOf ({ { "url", another.getAddress() + "/a" } }) } })) } };
        });
    ownAddress = sendingOff.getAddress();
    CHECK (SharingServer (ownAddress, "key").share (makeSong(), sound, {}, made).getErrorMessage().contains ("newer Phazite"));
    CHECK (another.countRequests() == 0);
    CHECK (made.id == "a");

    juce::String gone;

    {
        const ChatServer closed ([] (const ChatServer::Request&) { return ChatServer::Answer(); });
        gone = closed.getAddress();
    }

    CHECK (SharingServer (gone, "key").share (makeSong(), sound, {}, made).getErrorMessage().contains ("couldn't connect to 127.0.0.1"));
    CHECK (SharingServer (gone, "key").share (makeSong(), setup.temp.folder.getChildFile ("None.mp4"), {}, made).failed());
}

TEST_CASE ("A sound that got no good answer is sent again, unless the server has it")
{
    Setup setup;

    // It is there, only the answer was lost.
    setup.server.refusals = { { .method = "PUT", .error = "try_again", .takesSoundFirst = true } };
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

TEST_CASE ("A song cancelled as it is sent is taken down again, and nobody hears of it")
{
    Setup setup;
    setup.server.refusals = { { .method = "PUT", .status = 500, .times = 100 } };
    setup.sharing = setup.makeService (phazite::test::hangTimeout); // before the sound is sent again: cancelled as it waits
    auto isTold = false;
    const auto sound = setup.makeSound();
    auto sending = setup.sharing->send (makeSong(), sound, [&isTold] (const juce::Result&, const SharedLink&) { isTold = true; });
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
    sending = setup.sharing->send (makeSong(), setup.makeSound(), {});
    const auto waiting = setup.makeSound();
    const auto another = setup.sharing->send (makeSong(), waiting, {});
    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getRequests ("PUT").size() == 2; }));
    setup.sharing = nullptr;
    CHECK (setup.server.getSharedIDs().isEmpty());
    CHECK (setup.server.getRequests ("POST").size() == 2);
    CHECK_FALSE (waiting.exists());
}

TEST_CASE ("A song cancelled just as the server had all of it is taken down again too")
{
    Setup setup;
    const auto sound = setup.makeSound();
    auto told = false;
    auto sending = setup.sharing->send (makeSong(), sound, [&told] (const juce::Result&, const SharedLink&) { told = true; });

    // Its work done, which the sound's file goes after, and no message delivered yet that says so.
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

    while (sound.exists() && juce::Time::getMillisecondCounter() < deadline)
        juce::Thread::sleep (1);

    REQUIRE_FALSE (sound.exists());
    REQUIRE (setup.server.getSharedIDs().size() == 1);
    sending = nullptr;
    REQUIRE (dispatchMessagesUntil ([&setup] { return setup.server.getSharedIDs().isEmpty(); }));
    setup.waitForList();
    CHECK (setup.sharing->getLinks()->links.empty());
    CHECK_FALSE (told);
}

TEST_CASE ("A song cancelled that couldn't be taken down is, before the songs shared are listed next")
{
    Setup setup;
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
    REQUIRE (setup.send (makeSong()).result->wasOk());
    setup.server.refusals = { { .method = "DELETE", .error = "try_again" } };
    setup.sharing->takeBack ("link-2");
    CHECK (setup.sharing->getLinks()->links.empty()); // as far as its user can see; the server says more
    setup.waitForList();
    CHECK (setup.sharing->getLinks()->links.size() == 1);
    CHECK (setup.sharing->getLinksProblem().isEmpty());
    CHECK (setup.list().links.empty());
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
    REQUIRE (listed.links.size() == 3);
    const auto older = std::find_if (listed.links.begin(), listed.links.end(), [] (const auto& link) { return link.id == "older"; });
    REQUIRE (older != listed.links.end());
    CHECK (older->title == "House Groove");
    CHECK (older->version == "Mix");
    CHECK (older->notes == 12);
    CHECK (older->made == juce::Time (firstDay + 3 * (month / 30)));
    CHECK (older->ends == juce::Time (firstDay + 33 * (month / 30)));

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
    setup.server.listAnswer = ChatServer::Answer { .pieces = { R"({"most":25,)" }, .holds = true, .rest = { R"("links":[]})" } };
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
    const auto read = [&address] (const std::string& id, const std::string& page, const std::string& rest = "\"ends\":1801092000000")
    { return SharingServer::readLink ("{\"id\":\"" + id + "\",\"page\":\"" + page + "\"," + rest + "}", address); };

    const auto link = read ("aB3-_x", "https://share.example.com/s/aB3-_x");
    REQUIRE (link.has_value());
    CHECK (link->ends == juce::Time (1'801'092'000'000));
    CHECK (link->isReady);
    CHECK_FALSE (link->notes.has_value());
    CHECK (read ("a", "https://share.example.com/s/a", R"("ends":1,"isReady":false,"notes":3,"title":" A\u0007\nB ")")->title == "A B");

    // A moment that can't be shown as a day everywhere is the nearest that can: Windows has none after the year 3000.
    CHECK (read ("a", "https://share.example.com/s/a", R"("ends":9000000000000000000)")->ends == juce::Time (32'503'679'999'000));
    CHECK (read ("a", "https://share.example.com/s/a", R"("ends":-5,"made":-5)")->ends == juce::Time (0));

    // Its page opens in the browser, and its ID goes into addresses.
    CHECK_FALSE (read ("a", "https://elsewhere.example.com/s/a").has_value());
    CHECK_FALSE (read ("a", "https://share.example.com.elsewhere.com/s/a").has_value());
    CHECK_FALSE (read ("a", "http://share.example.com/s/a").has_value());
    CHECK_FALSE (read ("a", "file:///C:/Windows/System32/calc.exe").has_value());
    CHECK_FALSE (read ("a", R"(https://share.example.com/s/a\" & calc)").has_value());
    CHECK_FALSE (read ("../notes", "https://share.example.com/s/a").has_value());
    CHECK_FALSE (read ("", "https://share.example.com/s/a").has_value());
    CHECK_FALSE (read (std::string (101, 'a'), "https://share.example.com/s/a").has_value());
    CHECK_FALSE (read ("a", "https://share.example.com/s/a", R"("ends":"soon")").has_value());
    CHECK_FALSE (SharingServer::readLink ("[]", address).has_value());
    CHECK_FALSE (SharingServer::readLink ("", address).has_value());

    const std::string good = R"({"id":"a","page":"https://share.example.com/s/a","ends":1})";
    CHECK (SharingServer::readLinks (R"({"most":25,"links":[)" + good + "]}", address)->links.size() == 1);
    CHECK (SharingServer::readLinks (R"({"most":25,"links":[]})", address)->most == 25);
    CHECK_FALSE (SharingServer::readLinks (R"({"most":25,"links":[)" + good + ",{}]}", address).has_value());
    CHECK_FALSE (SharingServer::readLinks (R"({"links":[]})", address).has_value());
    CHECK_FALSE (SharingServer::readLinks (R"({"most":25,"links":{}})", address).has_value());

    for (const auto* right :
         { "https://share.example.com", "https://phazite-share.name.workers.dev", "http://localhost:8787", "http://127.0.0.1:80" })
        CHECK (SharingServer::isAddress (right));

    for (const auto* wrong : { "", "https://", "http://share.example.com", "http://localhost.example.com", "https://share.example.com/",
                               "ftp://localhost", "https://name:word@example.com", "share.example.com" })
        CHECK_FALSE (SharingServer::isAddress (wrong));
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
    CHECK (setup.sharing->getProblem() == setup.sharing->getLinksProblem()); // so that no song is made for nothing
    CHECK (setup.send (makeSong()).result->getErrorMessage().contains (setup.keyFile.getFullPathName()));
    CHECK (setup.keyFile.loadFileAsString() == "half a k");
    CHECK (setup.server.getRequests ("POST").size() == 1);

    // Put right, it is read as the songs are asked for next.
    REQUIRE (setup.keyFile.replaceWithText (key));
    CHECK (setup.list().links.size() == 1);
    CHECK (setup.sharing->getProblem().isEmpty());

    // Nor is a song sent with one that couldn't be kept.
    setup.sharing = nullptr;
    REQUIRE (setup.keyFile.deleteFile());
    REQUIRE (setup.keyFile.getParentDirectory().deleteRecursively());
    REQUIRE (setup.keyFile.getParentDirectory().replaceWithText ("a file in the folder's place"));
    setup.sharing = setup.makeService();
    CHECK (setup.send (makeSong()).result->getErrorMessage().contains (setup.keyFile.getFullPathName()));
    CHECK (setup.server.getRequests ("POST").size() == 1);
}

TEST_CASE ("As many songs shared as there can be is a reason why no more can, until one is taken down; the list is still asked for")
{
    Setup setup;
    REQUIRE (setup.send (makeSong()).result->wasOk());

    for (int i = 0; i < 24; ++i)
        setup.server.add ("song-" + juce::String (i), "Song", i, 0);

    CHECK (setup.sharing->getProblem().isEmpty());
    CHECK (setup.list().links.size() == 25);
    CHECK (setup.sharing->getProblem()
           == "You already share as many songs as you can at a time. Stop sharing one, or wait until one ends.");
    CHECK (setup.sharing->getLinksProblem().isEmpty());
    CHECK (setup.list().links.size() == 25);
    setup.sharing->stopSharing ("song-3");
    setup.waitForList();
    CHECK (setup.sharing->getProblem().isEmpty());
}

TEST_CASE ("Without a web nothing is shared, and that is said; without a server nothing speaks of it")
{
    Setup setup;
    CHECK (setup.sharing->hasServer());
    CHECK (setup.sharing->getProblem().isEmpty());
    phazite::Download::setActingWithoutWeb (true);
    CHECK (setup.sharing->getProblem().contains ("libcurl"));
    setup.sharing->askForLinks();
    CHECK_FALSE (setup.sharing->isAsking());
    CHECK (setup.sharing->getLinksProblem() == setup.sharing->getProblem());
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
