// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite writes down as it crashes (src/app/CrashWriter.h): a program of the tests' own (CrashProgram.cpp) goes wrong in
// each of the ways that a program can, and its report says what happened, on which thread, and the places that led there, which
// the program tells just before. What becomes of a report afterwards is in CrashReportsTests.cpp.
#include "TestHelpers.h"
#include "services/CrashReports.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <vector>

// Where reports are written at all: a sanitizer has its own.
#if ((JUCE_WINDOWS && defined(_M_X64)) || (JUCE_LINUX && defined(__x86_64__))) && ! defined(__SANITIZE_ADDRESS__)                          \
    && ! defined(__SANITIZE_THREAD__)

namespace
{
// On Windows the C++ runtime is a part of the program, whose places a report names as the program's.
#if JUCE_WINDOWS
constexpr bool isWindows = true;
#else
constexpr bool isWindows = false;
#endif

const juce::String programName = isWindows ? "Phazite.exe" : "Phazite"; // whatever the program that crashes is called

// The crash program, once run: how it ended, what it told just before it went wrong, and what it left in its file.
struct Run
{
    int exitCode = -1;
    juce::int64 place = -1;  // in the function that goes wrong, where it is about to
    juce::int64 caller = -1; // in what called that function, where it would go back to
    juce::MemoryBlock left;

    juce::String getReport() const { return phazite::CrashReports::read ({ left.begin(), left.getSize() }); }
};

Run crash (const juce::File& file, const juce::String& way)
{
    const auto program = juce::File (PHAZITE_CRASH_TEST).getFullPathName();
#if JUCE_WINDOWS
    const juce::StringArray command { program, file.getFullPathName(), way };
#else
    // A program that a signal ended has ended well for JUCE: the shell gives 128 and the signal's number.
    // JUCE workaround T19 (docs/juce-workarounds.md).
    const juce::StringArray command { "/bin/sh", "-c", R"(ulimit -c 0; "$0" "$1" "$2"; echo "$?")", program, file.getFullPathName(), way };
#endif

    juce::ChildProcess child;
    REQUIRE (child.start (command, juce::ChildProcess::wantStdOut));

    if (! child.waitForProcessToFinish (phazite::test::hangTimeout))
    {
        child.kill();
        FAIL ("it never ended: ", way);
    }

    Run run;
    const auto told = juce::StringArray::fromTokens (child.readAllProcessOutput(), " \r\n", {});

#if JUCE_WINDOWS
    run.exitCode = (int) child.getExitCode();
#else
    run.exitCode = told[told.size() - 2].getIntValue(); // after it comes the line's end
#endif

    if (told.size() > 2)
    {
        run.place = told[0].getHexValue64();
        run.caller = told[1].getHexValue64();
    }

    file.loadFileAsData (run.left);
    return run;
}

// A place as a report says it: the file's name, and where in that.
struct Place
{
    juce::String file;
    juce::int64 offset = -1;
};

std::vector<Place> getPlaces (const juce::StringArray& lines)
{
    std::vector<Place> places;

    for (int i = lines.indexOf ("Where:") + 1; i > 0 && i < lines.size(); ++i)
        places.push_back (
            { .file = lines[i].upToLastOccurrenceOf ("+0x", false, false).trimStart(),
              .offset = lines[i].contains ("+0x") ? lines[i].fromLastOccurrenceOf ("+0x", false, false).getHexValue64() : -1 });

    return places;
}

juce::String getToday()
{
    return juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
}
} // namespace

TEST_CASE ("A crash leaves a report of what happened and where, whatever went wrong")
{
    // What each way's report says that happened, and the exit code on Linux: 128 and the number of the signal that ended it.
    struct Way
    {
        const char* name;
        const char* what;
        int exitCode;
        bool isThrown = false;    // so that the runtime may be called from elsewhere, in code that the compiler made for that
        bool isInRuntime = false; // which on Windows is part of the program, and the first of it that the report names
        const char* thread = "message thread";
    };

    constexpr int segmentationFault = 128 + 11, abortSignal = 128 + 6, arithmetic = 128 + 8;
    const char* const uncaught = "an exception that nothing caught";
    const char* const aborted = "abort()";

    const Way ways[] = {
        { .name = "read", .what = "access violation reading 0x18", .exitCode = segmentationFault },
        { .name = "write", .what = "access violation writing 0x18", .exitCode = segmentationFault },
        { .name = "call", .what = "access violation running 0x0", .exitCode = segmentationFault },
        { .name = "divide", .what = "division by zero", .exitCode = arithmetic },
        { .name = "abort", .what = aborted, .exitCode = abortSignal },
        { .name = "throw", .what = uncaught, .exitCode = abortSignal, .isThrown = true },
        { .name = "throwInNoexcept", .what = uncaught, .exitCode = abortSignal, .isThrown = true },
        { .name = "pureVirtual", .what = aborted, .exitCode = abortSignal },
        { .name = "thread", .what = "access violation reading 0x18", .exitCode = segmentationFault, .thread = "another thread" },
        { .name = "loading", .what = "access violation reading 0x18", .exitCode = segmentationFault },
        { .name = "damagedStackAbort", .what = aborted, .exitCode = abortSignal },
#if JUCE_WINDOWS
        { .name = "allocating", .what = "access violation reading 0x18", .exitCode = 0 },
        { .name = "window", .what = "access violation reading 0x18", .exitCode = 0 },
        { .name = "runtime", .what = "a call that the C runtime refused", .exitCode = 0, .isInRuntime = true },
 #ifndef _DEBUG // whose runtime finds the damage itself, and goes on
        { .name = "heap", .what = "damaged heap", .exitCode = 0, .isInRuntime = true },
 #endif
#else
        { .name = "heap", .what = aborted, .exitCode = abortSignal },
        { .name = "signal", .what = "access violation", .exitCode = segmentationFault },

        // On Windows the system itself looks along the stack for what handles a fault, and may not find its way.
        { .name = "damagedStack", .what = "access violation reading 0x18", .exitCode = segmentationFault },
#endif
    };

    const phazite::test::TemporaryFolder temp;

    for (const auto& way : ways)
    {
        const auto before = getToday();
        const auto run = crash (temp.folder.getChildFile (juce::String (way.name) + ".txt"), way.name);
        const auto after = getToday();
        const auto report = run.getReport();
        CAPTURE (juce::String (way.name));
        CAPTURE (juce::String::toHexString (run.place));
        CAPTURE (juce::String::toHexString (run.caller));
        CAPTURE (report);

        // It ends as it would have without the report, and at once, whatever is held for ever.
#if JUCE_WINDOWS
        CHECK (run.exitCode != 0);
        CHECK (run.exitCode != 2); // which are the program's own, for no such way
        CHECK (run.exitCode != 4); // and for a crash that waited too long
#else
        CHECK (run.exitCode == way.exitCode); // not the alarm's, which ends a crash that waits too long
#endif

        const auto lines = juce::StringArray::fromLines (report);
        const auto mark = lines[2].fromFirstOccurrenceOf ("(", false, false).upToFirstOccurrenceOf (")", false, false);
        CHECK (lines[0] == "Phazite crash report");
        CHECK (lines[1] == "");
        CHECK (lines[2] == "Version: 1.2.3 (" + mark + ")");
        CHECK (mark.length() == (isWindows ? 8 : 10));
        CHECK (mark.containsOnly ("0123456789abcdef"));
        CHECK (lines[3] == "System: " + juce::SystemStats::getOperatingSystemName());
        CHECK ((lines[4] == "Day: " + before || lines[4] == "Day: " + after));
        CHECK (lines[5] == "Open for: 0 minutes");
        CHECK (lines[6] == juce::String ("What happened: ") + way.what);
        CHECK (lines[7] == juce::String ("Thread: ") + way.thread);
        CHECK (lines[8] == "");
        CHECK (lines[9] == "Where:");

        // Nothing of the computer's folders, and nothing that is lost on the way to the server.
        CHECK_FALSE (report.containsAnyOf ("/\\"));
        CHECK (report.length() + 1 == (int) run.left.getSize()); // and the last line's end

        // Where it went wrong is the first place of the program's own code, and what called that the next.
        const auto places = getPlaces (lines);
        const auto called = std::find_if (places.begin(), places.end(), [&, end = run.caller + (way.isThrown ? 64 : 1)] (const Place& place)
                                          { return place.offset >= run.caller && place.offset < end; });
        CHECK (run.caller > 0);
        CHECK_UNARY (called != places.end());
        CHECK_UNARY (called != places.begin());

        // A call to where no code is says so first, and one line says that a part of the stack can't be read.
        CHECK ((! places.empty() && places.front().offset < 0) == (juce::String (way.name) == "call"));
        CHECK_UNARY (std::adjacent_find (places.begin(), places.end(),
                                         [] (const Place& first, const Place& second) { return first.offset < 0 && second.offset < 0; })
                     == places.end());

        if (called == places.begin() || called == places.end())
            continue;

        const auto wrong = std::prev (called);
        CHECK (wrong->file == programName);

        if (! (isWindows && way.isInRuntime))
            CHECK (std::none_of (places.begin(), wrong, [] (const Place& place) { return place.file == programName; }));

        if (! way.isThrown)
        {
            CHECK (wrong->offset >= run.place);
            CHECK (wrong->offset < run.place + 128);
        }
    }
}

TEST_CASE ("A stack that is used up leaves a report too")
{
    struct Way
    {
        const char* name;
        const char* thread;
    };

    const Way ways[] = {
        { .name = "stack", .thread = "message thread" },
#if JUCE_WINDOWS // elsewhere each thread but the message thread would need a spare stack for it
        { .name = "stackThread", .thread = "another thread" },
#endif
    };

    const phazite::test::TemporaryFolder temp;

    for (const auto& way : ways)
    {
        const auto run = crash (temp.folder.getChildFile (juce::String (way.name) + ".txt"), way.name);
        const auto report = run.getReport();
        CAPTURE (juce::SystemStats::getCpuModel()); // on which it depends how much of the stack it takes to tell the program
        CAPTURE (report);
        CHECK (run.exitCode != 0);
        CHECK (run.exitCode != 2); // on Windows also that of a thread that has nothing of its stack kept for it
        CHECK (run.exitCode != 4);

        const auto lines = juce::StringArray::fromLines (report);
        CHECK (lines[6] == "What happened: stack overflow");
        CHECK (lines[7] == juce::String ("Thread: ") + way.thread);

        // The function that calls itself, as often as a report has room for.
        const auto places = getPlaces (lines);
        CHECK (places.size() == 48);
        CHECK (std::all_of (places.begin(), places.end(), [] (const Place& place) { return place.file == programName; }));
        CHECK (report.length() + 1 == (int) run.left.getSize());
    }
}

TEST_CASE ("A program that ends without a crash leaves its report's file empty")
{
    const phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("end.txt");
    REQUIRE (file.replaceWithText ("From the last time"));
    const auto run = crash (file, "end");
    CHECK (run.exitCode == 0);
    CHECK (file.existsAsFile());
    CHECK (run.left.getSize() == 0);
}

TEST_CASE ("A program that can't open its report's file ends as ever, without one")
{
    const phazite::test::TemporaryFolder temp;
    const auto folder = temp.folder.getChildFile ("Not There");
    CHECK (crash (folder.getChildFile ("end.txt"), "end").exitCode == 0);
    CHECK (crash (folder.getChildFile ("read.txt"), "read").exitCode != 0);
    CHECK_FALSE (folder.exists());
}

#endif
