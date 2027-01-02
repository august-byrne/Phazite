// SPDX-License-Identifier: AGPL-3.0-or-later
// The test program itself (TestRunner.cpp), run again as a child of the tests: how it ends. ctest reads its exit code and its
// output, and the run fails on a JUCE object leaked as static objects go; on Windows it ends without the C runtime's
// teardown (known bug 182), which must keep all of that. And a crash says where it was (CrashReport.h).
#include "CrashReport.h"
#include "TestHelpers.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace
{
constexpr const char* childVariable = "PHAZITE_TEST_PROGRAM_CHILD";

// A variable of the tests' environment, which the programs they start inherit, set while it lasts.
class EnvironmentVariable
{
public:
    EnvironmentVariable (const char* variableName, const char* value)
        : name (variableName)
    {
#if JUCE_WINDOWS
        _putenv_s (name, value);
#else
        setenv (name, value, 1);
#endif
    }

    ~EnvironmentVariable()
    {
#if JUCE_WINDOWS
        _putenv_s (name, "");
#else
        unsetenv (name);
#endif
    }

    EnvironmentVariable (const EnvironmentVariable&) = delete;
    EnvironmentVariable& operator= (const EnvironmentVariable&) = delete;

private:
    const char* name;
};

bool isChild (const char* what)
{
    return juce::SystemStats::getEnvironmentVariable (childVariable, {}) == what;
}

juce::File getTestProgram()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile);
}

// The test program run with one test case of its own, as a child told what to do: its exit code and all it wrote.
struct ChildRun
{
    int exitCode = -1;
    juce::String output;
};

// With the exit marker on (TestRunner.cpp: a line written if exit() goes on past where the program ends on Windows), and with
// the program ended as the runtime would end it, if asked.
ChildRun runChild (const char* what, const char* testCase, bool endAsEver = false, const juce::File& program = getTestProgram())
{
    const EnvironmentVariable variable (childVariable, what);
    const EnvironmentVariable marker ("PHAZITE_TEST_EXIT_MARKER", "1");
    const EnvironmentVariable asEver ("PHAZITE_TEST_EXIT_AS_EVER", endAsEver ? "1" : "");
    juce::ChildProcess child;
    REQUIRE (child.start (juce::StringArray { program.getFullPathName(), juce::String ("--test-case=") + testCase },
                          juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr));
    ChildRun run;
    run.output = child.readAllProcessOutput(); // until it has ended
    REQUIRE (child.waitForProcessToFinish (phazite::test::hangTimeout));
    run.exitCode = (int) child.getExitCode();
    return run;
}

// The tests' own temporary folders in a folder: the child's goes in this program's.
int countTestFolders()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getNumberOfChildFiles (juce::File::findDirectories, "PhaziteTests *");
}
} // namespace

// What the children crash in, which the reports name: outside the anonymous namespace, as a Linux program exports no name
// from one, and never inlined.
void writeToNowhereOnPurpose();
int useTheStackUpOnPurpose (int depth);
void damageTheHeapOnPurpose();
void freeTwiceOnPurpose();
void indexPastTheEndOnPurpose();
void callNowhereOnPurpose();
void damageFreeBlocksOnPurpose();
void abortOnPurpose();

DOCTEST_NOINLINE void writeToNowhereOnPurpose()
{
    volatile int* volatile nowhere = nullptr; // GCC leaves out a write to nowhere that isn't to something volatile
    *nowhere = 1;
}

DOCTEST_NOINLINE int useTheStackUpOnPurpose (int depth)
{
    volatile char room[4096] = {};
    room[0] = (char) depth;
    return depth > 0 ? useTheStackUpOnPurpose (depth + 1) + room[0] : 0;
}

DOCTEST_NOINLINE void damageTheHeapOnPurpose()
{
#if JUCE_WINDOWS
    void* volatile block = HeapAlloc (GetProcessHeap(), 0, 64);
    HeapFree (GetProcessHeap(), 0, block);
    HeapFree (GetProcessHeap(), 0, block);
    block = nullptr; // so that the call isn't the last thing here, which a compiler may jump to
#endif
}

DOCTEST_NOINLINE void freeTwiceOnPurpose()
{
    void* volatile block = std::malloc (64);
    std::free (block);
    std::free (block);
    block = nullptr; // so that the call isn't the last thing here, which a compiler may jump to
}

DOCTEST_NOINLINE void indexPastTheEndOnPurpose()
{
    std::vector<int> three (3);
    volatile size_t fourth = 3;
    three[fourth] = 1; // a Debug build's standard library on Windows refuses it
}

DOCTEST_NOINLINE void callNowhereOnPurpose()
{
    void (*volatile nowhere)() = nullptr;
    nowhere();
    nowhere = &callNowhereOnPurpose; // so that the call isn't the last thing here, which a compiler may jump to
}

// Windows finds this damage as soon as it takes one of the blocks for anything, such as what a report asks for.
DOCTEST_NOINLINE void damageFreeBlocksOnPurpose()
{
#if JUCE_WINDOWS
    std::array<void*, 512> blocks {};

    for (size_t i = 0; i < blocks.size(); ++i)
        blocks[i] = HeapAlloc (GetProcessHeap(), 0, 64 * (i + 1));

    // Each between two that stay, so that freeing one looks at no other.
    for (size_t i = 1; i < blocks.size(); i += 2)
        HeapFree (GetProcessHeap(), 0, blocks[i]);

    for (size_t i = 1; i < blocks.size(); i += 2)
        std::memset (blocks[i], 0xaa, 32);
#endif
}

DOCTEST_NOINLINE void abortOnPurpose()
{
    void (*volatile end)() = &std::abort;
    end();
    end = nullptr; // so that the call isn't the last thing here, which a compiler may jump to
}

// The children's cases, which do nothing in any other run.
TEST_CASE ("The test program as a child: a case that crashes (for the case after it)")
{
    if (isChild ("writes to nowhere on a thread"))
        std::thread (&writeToNowhereOnPurpose).join();

    if (isChild ("overflows the stack"))
        juce::ignoreUnused (useTheStackUpOnPurpose (1));

    if (isChild ("damages the heap"))
        damageTheHeapOnPurpose();

    if (isChild ("frees twice"))
        freeTwiceOnPurpose();

    if (isChild ("indexes past the end"))
        indexPastTheEndOnPurpose();

    if (isChild ("calls nowhere"))
        callNowhereOnPurpose();

    if (isChild ("writes to nowhere, the heap damaged"))
    {
        damageFreeBlocksOnPurpose();
        writeToNowhereOnPurpose();
    }

    // The tests end while the report is being written.
    if (isChild ("writes to nowhere on a thread as the tests end"))
    {
        std::thread (&writeToNowhereOnPurpose).detach();
        juce::ignoreUnused (phazite::test::runTimersUntil (&phazite::test::hasReportedCrash));
    }

    if (isChild ("aborts after the tests"))
        std::atexit (&abortOnPurpose);
}

TEST_CASE ("The test program as a child: a case that passes (for the case after it)")
{
    if (isChild ("passes"))
        CHECK (true);
}

TEST_CASE ("The test program as a child: a case that fails (for the case after it)")
{
    if (isChild ("fails"))
        CHECK (false);
}

TEST_CASE ("The test program as a child: a case that leaks a JUCE object (for the case after it)")
{
    if (isChild ("leaks"))
        juce::ignoreUnused (new juce::XmlElement ("leaked")); // which JUCE's leak detector finds as static objects go
}

TEST_CASE ("The test program ends with its result and all its output, its temporary folder gone, and a leak fails it")
{
    const auto foldersBefore = countTestFolders();

    // All passed: 0, and doctest's last line written.
    const auto passed = runChild ("passes", "The test program as a child: a case that passes*");
    CHECK (passed.exitCode == 0);
    CHECK (passed.output.contains ("Status: SUCCESS!"));
    CHECK (countTestFolders() == foldersBefore);

#if JUCE_WINDOWS
    // On Windows it ends as its last static object goes, before the C runtime's teardown (known bug 182), which exit()
    // would go on to: the marker line, written when exit() goes on past that point, never comes; and it does come when the
    // program is told to end as the runtime would.
    constexpr auto wentOn = "PHAZITE: exit() went on past the end of the tests";
    CHECK_FALSE (passed.output.contains (wentOn));
    const auto asEver = runChild ("passes", "The test program as a child: a case that passes*", true);
    CHECK (asEver.exitCode == 0);
    CHECK (asEver.output.contains (wentOn));
#endif

    // One failed: not 0, and its failure written.
    const auto failed = runChild ("fails", "The test program as a child: a case that fails*");
    CHECK (failed.exitCode != 0);
    CHECK (failed.output.contains ("Status: FAILURE!"));
    CHECK (countTestFolders() == foldersBefore);

#if JUCE_CHECK_MEMORY_LEAKS
    // An object of a class with JUCE_LEAK_DETECTOR left alive: the run fails, as static objects go, and says which.
    const auto leaked = runChild ("leaks", "The test program as a child: a case that leaks*");
    CHECK (leaked.exitCode != 0);
    CHECK (leaked.output.contains ("Status: SUCCESS!")); // its tests passed
    CHECK (leaked.output.contains ("after the tests had ended"));
    CHECK (countTestFolders() == foldersBefore);
#endif
}

// Started by a link's path, a program has above it what the link has, and not what the folder the link leads to has.
TEST_CASE ("The test program runs no test where no folder above it holds the presets, and says so")
{
    phazite::test::TemporaryFolder temp;

    if (temp.folder.isAChildOf (phazite::test::getFactoryPresetsFolder().getParentDirectory().getParentDirectory()))
        return; // the tests' temporary folder is in the source tree itself

    const auto link = temp.folder.getChildFile ("build");
    REQUIRE (phazite::test::linkFolder (link, getTestProgram().getParentDirectory()));
    const auto run =
        runChild ("passes", "The test program as a child: a case that passes*", false, link.getChildFile (getTestProgram().getFileName()));
    REQUIRE (link.deleteFile()); // the link alone
    REQUIRE (getTestProgram().existsAsFile());
    CAPTURE (run.output);
    CHECK (run.exitCode == EXIT_FAILURE);
    CHECK (run.output.contains ("holds resources/presets"));
    CHECK_FALSE (run.output.contains ("Status: SUCCESS!"));
}

// A sanitizer's build reports a crash itself.
#if ((JUCE_WINDOWS && defined(_M_X64)) || JUCE_LINUX) && ! defined(__SANITIZE_ADDRESS__) && ! defined(__SANITIZE_THREAD__)
TEST_CASE ("A test that crashes says where: the function, on whichever thread, and which test case")
{
    struct Crash
    {
        juce::String what;     // the child's
        juce::String function; // it crashes in
        juce::String report;   // what the report calls it
    };

    std::vector<Crash> crashes { { "writes to nowhere on a thread", "writeToNowhereOnPurpose", "CRASH REPORT: SIGSEGV" } };

#if JUCE_WINDOWS
    crashes.push_back ({ "overflows the stack", "useTheStackUpOnPurpose", "CRASH REPORT: the stack overflowed" });
    crashes.push_back ({ "calls nowhere", "callNowhereOnPurpose", "CRASH REPORT: SIGSEGV" });
    crashes.push_back ({ "writes to nowhere on a thread as the tests end", "writeToNowhereOnPurpose", "CRASH REPORT: SIGSEGV" });

    // What doctest hears nothing of.
    crashes.push_back ({ "damages the heap", "damageTheHeapOnPurpose", "CRASH REPORT: Windows found the heap damaged" });
 #ifdef _DEBUG
    crashes.push_back ({ "aborts after the tests", "abortOnPurpose", "CRASH REPORT: the C runtime or the standard library asserted" });
    crashes.push_back ({ "frees twice", "freeTwiceOnPurpose", "CRASH REPORT: the C runtime or the standard library asserted" });
    crashes.push_back (
        { "indexes past the end", "indexPastTheEndOnPurpose", "CRASH REPORT: the C runtime or the standard library asserted" });
 #else
    crashes.push_back ({ "aborts after the tests", "abortOnPurpose", "CRASH REPORT: the program was aborted" });
    crashes.push_back ({ "frees twice", "freeTwiceOnPurpose", "CRASH REPORT: Windows found the heap damaged" });
 #endif
#else
    crashes.push_back ({ "overflows the stack", "useTheStackUpOnPurpose", "CRASH REPORT: SIGSEGV" });
    crashes.push_back ({ "frees twice", "freeTwiceOnPurpose", "CRASH REPORT: SIGABRT" });
#endif

#if JUCE_WINDOWS
    // A Release build has no symbols to name a function by.
    const auto namesFunctions = juce::File::getSpecialLocation (juce::File::currentExecutableFile).withFileExtension ("pdb").existsAsFile();
#else
    const auto namesFunctions = true;
#endif

    for (const auto& crash : crashes)
    {
        CAPTURE (crash.what);
        const auto run = runChild (crash.what.toRawUTF8(), "The test program as a child: a case that crashes*");
        CAPTURE (run.output);
        CHECK (run.output.contains (crash.report));
        CHECK (run.output.contains ("in \"The test program as a child: a case that crashes"));

        if (namesFunctions)
            CHECK (run.output.contains (crash.function));

#if JUCE_WINDOWS
        CHECK (run.exitCode != 0); // on Linux a signal ends it, of which juce::ChildProcess says 0
#endif
    }

#if JUCE_WINDOWS
    // With the heap damaged doctest may crash before it says a word, and so may what finds the functions' names: the report is
    // whole all the same, with places in the program's file for names.
    const auto run = runChild ("writes to nowhere, the heap damaged", "The test program as a child: a case that crashes*");
    const auto place = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFileName() + " + 0x";
    CAPTURE (run.output);
    CHECK (run.output.contains ("CRASH REPORT: "));
    CHECK ((run.output.contains ("writeToNowhereOnPurpose") || run.output.contains (place)));
    CHECK (run.output.contains ("The program's other threads:"));
    CHECK (run.exitCode != 0);
#endif
}
#endif
