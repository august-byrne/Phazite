// SPDX-License-Identifier: AGPL-3.0-or-later
// How Phazite is used (src/services/UsageNumbers.h), against a stand-in for the server that takes it: nothing is counted, kept or
// sent before the user agreed; and then what is sent, word for word, when, and what becomes of a day that can't be. What is
// counted is in UsageWatchTests.cpp; the windows that ask and that show it are in MainWindowTests.cpp.
#include "ChatServer.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/WholeFile.h"
#include "services/UsageNumbers.h"

#include <atomic>
#include <functional>
#include <limits>
#include <memory>
#include <string>

#if ! JUCE_WINDOWS
    #include <sys/stat.h>
#endif

using phazite::Settings;
using phazite::UsageNumbers;
using phazite::test::ChatServer;
using phazite::test::dispatchMessagesUntil;
using Part = phazite::UsageNumbers::Part;

namespace
{
// A computer on which Phazite runs one time after another, from the 30th of December on.
struct Computer
{
    phazite::test::TemporaryFolder temp;
    Settings settings;
    juce::Time now { 2026, 11, 30, 10, 0 }; // the month from 0
    std::atomic<int> status { 204 };        // the server's answer
    std::atomic<bool> holds { false };      // it waits for goOn
    juce::WaitableEvent goOn;
    ChatServer server { [this] (const ChatServer::Request&) { return answer(); } };
    std::unique_ptr<UsageNumbers> numbers;

    ~Computer() { goOn.signal(); }

    ChatServer::Answer answer()
    {
        if (holds)
            goOn.wait (phazite::test::hangTimeout);

        const auto isRefused = status == 400;
        const std::string word = isRefused ? "bad_request" : status == 404 ? "not_found" : "try_again";
        return status == 204 ? ChatServer::Answer { .status = 204 }
                             : ChatServer::Answer { .status = status, .pieces = { R"({"error":")" + word + R"(","message":"No."})" } };
    }

    juce::File getFolder() const { return temp.folder.getChildFile ("Usage Numbers"); }

    // One run of Phazite, after the one before it ended.
    UsageNumbers& start (juce::uint32 tryAgainAfter = std::numeric_limits<juce::uint32>::max())
    {
        numbers = nullptr;
        numbers = std::make_unique<UsageNumbers> (settings, UsageNumbers::Options { .server = server.getAddress(),
                                                                                    .folder = getFolder(),
                                                                                    .version = "0.2.0",
                                                                                    .system = "Linux",
                                                                                    .getTime = [this] { return now; },
                                                                                    .tryAgainAfter = tryAgainAfter });
        return *numbers;
    }

    UsageNumbers& startAgreed (juce::uint32 tryAgainAfter = std::numeric_limits<juce::uint32>::max())
    {
        settings.set (Settings::sendUsageNumbers, true);
        return start (tryAgainAfter);
    }

    // What it does once a minute, to its end.
    void look()
    {
        numbers->lookNow();
        REQUIRE (dispatchMessagesUntil ([this] { return ! numbers->isSending(); }));
    }

    void waitDays (int days) { now += juce::RelativeTime::days (days); }

    // The days it was sent, by their dates; and those that are kept.
    juce::StringArray getSent() const
    {
        juce::StringArray dates;

        for (const auto& request : server.getRequests())
            if (const auto body = request.readBody(); const auto* day = body.find ("day"))
                dates.add (day->asText().value_or (juce::String()));

        return dates;
    }

    juce::StringArray getKept() const
    {
        juce::StringArray dates;

        for (const auto& file : getFolder().findChildFiles (juce::File::findFiles, false, "20*.json"))
            dates.add (file.getFileNameWithoutExtension());

        dates.sort (false);
        return dates;
    }

    // Phazite closes: the names of all files that stay.
    juce::String close()
    {
        numbers = nullptr;
        juce::StringArray names;

        for (const auto& file : getFolder().findChildFiles (juce::File::findFiles, false))
            names.add (file.getFileName());

        names.sort (false);
        return names.joinIntoString (" ");
    }

    juce::String getBody (size_t request) const { return phazite::toString (server.getRequests().at (request).body); }

    void waitUntilKept (const juce::StringArray& dates)
    {
        CAPTURE (dates.joinIntoString (" "));
        REQUIRE (dispatchMessagesUntil ([&] { return getKept() == dates; }));
    }
};

void use (UsageNumbers& numbers)
{
    numbers.countCommand ("edit.undo");
    numbers.countTime (Part::mixer, 60.0);
}

// How often what shows the numbers was told that they changed.
class Told final : private juce::ChangeListener
{
public:
    explicit Told (UsageNumbers& n)
        : numbers (n)
    {
        numbers.addChangeListener (this);
    }

    ~Told() override { numbers.removeChangeListener (this); }

    int count()
    {
        phazite::test::dispatchPendingMessages();
        return times;
    }

private:
    UsageNumbers& numbers;
    int times = 0;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++times; }
};
} // namespace

TEST_CASE ("Nothing is counted, kept or sent before the user agreed to it")
{
    Computer computer;
    auto& numbers = computer.start();
    CHECK (numbers.canAsk());
    CHECK_FALSE (numbers.wasAsked());

    SUBCASE ("Not asked yet")
    {
    }

    SUBCASE ("Asked, and not answered")
    {
        numbers.setAsked();
        CHECK (numbers.wasAsked());
        CHECK_FALSE (numbers.wasAnswered());
    }

    SUBCASE ("They said no")
    {
        numbers.answer (false);
        numbers.setAsked(); // seen again
        CHECK (numbers.wasAsked());
        CHECK (numbers.wasAnswered());
    }

    CHECK_FALSE (numbers.isOn());

    for (int day = 0; day < 3; ++day)
    {
        use (numbers);
        numbers.countCrash (computer.now);
        computer.look();
        computer.waitDays (1);
    }

    CHECK (numbers.getLastSent().isEmpty());
    computer.numbers = nullptr;
    CHECK_FALSE (computer.getFolder().exists());
    CHECK (computer.server.countRequests() == 0);
}

TEST_CASE ("Without a server there is nothing to ask, and nothing is counted")
{
    Computer computer;
    UsageNumbers numbers (computer.settings, { .folder = computer.getFolder(), .getTime = [&] { return computer.now; } });
    CHECK_FALSE (numbers.canAsk());
    computer.settings.set (Settings::sendUsageNumbers, true); // by a Phazite that had one
    CHECK_FALSE (numbers.isOn());
    use (numbers);
    numbers.lookNow();
    CHECK_FALSE (numbers.isSending());
    CHECK_FALSE (computer.getFolder().exists());
}

TEST_CASE ("A day is sent once it is over, as the text the user can read, with nothing that says whose it is")
{
    Computer computer;
    auto& numbers = computer.start();
    numbers.answer (true);
    CHECK (numbers.isOn());

    for (int i = 0; i < 3; ++i)
        numbers.countCommand ("transport.play");

    numbers.countCommand ("edit.undo");
    numbers.countTime (Part::playlist, 29.0); // no minute yet
    numbers.countTime (Part::mixer, 50.0);
    numbers.countTime (Part::mixer, 58.0);
    numbers.countTime (Part::pluginWindows, 3600.0);

    const auto* const text = R"({
  "day": "2026-12-30",
  "version": "0.2.0",
  "system": "Linux",
  "crashed": false,
  "minutes": {
    "mixer": 2,
    "pluginWindows": 60
  },
  "commands": {
    "edit.undo": 1,
    "transport.play": 3
  }
}
)";
    CHECK (numbers.getToday() == text);
    computer.look();
    CHECK (computer.server.countRequests() == 0);
    CHECK (numbers.getLastSent().isEmpty());

    computer.waitDays (1);
    computer.look();
    const auto requests = computer.server.getRequests();
    REQUIRE (requests.size() == 1);
    CHECK (requests[0].method == "POST");
    CHECK (requests[0].path == "/api/v1/usage");
    CHECK (requests[0].body == text);
    CHECK (numbers.getLastSent() == text);

    for (const auto* name : { "Authorization", "Cookie", "From", "Referer" })
        CHECK (requests[0].getHeader (name).isEmpty());

    // It goes once, and is no longer here; the next day has nothing of it.
    computer.waitUntilKept ({});
    computer.look();
    CHECK (computer.server.countRequests() == 1);
    CHECK_FALSE (numbers.getToday().contains ("transport.play"));
    CHECK (numbers.getToday().contains ("2026-12-31"));
    CHECK (numbers.getTotalsAddress() == computer.server.getAddress() + "/usage");
}

TEST_CASE ("A day's numbers outlast Phazite, and those of several days go one after another")
{
    Computer computer;
    auto* numbers = &computer.startAgreed();

    for (int day = 0; day < 3; ++day)
    {
        use (*numbers);
        numbers = &computer.start(); // later that day
        use (*numbers);
        CHECK (numbers->getToday().contains ("\"mixer\": 2"));
        CHECK (numbers->getToday().contains ("\"edit.undo\": 2"));
        computer.waitDays (1);
        numbers = &computer.start();
    }

    CHECK (computer.getKept() == juce::StringArray { "2026-12-30", "2026-12-31", "2027-01-01" });
    use (*numbers);
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30", "2026-12-31", "2027-01-01" });
    CHECK (numbers->getLastSent().contains ("2027-01-01"));
    computer.waitUntilKept ({ "2027-01-02" }); // today
}

TEST_CASE ("Phazite starts with the numbers off: what is still there of them goes, but for what was sent last")
{
    Computer computer;
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.waitDays (1);
    computer.look();
    use (numbers);
    CHECK (computer.close() == "2026-12-31.json Sent.json");

    // The settings were lost, or Phazite ended before it deleted what goes with a no, maybe in the middle of a write.
    computer.settings.set (Settings::sendUsageNumbers, false);

    for (const auto* name : { "2026-12-31_temp1a2b3c4d.json", "Going.json" })
        REQUIRE (computer.getFolder().getChildFile (name).replaceWithText ("{\"day\":"));

    CHECK (computer.start().getLastSent().contains ("2026-12-30"));
    CHECK (computer.close() == "Sent.json");

    // So nothing of it goes once they are on again.
    computer.startAgreed();
    computer.waitDays (1);
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30" });
}

TEST_CASE ("The day changes while Phazite is open: what comes then is another day's")
{
    Computer computer;
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.waitDays (1);
    const char* counted = nullptr; // before it looks at the time by itself

    SUBCASE ("Time")
    {
        numbers.countTime (Part::browser, 60.0);
        counted = "\"browser\": 1";
    }

    SUBCASE ("A command")
    {
        numbers.countCommand ("edit.redo");
        counted = "\"edit.redo\": 1";
    }

    SUBCASE ("A crash")
    {
        numbers.countCrash (computer.now);
        counted = "\"crashed\": true";
    }

    CHECK (numbers.getToday().contains (counted));
    CHECK_FALSE (numbers.getToday().contains ("mixer"));
    computer.look();
    REQUIRE (computer.server.countRequests() == 1);
    CHECK (computer.getBody (0).contains ("mixer"));
    CHECK_FALSE (computer.getBody (0).contains (counted));
}

TEST_CASE ("Whatever was counted last, it is kept as Phazite closes")
{
    const std::function<void (Computer&)> counts[] { [] (Computer& c) { c.numbers->countCommand ("edit.undo"); },
                                                     [] (Computer& c) { c.numbers->countTime (Part::mixer, 60.0); },
                                                     [] (Computer& c) { c.numbers->countCrash (c.now); } };

    for (const auto& count : counts)
    {
        Computer computer;
        const auto nothing = computer.startAgreed().getToday();
        count (computer);
        const auto today = computer.numbers->getToday();
        CHECK (today != nothing);
        CHECK (computer.start().getToday() == today);
    }
}

TEST_CASE ("A day that can't be sent waits for a week, and is tried again now and then")
{
    for (const auto status : { 503, 404 }) // the server has trouble, or it is one from before it took numbers
        for (const auto daysUntilItWorks : { 6, 7 })
        {
            CAPTURE (status);
            CAPTURE (daysUntilItWorks);
            Computer computer;
            computer.status = status;
            auto* numbers = &computer.startAgreed();
            use (*numbers);
            computer.waitDays (1);
            computer.look();
            CHECK (computer.server.countRequests() == 1);
            CHECK (numbers->getLastSent().isEmpty());
            computer.look(); // too soon
            CHECK (computer.server.countRequests() == 1);

            // Later, or in a later run.
            numbers = &computer.start (0);
            computer.look();
            computer.look();
            CHECK (computer.server.countRequests() == 3);
            CHECK (computer.getKept() == juce::StringArray { "2026-12-30" });

            computer.waitDays (daysUntilItWorks);
            computer.status = 204;
            computer.look();
            const auto isInTime = daysUntilItWorks == 6;
            CHECK (computer.server.countRequests() == (isInTime ? 4 : 3));
            CHECK (numbers->getLastSent().contains ("2026-12-30") == isInTime);
            computer.waitUntilKept ({});
        }
}

TEST_CASE ("A server that can't take a day isn't asked to take the next")
{
    Computer computer;
    computer.status = 503;
    auto& numbers = computer.startAgreed();

    for (int day = 0; day < 3; ++day)
    {
        use (numbers);
        computer.waitDays (1);
    }

    computer.look();
    CHECK (computer.server.countRequests() == 1);
    CHECK (computer.close() == "2026-12-30.json 2026-12-31.json 2027-01-01.json");
}

TEST_CASE ("A day goes once, also where its file couldn't be deleted")
{
    Computer computer;
    use (computer.startAgreed());
    CHECK (computer.close() == "2026-12-30.json");
    const auto file = computer.getFolder().getChildFile ("2026-12-30.json");
    const auto kept = file.loadFileAsString();
    computer.waitDays (1);
    computer.start();
    computer.look();
    CHECK (computer.close() == "Sent.json");

    // As if another program had held it.
    REQUIRE (file.replaceWithText (kept));
    computer.start();
    computer.look();
    CHECK (computer.close() == "Sent.json");
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30" });

    // A clock that was years ahead then doesn't keep the days from going.
    REQUIRE (computer.getFolder().getChildFile ("Sent.json").replaceWithText (R"({ "day": "2031-01-01" })"));
    use (computer.start());
    computer.waitDays (1);
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30", "2026-12-31" });
}

TEST_CASE ("The clock is put back over midnight, as on a flight: no day goes twice, nor loses what was counted of it")
{
    Computer computer;
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.waitDays (1);
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30" });
    use (numbers);
    computer.look();
    computer.waitUntilKept ({ "2026-12-31" });

    // The day that went comes again, and doesn't go again.
    computer.waitDays (-1);
    use (numbers);
    CHECK (numbers.getToday().contains ("2026-12-30"));
    computer.look();
    computer.waitUntilKept ({ "2026-12-30", "2026-12-31" });

    // The one after it goes on where it was.
    computer.waitDays (1);
    use (numbers);
    CHECK (numbers.getToday().contains ("\"edit.undo\": 2"));
    computer.look();
    computer.waitUntilKept ({ "2026-12-31" });
    computer.waitDays (1);
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30", "2026-12-31" });
    CHECK (computer.getBody (1).contains ("\"edit.undo\": 2"));
}

TEST_CASE ("The clock is put back by some days: none goes twice, and those after them go again")
{
    // The server takes none from further back.
    for (const auto daysBack : { 1, 2, 3, 4, 5, 8, 10, 13 })
    {
        CAPTURE (daysBack);
        Computer computer;
        auto& numbers = computer.startAgreed();

        const auto useFor = [&] (int days)
        {
            for (int day = 0; day < days; ++day)
            {
                use (numbers);
                computer.waitDays (1);
                computer.look();
            }
        };

        useFor (3);
        computer.waitDays (-daysBack);
        useFor (daysBack + 2);
        CHECK (computer.getSent() == juce::StringArray { "2026-12-30", "2026-12-31", "2027-01-01", "2027-01-02", "2027-01-03" });
    }
}

TEST_CASE ("A day that ends while the server keeps the one before it waiting goes next")
{
    Computer computer;
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.waitDays (1);
    use (numbers);
    computer.holds = true;
    numbers.lookNow();
    REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 1; }));
    computer.waitDays (1);
    numbers.lookNow();
    computer.holds = false;
    computer.goOn.signal();
    REQUIRE (dispatchMessagesUntil ([&] { return ! numbers.isSending(); }));
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30", "2026-12-31" });
}

TEST_CASE ("Nothing is sent that couldn't be shown afterwards")
{
    Computer computer;
    auto& numbers = computer.startAgreed (0);
    use (numbers);
    computer.waitDays (1);

    {
        const phazite::WholeFileHook full { [] (const juce::File& file) { return file.getFileName().startsWith ("20"); } };
        computer.look();
        CHECK (computer.server.countRequests() == 0);
        CHECK (numbers.getLastSent().isEmpty());
    }

    // Once there is room again.
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30" });
    CHECK (numbers.getLastSent() == computer.getBody (0));
    CHECK (computer.close() == "Sent.json");
}

TEST_CASE ("What was sent last shows, also where another program held the text before it for a moment")
{
    Computer computer;
    use (computer.startAgreed());
    computer.close();
    computer.waitDays (1);

    // As one that holds it: nothing takes the place of a folder with a file in it, which goes once Phazite has tried.
    const auto held = computer.getFolder().getChildFile ("Sent.json");
    REQUIRE (held.getChildFile ("Held.txt").create().wasOk());
    const phazite::WholeFileHook lets { [&] (const juce::File& file) { return file != held || held.deleteRecursively(); } };
    computer.start();
    computer.look();
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30" });
    CHECK (computer.numbers->getLastSent() == computer.getBody (0));
    CHECK (computer.close() == "Sent.json");
}

TEST_CASE ("What a write was cut off in is no day, nor is one that a wrong clock left far ahead")
{
    Computer computer;
    const auto day = phazite::toString (UsageNumbers::writeDay ({ .date = "2026-12-29", .version = "0.2.0", .system = "Linux" }));
    REQUIRE (computer.getFolder().createDirectory());

    for (const auto* name : { "2026-12-29_temp1a2b3c4d.json", "Sent_temp1a2b3c4d.json", "Going.json", "2026-12-31.json", "2027-01-01.json",
                              "2031-06-01.json" })
        REQUIRE (computer.getFolder().getChildFile (name).replaceWithText (day));

    computer.startAgreed();
    computer.look();
    CHECK (computer.server.countRequests() == 0);
    CHECK (computer.close() == "2026-12-31.json"); // tomorrow's, as a clock put back leaves it
}

TEST_CASE ("What shows the numbers hears of a switch and of a day that went, and of nothing else")
{
    Computer computer;
    auto& numbers = computer.start (0);
    Told told (numbers);
    numbers.answer (false); // as it was
    computer.settings.set (Settings::welcomeShown, true);
    CHECK (told.count() == 0);
    numbers.answer (true);
    CHECK (told.count() == 1);
    numbers.answer (true);
    use (numbers);
    computer.look(); // no day is over
    CHECK (told.count() == 1);

    // It looks again while the server keeps the day waiting, which goes once.
    computer.waitDays (1);
    computer.holds = true;
    numbers.lookNow();
    numbers.lookNow();
    computer.holds = false;
    computer.goOn.signal();
    REQUIRE (dispatchMessagesUntil ([&] { return ! numbers.isSending(); }));
    CHECK (told.count() == 2);
    CHECK (computer.server.countRequests() == 1);

    // Until another day is over, no more are looked for.
    numbers.lookNow();
    CHECK_FALSE (numbers.isSending());
    numbers.answer (false);
    CHECK (told.count() == 3);
}

TEST_CASE ("A day that the server won't have is not sent again, nor shown as sent")
{
    Computer computer;
    auto& numbers = computer.startAgreed (0);
    use (numbers);
    computer.waitDays (1);
    computer.status = 400;
    computer.look();
    computer.waitUntilKept ({});
    computer.look();
    CHECK (computer.server.countRequests() == 1);
    CHECK (numbers.getLastSent().isEmpty());
    CHECK (computer.close() == "");
}

TEST_CASE ("Switched off, all that wasn't sent goes, and what was sent last can still be read")
{
    Computer computer;
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.waitDays (1);
    computer.look();
    use (numbers);
    computer.look();
    computer.waitUntilKept ({ "2026-12-31" });
    use (numbers);
    numbers.answer (false);
    CHECK_FALSE (numbers.isOn());
    CHECK_FALSE (numbers.getToday().contains ("edit.undo"));
    computer.waitUntilKept ({});
    use (numbers);
    computer.waitDays (1);
    computer.look();
    CHECK (computer.server.countRequests() == 1);
    CHECK (numbers.getLastSent().contains ("2026-12-30"));

    SUBCASE ("Phazite closes, and keeps nothing: not what couldn't be deleted before, as another program held it, either")
    {
        REQUIRE (computer.getFolder().getChildFile ("2026-12-30.json").replaceWithText ("{}"));
        CHECK (computer.close() == "Sent.json");
    }

    SUBCASE ("Switched on again, also by the settings, it begins at nothing")
    {
        // One that Phazite had no time to delete, as it ended.
        const UsageNumbers::Day left { .date = "2026-12-31", .version = "0.2.0", .system = "Linux" };
        REQUIRE (computer.getFolder().getChildFile ("2026-12-31.json").replaceWithText (phazite::toString (UsageNumbers::writeDay (left))));

        computer.settings.set (Settings::sendUsageNumbers, true);
        CHECK (numbers.isOn());
        CHECK_FALSE (numbers.getToday().contains ("edit.undo"));
        use (numbers);
        computer.look();
        computer.waitUntilKept ({ "2027-01-01" });
        CHECK (computer.server.countRequests() == 1);
    }
}

TEST_CASE ("Switched off and on again at once, the numbers begin at nothing, though the day's file is still there")
{
    juce::WaitableEvent written;
    Computer computer;
    const juce::ScopeGuard goesOn { [&] { written.signal(); } };
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.look();
    computer.waitUntilKept ({ "2026-12-30" });

    {
        // A write that takes its time, behind which the file waits to be deleted.
        const phazite::WholeFileHook slow { [&] (const juce::File&) { return written.wait (phazite::test::hangTimeout); } };
        use (numbers);
        computer.look();
        numbers.answer (false);
        numbers.answer (true);
        CHECK (computer.getKept().contains ("2026-12-30")); // beside the one that is being written, once that has begun
        CHECK_FALSE (numbers.getToday().contains ("edit.undo"));
        written.signal();
        computer.waitUntilKept ({});
    }

    use (numbers);
    CHECK (numbers.getToday().contains ("\"edit.undo\": 1"));
    computer.look();
    computer.waitUntilKept ({ "2026-12-30" });
}

TEST_CASE ("Phazite closes, or the numbers are switched off, while the server keeps it waiting")
{
    Computer computer;
    computer.holds = true;
    auto& numbers = computer.startAgreed();
    use (numbers);
    computer.waitDays (1);
    numbers.lookNow();
    REQUIRE (numbers.isSending());
    REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 1; }));

    SUBCASE ("Closed: the day goes with the next run")
    {
        const auto before = juce::Time::getMillisecondCounterHiRes();
        computer.numbers = nullptr;
        CHECK (juce::Time::getMillisecondCounterHiRes() - before < 15000.0); // without waiting for the answer, which has 30 seconds
        CHECK (computer.getKept() == juce::StringArray { "2026-12-30" });
        computer.holds = false;
        computer.goOn.signal();
        computer.start();
        computer.look();
        CHECK (computer.numbers->getLastSent().contains ("2026-12-30"));
    }

    SUBCASE ("Switched off")
    {
        numbers.answer (false);
        CHECK_FALSE (numbers.isSending());
        computer.waitUntilKept ({});
        CHECK (numbers.getLastSent().isEmpty());
    }
}

TEST_CASE ("A crash is counted on its day")
{
    Computer computer;
    const auto* const crashed = "\"crashed\": true";
    const auto* minutes = "\"mixer\": 1"; // of that day
    auto* numbers = &computer.startAgreed();
    use (*numbers);
    const auto then = computer.now;

    SUBCASE ("Phazite starts again that day")
    {
        numbers = &computer.start();
        numbers->countCrash (then);
        CHECK (numbers->getToday().contains (crashed));
        computer.waitDays (1);
    }

    SUBCASE ("It starts days later")
    {
        computer.waitDays (2);
        numbers = &computer.start();
        numbers->countCrash (then);
        CHECK_FALSE (numbers->getToday().contains (crashed));
    }

    SUBCASE ("It crashed before anything of that day was kept")
    {
        computer.numbers = nullptr;
        REQUIRE (computer.getFolder().deleteRecursively());
        minutes = "\"minutes\": {}";
        computer.waitDays (1);
        numbers = &computer.start();
        computer.look(); // which finds no day to send
        numbers->countCrash (then);
    }

    computer.look();
    REQUIRE (computer.server.countRequests() == 1);
    CHECK (computer.getBody (0).contains (crashed));
    CHECK (computer.getBody (0).contains (minutes));
    CHECK (computer.getBody (0).contains ("\"version\": \"0.2.0\""));
    CHECK (computer.getSent() == juce::StringArray { "2026-12-30" });
}

TEST_CASE ("A day's file that was damaged is no day, and one with odd numbers has none that the server refuses")
{
    const auto read = [] (std::string_view json) { return UsageNumbers::readDay (json, "2026-12-30"); };
    UsageNumbers::Day day { .date = "2026-12-30", .version = "0.2.0", .system = "Linux", .crashed = true };
    day.seconds[(size_t) Part::windows] = 90.5;
    day.commands["edit.undo"] = 7;
    const auto whole = UsageNumbers::writeDay (day);
    REQUIRE (read (whole).has_value());
    CHECK (UsageNumbers::writeRecord (*read (whole)) == UsageNumbers::writeRecord (day));

    for (size_t length = 0; length < whole.size(); ++length)
        CHECK_FALSE (read (std::string_view (whole).substr (0, length)).has_value());

    for (const auto* part : { "\"version\"", "\"system\"", "\"crashed\"", "\"seconds\"", "\"commands\"" })
        CHECK_FALSE (read (phazite::toString (whole).replace (part, "\"other\"").toStdString()).has_value());

    CHECK_FALSE (read (R"({"version":"0.2.0","system":"Linux","crashed":false,"seconds":{},"commands":[1,2]})").has_value());

    auto many = day;

    for (int i = 0; i < 600; ++i)
        many.commands["test.command" + juce::String (i)] = 1;

    REQUIRE (read (UsageNumbers::writeDay (many)).has_value());
    CHECK (read (UsageNumbers::writeDay (many))->commands.size() == 500);

    const auto odd = read (R"({"version":"0.2.0","system":"Linux","crashed":1,"seconds":{"mixer":-5,"browser":1e300,"none":60},
                               "commands":{"a.b":0,"a.c":-1,"a.d":1e15,"a.e":"x","a.f":2.5}})");
    REQUIRE (odd.has_value());
    CHECK_FALSE (odd->crashed);
    CHECK (UsageNumbers::writeRecord (*odd).contains ("\"minutes\": {\n    \"browser\": 1440\n  }"));
    CHECK (UsageNumbers::writeRecord (*odd).contains ("\"commands\": {\n    \"a.d\": 100000\n  }"));

    // Such a file isn't sent, nor one far larger than a day's can be, and neither stays.
    Computer computer;
    const auto large = whole + std::string (300 * 1024, ' ');
    REQUIRE (read (large).has_value());
    REQUIRE (computer.getFolder().createDirectory());
    REQUIRE (computer.getFolder().getChildFile ("2026-12-28.json").replaceWithText (phazite::toString (large)));
    REQUIRE (computer.getFolder().getChildFile ("2026-12-29.json").replaceWithText ("{\"version\":"));
    REQUIRE (computer.getFolder().getChildFile ("2026-12-30.json").replaceWithText ("oops"));
    auto& numbers = computer.startAgreed();
    use (numbers);
    CHECK (numbers.getToday().contains ("\"edit.undo\": 1"));
    computer.look();
    CHECK (computer.server.countRequests() == 0);
    computer.waitUntilKept ({ "2026-12-30" });
}

TEST_CASE ("A day has no more commands than the server takes")
{
    Computer computer;
    auto& numbers = computer.startAgreed();

    for (int i = 0; i < 501; ++i)
        numbers.countCommand ("test.command" + juce::String (i));

    numbers.countCommand ("test.command0");
    CHECK (numbers.getToday().contains ("\"test.command0\": 2"));
    CHECK (numbers.getToday().contains ("\"test.command499\": 1"));
    CHECK_FALSE (numbers.getToday().contains ("\"test.command500\""));
}

TEST_CASE ("The numbers' files are for the user's account alone")
{
    Computer computer;
    use (computer.startAgreed());
    computer.numbers = nullptr;
    REQUIRE (computer.getKept().size() == 1);
#if ! JUCE_WINDOWS
    struct stat about {};
    REQUIRE (::stat (computer.getFolder().getFullPathName().toRawUTF8(), &about) == 0);
    CHECK ((about.st_mode & 0777) == 0700);
#endif
}

TEST_CASE ("The numbers name the system in the server's words")
{
    const juce::StringArray known { "Windows 11", "Windows 10", "Windows", "Linux", "macOS" };
    CHECK (known.contains (UsageNumbers::getSystemName()));
#if JUCE_LINUX
    CHECK (UsageNumbers::getSystemName() == "Linux");
#endif
}
