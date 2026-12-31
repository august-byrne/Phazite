// SPDX-License-Identifier: AGPL-3.0-or-later
// What becomes of a crash's report (src/services/CrashReports.h), against a stand-in for the server that takes it: the next run
// puts it aside and asks about it until it is answered; then it is sent word for word, or kept until it can be, or deleted. The
// report itself, which a program writes as it crashes, is in CrashWriterTests.cpp; the window that asks, in MainWindowTests.cpp.
#include "ChatServer.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/WholeFile.h"
#include "services/CrashReports.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#if JUCE_WINDOWS
    #include <share.h>
#else
    #include <sys/stat.h>
#endif

using phazite::CrashReports;
using phazite::test::ChatServer;
using phazite::test::dispatchMessagesUntil;
using phazite::test::dispatchPendingMessages;
using Kind = phazite::SharingServer::Outcome::Kind;

namespace
{
juce::String makeReport (const juce::String& place)
{
    return "Phazite crash report\n\nVersion: 0.2.0 (9173cdc1d0)\nSystem: Linux\nDay: 2026-12-30\nOpen for: 12 minutes\n"
           "What happened: access violation reading 0x18\nThread: message thread\n\nWhere:\n  Phazite+0x"
           + place + "\n  libc.so.6+0x2a1ca";
}

// A computer on which Phazite runs one time after another.
struct Computer
{
    phazite::test::TemporaryFolder temp;
    std::atomic<int> status { 204 };   // the server's answer
    std::atomic<bool> holds { false }; // it waits for goOn
    juce::WaitableEvent goOn;
    ChatServer server { [this] (const ChatServer::Request&) { return answer(); } };
    juce::String address = server.getAddress();
    juce::File running; // what this run writes into, if it crashes
    std::unique_ptr<CrashReports> reports;
    std::vector<Kind> told; // what came of sending, as this run heard it

    ~Computer() { goOn.signal(); }

    ChatServer::Answer answer()
    {
        if (holds)
            goOn.wait (phazite::test::hangTimeout);

        const std::string word = status == 400 ? "bad_request" : status == 404 ? "not_found" : "try_again";
        return status == 204 ? ChatServer::Answer { .status = 204 }
                             : ChatServer::Answer { .status = status, .pieces = { R"({"error":")" + word + R"(","message":"No."})" } };
    }

    juce::File getFolder() const { return temp.folder.getChildFile ("Crash Reports"); }

    // One run of Phazite, after the one before it ended.
    CrashReports& start()
    {
        reports = nullptr;
        told.clear();
        running = CrashReports::begin (getFolder());
        write ({}); // as writeCrashesTo() leaves it
        reports = std::make_unique<CrashReports> (CrashReports::Options { .server = address, .folder = getFolder() });
        reports->onSent = [this] (const phazite::SharingServer::Outcome& outcome) { told.push_back (outcome.kind); };
        return *reports;
    }

    void write (const juce::String& text) const { REQUIRE (running.replaceWithText (text, false, false, "\n")); }

    // The run crashes, and the next begins.
    CrashReports& crash (const juce::String& place = "209e9")
    {
        write (makeReport (place));
        return start();
    }

    // Has the last crash's report open while this lasts, as most programs open a file: on Windows nobody can move it or delete it
    // meanwhile. (JUCE's own streams let others.) Some programs let nobody write into it either.
    std::ifstream holdReport ([[maybe_unused]] bool letsWrite = true) const
    {
        const auto last = getFolder().getChildFile ("Last.txt");
#if JUCE_WINDOWS
        std::ifstream held (last.getFullPathName().toWideCharPointer(), std::ios::in, letsWrite ? _SH_DENYNO : _SH_DENYWR);
        REQUIRE_FALSE (phazite::moveFileOver (last, getFolder().getChildFile ("Moved.txt")));
        REQUIRE (juce::FileOutputStream (last).openedOk() == letsWrite);
#else
        std::ifstream held (std::filesystem::path (last.getFullPathName().toWideCharPointer()));
#endif
        REQUIRE (held.is_open());
        return held;
    }

    juce::StringArray getFiles() const
    {
        juce::StringArray names;

        for (const auto& file : getFolder().findChildFiles (juce::File::findFiles, false))
            names.add (file.getFileName());

        names.sort (false);
        return names;
    }

    void waitForFiles (const juce::StringArray& names)
    {
        CAPTURE (names.joinIntoString (", "));
        REQUIRE (dispatchMessagesUntil ([&] { return getFiles() == names; }));
    }

    void waitUntilTold (Kind kind)
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! told.empty(); }));
        CHECK (told == std::vector<Kind> { kind });
    }

    juce::StringArray getSent() const
    {
        juce::StringArray bodies;

        for (const auto& request : server.getRequests())
            bodies.add (phazite::toString (request.body));

        return bodies;
    }
};

// Phazite's log, while it lasts.
class Log final : public juce::Logger
{
public:
    Log() { juce::Logger::setCurrentLogger (this); }
    ~Log() override { juce::Logger::setCurrentLogger (before); }

    juce::String text;

private:
    juce::Logger* before = juce::Logger::getCurrentLogger();

    void logMessage (const juce::String& message) override { text << message << "\n"; }
};
} // namespace

TEST_CASE ("A crash's report is asked about in each run until it is answered")
{
    Computer computer;
    CHECK (computer.start().getReport().isEmpty());
    CHECK_FALSE (computer.reports->getLastCrash().has_value());

    const Log log;
    const auto before = juce::Time::getCurrentTime();
    auto* reports = &computer.crash();
    CHECK (reports->getReport() == makeReport ("209e9"));
    CHECK (log.text == "Phazite crashed the last time it ran.\n" + makeReport ("209e9") + "\n");

    // That the last run crashed, and when, only the one after it hears. A file's time may be in whole seconds.
    REQUIRE (reports->getLastCrash().has_value());
    CHECK (*reports->getLastCrash() >= before - juce::RelativeTime::seconds (2.0));
    CHECK (*reports->getLastCrash() <= juce::Time::getCurrentTime());

    reports = &computer.start();
    CHECK (reports->getReport() == makeReport ("209e9"));
    CHECK_FALSE (reports->getLastCrash().has_value());

    // And nothing went anywhere.
    reports->startUp();
    computer.reports = nullptr;
    dispatchPendingMessages();
    CHECK (computer.server.countRequests() == 0);
    CHECK (computer.getFiles() == juce::StringArray { "Last.txt", "Running.txt" });
}

TEST_CASE ("A run that ends without a crash leaves no report")
{
    Computer computer;
    computer.start();
    auto& reports = computer.start();
    CHECK (reports.getReport().isEmpty());
    CHECK_FALSE (reports.getLastCrash().has_value());
    CHECK (computer.getFiles() == juce::StringArray { "Running.txt" });
}

TEST_CASE ("A report that the user agrees to send goes word for word, and nothing is left of it")
{
    Computer computer;
    computer.start();
    auto& reports = computer.crash();
    reports.answer (true);
    CHECK (reports.getReport().isEmpty());
    computer.waitUntilTold (Kind::done);
    computer.waitForFiles ({ "Running.txt" });

    const auto requests = computer.server.getRequests();
    REQUIRE (requests.size() == 1);
    CHECK (requests[0].method == "POST");
    CHECK (requests[0].path == "/api/v1/crashes");
    CHECK (phazite::toString (requests[0].body) == makeReport ("209e9"));
    CHECK (requests[0].getHeader ("Content-Type") == "text/plain; charset=utf-8");
    CHECK (requests[0].getHeader ("Authorization").isEmpty()); // nothing says whose it is

    // Answered, and once.
    reports.answer (true);
    computer.start().startUp();
    CHECK (computer.reports->getReport().isEmpty());
    computer.reports = nullptr;
    CHECK (computer.server.countRequests() == 1);
}

TEST_CASE ("A report that the user doesn't agree to send is deleted, and goes nowhere")
{
    Computer computer;
    computer.start();
    auto& reports = computer.crash();
    reports.answer (false);
    CHECK (reports.getReport().isEmpty());
    CHECK (computer.getFiles() == juce::StringArray { "Running.txt" });

    // They go one after another: the first that the server gets is one from an earlier run, so nothing went before it.
    REQUIRE (computer.getFolder().getChildFile ("To Send.txt").replaceWithText (makeReport ("1"), false, false, "\n"));
    reports.startUp();
    computer.waitForFiles ({ "Running.txt" });
    CHECK (computer.getSent() == juce::StringArray { makeReport ("1") });
    computer.reports = nullptr;
    dispatchPendingMessages();
    CHECK (computer.told.empty());
    CHECK (computer.start().getReport().isEmpty());
}

TEST_CASE ("A report that the server can't take goes the next time Phazite opens")
{
    for (const auto status : { 503, 404 }) // it has trouble, or it is one from before it took any
    {
        CAPTURE (status);
        Computer computer;
        computer.status = status;
        computer.start();
        computer.crash().answer (true);
        computer.waitUntilTold (status == 503 ? Kind::later : Kind::gone);
        computer.waitForFiles ({ "Running.txt", "To Send.txt" });

        // It still can't, which nobody is told again, nor asked.
        computer.start().startUp();
        CHECK (computer.reports->getReport().isEmpty());
        REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 2; }));
        computer.reports = nullptr;
        CHECK (computer.getFiles() == juce::StringArray { "Running.txt", "To Send.txt" });

        computer.status = 204;
        computer.start().startUp();
        computer.waitForFiles ({ "Running.txt" });
        CHECK (computer.getSent() == juce::StringArray { makeReport ("209e9"), makeReport ("209e9"), makeReport ("209e9") });
        dispatchPendingMessages();
        CHECK (computer.told.empty());
    }
}

TEST_CASE ("Of several reports that wait for the server, one that it can't take keeps the others from being tried")
{
    Computer computer;
    computer.status = 503;
    computer.start();

    for (const auto* place : { "1", "2" })
    {
        computer.crash (place).answer (true);
        computer.waitUntilTold (Kind::later);
    }

    computer.waitForFiles ({ "Running.txt", "To Send(2).txt", "To Send.txt" });
    computer.start().startUp();
    REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 3; }));
    computer.reports = nullptr;
    CHECK (computer.server.countRequests() == 3);
    CHECK (computer.getFiles().size() == 3);

    SUBCASE ("Both go once it can")
    {
        computer.status = 204;
    }

    SUBCASE ("One that it won't have doesn't")
    {
        computer.status = 400;
    }

    computer.start().startUp();
    computer.waitForFiles ({ "Running.txt" });
    auto sent = computer.getSent();
    CHECK (sent.size() == 5);
    sent.removeRange (0, 3);
    sent.sort (false);
    CHECK (sent == juce::StringArray { makeReport ("1"), makeReport ("2") });
}

TEST_CASE ("A report that the server won't have isn't kept")
{
    Computer computer;
    computer.status = 400;
    computer.start();
    computer.crash().answer (true);
    computer.waitUntilTold (Kind::refused);
    computer.waitForFiles ({ "Running.txt" });
}

TEST_CASE ("Phazite closes while the server keeps a report waiting, which goes the next time then")
{
    Computer computer;
    computer.holds = true;
    computer.start();
    computer.crash().answer (true);
    REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 1; }));
    CHECK (computer.getFiles() == juce::StringArray { "Running.txt", "To Send.txt" });
    const auto before = juce::Time::getMillisecondCounterHiRes();
    computer.reports = nullptr;
    CHECK (juce::Time::getMillisecondCounterHiRes() - before < 15000.0); // without waiting for the answer, which has 30 seconds
    CHECK (computer.getFiles() == juce::StringArray { "Running.txt", "To Send.txt" });
    dispatchPendingMessages();
    CHECK (computer.told.empty());

    computer.holds = false;
    computer.goOn.signal();
    computer.start();
    CHECK (computer.reports->getReport().isEmpty()); // agreed to already
    computer.reports->startUp();
    computer.waitForFiles ({ "Running.txt" });
    CHECK (computer.getSent() == juce::StringArray { makeReport ("209e9"), makeReport ("209e9") });
}

TEST_CASE ("A yes holds though Phazite crashes before the server answered: that report still goes, and the new one is asked about")
{
    for (const auto isOpen : { false, true }) // in another program, as the user clicks
    {
        CAPTURE (isOpen);
        Computer computer;
        computer.holds = true;
        computer.start();
        computer.crash ("1");

        {
            const auto held = isOpen ? computer.holdReport() : std::ifstream();
            computer.reports->answer (true);
        }

        REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 1; }));
        computer.write (makeReport ("2"));

        // What the run would still do never happens: the next one finds its files as they are now.
        Computer next;
        REQUIRE (computer.getFolder().copyDirectoryTo (next.getFolder()));
        auto& reports = next.start();
        CHECK (reports.getReport() == makeReport ("2"));
        reports.startUp();
        next.waitForFiles ({ "Last.txt", "Running.txt" });
        CHECK (next.getSent() == juce::StringArray { makeReport ("1") });
    }
}

TEST_CASE ("A yes holds on a full disk too")
{
    const phazite::WholeFileHook isFull { [] (const juce::File&) { return false; } };
    Computer computer;
    computer.status = 503;
    computer.start();
    computer.crash().answer (true);
    computer.waitUntilTold (Kind::later);
    computer.reports = nullptr;
    CHECK (computer.getFiles() == juce::StringArray { "Running.txt", "To Send.txt" });
}

TEST_CASE ("An answer holds though another program has the report's file open")
{
    for (const auto send : { true, false })
    {
        CAPTURE (send);
        Computer computer;
        computer.start();
        computer.crash();

        {
            const auto held = computer.holdReport();
            computer.reports->answer (send);

            if (send)
                computer.waitUntilTold (Kind::done);

            computer.reports = nullptr;
        }

        computer.start().startUp();
        CHECK (computer.reports->getReport().isEmpty());
        computer.reports = nullptr;
        CHECK (computer.server.countRequests() == (send ? 1 : 0));
    }
}

TEST_CASE ("A yes holds for the next time too where another program has the report's file open, and the server isn't there")
{
    Computer computer;
    computer.status = 503;
    computer.start();
    computer.crash();

    {
        const auto held = computer.holdReport();
        computer.reports->answer (true);
        computer.waitUntilTold (Kind::later);
        computer.reports = nullptr;
    }

    computer.status = 204;
    REQUIRE (computer.start().getReport().isEmpty()); // agreed to already
    computer.reports->startUp();
    REQUIRE (dispatchMessagesUntil ([&] { return ! computer.getFiles().contains ("To Send.txt"); }));

    // And then nothing is left of it, to go or to be asked about.
    computer.start().startUp();
    CHECK (computer.reports->getReport().isEmpty());
    computer.reports = nullptr;
    CHECK (computer.getSent() == juce::StringArray { makeReport ("209e9"), makeReport ("209e9") });
}

TEST_CASE ("A yes holds though another program lets nobody write into the report's file, and lets go of it as the server answers")
{
    for (const auto status : { 204, 503 })
    {
        CAPTURE (status);
        Computer computer;
        computer.status = status;
        computer.holds = true;
        computer.start();
        computer.crash();

        {
            const auto held = computer.holdReport (false);
            computer.reports->answer (true);
            REQUIRE (dispatchMessagesUntil ([&] { return computer.server.countRequests() == 1; }));
        }

        computer.goOn.signal();
        computer.waitUntilTold (status == 204 ? Kind::done : Kind::later);
        CHECK (computer.getFiles().joinIntoString (", ") == (status == 204 ? "Running.txt" : "Running.txt, To Send.txt"));
    }
}

TEST_CASE ("What is left of a report whose file couldn't be deleted is none, and keeps no other from going")
{
    Computer computer;
    computer.start();

    for (const auto* name : { "To Send.txt", "To Send(3).txt" })
        REQUIRE (computer.getFolder().getChildFile (name).create().wasOk());

    REQUIRE (computer.getFolder().getChildFile ("To Send(2).txt").replaceWithText (makeReport ("1"), false, false, "\n"));
    computer.start().startUp();
    computer.waitForFiles ({ "Running.txt" });
    CHECK (computer.getSent() == juce::StringArray { makeReport ("1") });
}

TEST_CASE ("A report that the user agrees to just as Phazite sends those from before goes once")
{
    Computer computer;
    computer.start();
    auto& reports = computer.crash();
    reports.startUp();
    reports.answer (true);
    computer.waitUntilTold (Kind::done);
    computer.reports = nullptr;
    CHECK (computer.server.countRequests() == 1);
    CHECK (computer.getFiles() == juce::StringArray { "Running.txt" });
}

TEST_CASE ("The report of a newer crash takes the place of one that nobody answered")
{
    Computer computer;
    computer.start();
    computer.crash ("1");
    auto& reports = computer.crash ("2");
    CHECK (reports.getReport() == makeReport ("2"));
    CHECK (reports.getLastCrash().has_value());
    reports.answer (false);
    computer.waitForFiles ({ "Running.txt" });
}

TEST_CASE ("Without a server nobody is asked about a crash, until there is one")
{
    Computer computer;
    const auto server = std::exchange (computer.address, {});
    computer.start();
    auto& reports = computer.crash();
    CHECK (reports.getReport().isEmpty());
    CHECK_FALSE (reports.getLastCrash().has_value());
    reports.answer (true);
    reports.startUp();
    computer.start();
    CHECK (computer.getFiles() == juce::StringArray { "New.txt", "Running.txt" });

    computer.address = server;
    CHECK (computer.start().getReport() == makeReport ("209e9"));
}

TEST_CASE ("A report is plain letters and lines, as many as the server takes, whatever its file holds")
{
    using namespace std::string_view_literals;
    CHECK (CrashReports::read (""sv) == "");
    CHECK (CrashReports::read ("\n Phazite+0x1\r\n\tPhaz\0ite\x7f\x1b[1m\xc3\xa9+0x2 \n\n"sv) == "Phazite+0x1\nPhazite[1m+0x2");
    CHECK (CrashReports::read (std::string (5000, 'x')) == juce::String::repeatedString ("x", 4000));

    // A file of nothing else is none, and one longer than any report is read as far.
    Computer computer;
    computer.start();
    computer.write ("\n \n");
    CHECK (computer.start().getReport().isEmpty());
    computer.write (juce::String::repeatedString ("x", 5000));
    CHECK (computer.start().getReport() == juce::String::repeatedString ("x", 4000));
}

TEST_CASE ("The reports are for the user's account alone")
{
    Computer computer;
    computer.start();
#if ! JUCE_WINDOWS
    struct stat about {};
    REQUIRE (::stat (computer.getFolder().getFullPathName().toRawUTF8(), &about) == 0);
    CHECK ((about.st_mode & 0777) == 0700);
#endif
}
