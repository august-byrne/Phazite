// SPDX-License-Identifier: AGPL-3.0-or-later
// phazite_tests: its main(), which runs the tests (TestRunner.h) with the engine context they share and as the environment asks,
// and the listener that has what the model works out compared, in every test, with what the code it replaced would (ApplyAlike.h,
// MergeAlike.h, ReferenceSplitter.h).
// Run all tests with `ctest --preset <preset>`, or run the executable directly for doctest's options,
// e.g. `phazite_tests --test-case="*project*"` or `phazite_tests --help`.
#include "ApplyAlike.h"
#include "HelperWindows.h"
#include "MergeAlike.h"
#include "ReferenceSplitter.h"
#include "TestBasics.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestRunner.h"
#include "player/engine/EngineContext.h"
#include "player/engine/internal/EngineContext.h"
#include "player/plugins/internal/PluginHost.h"
#include "services/AudioToMidi.h"
#include "services/Download.h"
#include "services/JuceMainThread.h"
#include "services/Library.h"
#include "song/base/RealPath.h"
#include "song/base/internal/SongValues.h"
#include "song/devices/SamplerInstrumentModel.h"
#include "song/project/ProjectContents.h"
#include "song/versions/internal/SongMerge.h"
#include "song/versions/internal/SongPieces.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
phazite::EngineContext* testEngineContext = nullptr;

// Has each ask of the order of their tracks the songs keep compared with one made afresh (song/base/internal/SongValues.h:
// getTrackOrder()), which asserts where they differ, in every test case but those that time or count what they do (the
// benchmarks, the benchmark gates, the long run and the performance gates).
struct ComparisonListener final : public doctest::IReporter
{
    explicit ComparisonListener (const doctest::ContextOptions&) {}

    void test_case_start (const doctest::TestCaseData& data) override
    {
        currentName = data.m_name;

        // Nor in the performance gates, which count the work Phazite does (the checks would count with it): each of those
        // compares its songs' orders at its end instead (TestTracks.h: holdsExactTrackOrder()).
        const std::string suite = data.m_test_suite != nullptr ? data.m_test_suite : "";
        const auto isGate = std::string (data.m_name).rfind ("Performance gate:", 0) == 0;
        const auto check = ! isGate && suite != "benchmark" && suite != "benchmark-gate" && suite != "long-run";
        phazite::SongValues::setCheckingTrackOrder (check);

        // And each song's state cut into a version's pieces, compared with a second writer's pieces of its tree
        // (SongPieces.h: setSplitReference(); ReferenceSplitter.h).
        phazite::setSplitReference (check ? &phazite::test::splitStateAsReference : nullptr);

        // And each call that makes a song like another compared with the tree form (ApplySong.h: setApplyReference();
        // ApplyAlike.h).
        phazite::setApplyReference (check ? &phazite::test::compareWithReference : nullptr);

        // And each merge of three songs' states compared with the merge of their trees (SongMerge.h: setMergeReference();
        // MergeAlike.h).
        phazite::setMergeReference (check ? &phazite::test::compareMergeWithReference : nullptr);

        // Those comparisons' differences counted since the last test case ended came after it: they fail the run.
        noteDifferences ("after \"" + lastEnded + "\" ended");
    }

    // A comparison's difference counted while a test case ran fails the run as the case ends, naming it (or after it ended), in every build:
    // by the comparisons' counts, which go up on any thread, and not by an assertion alone, which only a debug build has (a
    // merge's preview and a merge waiting read again are compared on the history's thread: MergeAlike.h). The applies are the
    // message thread's, whose differences fail at once (ApplyAlike.h), counted here alike.
    std::uint64_t mergesDiffering = phazite::test::countMergesDiffering(), appliesDiffering = phazite::test::countAppliesDiffering();
    std::string currentName, lastEnded = "the start";

    // The differences counted since the counts were last read: none, or a line saying how many of each.
    std::string takeDifferences()
    {
        const auto merges = phazite::test::countMergesDiffering(), applies = phazite::test::countAppliesDiffering();
        std::string found;

        if (merges != mergesDiffering)
            found += std::to_string (merges - mergesDiffering) + " merges differing from their tree form ";

        if (applies != appliesDiffering)
            found += std::to_string (applies - appliesDiffering) + " calls that make a song like another differing from their tree form ";

        mergesDiffering = merges;
        appliesDiffering = applies;
        return found;
    }

    void noteDifferences (const std::string& when)
    {
        if (const auto found = takeDifferences(); ! found.empty())
            phazite::test::failRun (found + when + " (tests/MergeAlike.h, tests/ApplyAlike.h; what differs is in the log)");
    }

    void test_case_end (const doctest::CurrentTestCaseStats&) override
    {
        // doctest has counted the test case passed or failed before it says the case ended (doctest.h: finalizeTestCaseData()
        // before test_case_end), so a check failed here is printed with the case but counts nowhere: failRun() fails the run,
        // with the case named.
        if (const auto found = takeDifferences(); ! found.empty())
        {
            const auto line =
                found + "in the test case \"" + currentName + "\" (tests/MergeAlike.h, tests/ApplyAlike.h; what differs is in the log)";
            ADD_FAIL_CHECK_AT (__FILE__, __LINE__, line);
            phazite::test::failRun (line);
        }

        lastEnded = currentName;
    }

    void report_query (const doctest::QueryData&) override {}
    void test_run_start() override {}
    void test_run_end (const doctest::TestRunStats&) override { noteDifferences ("after \"" + lastEnded + "\", the last, ended"); }
    void test_case_reenter (const doctest::TestCaseData&) override {}
    void test_case_exception (const doctest::TestCaseException&) override {}
    void subcase_start (const doctest::SubcaseSignature&) override {}
    void subcase_end() override {}
    void log_assert (const doctest::AssertData&) override {}
    void log_message (const doctest::MessageData&) override {}
    void test_case_skipped (const doctest::TestCaseData&) override {}
};

// Before the net's, as doctest tells a listener of a higher priority first: the net closes the test case.
DOCTEST_REGISTER_LISTENER ("phazite-comparisons", 2, ComparisonListener);
} // namespace

phazite::EngineContext& phazite::test::getEngineContext()
{
    jassert (testEngineContext != nullptr);
    return *testEngineContext;
}

namespace
{
// Waits, up to the tests' hang limit, for the threads that nothing else waits for to end; false, said, if any is still under
// way then (a test that left one held).
bool waitForThreadsLeftToEnd()
{
    const auto left = []
    {
        return phazite::Library::getWalksUnderWay() + phazite::Library::endListingsLeftBehind()
               + phazite::MissingAudioCheck::getChecksUnderWay() + phazite::AudioToMidi::getReadersUnderWay();
    };

    if (phazite::test::runTimersUntil ([&left] { return left() == 0; }))
        return true;

    std::fprintf (
        stderr,
        "%d of the library's walks and listings left behind, the missing files' checks and the readers of clips to convert were still "
        "under way as the tests ended.\n",
        left());
    std::fflush (stderr);
    return false;
}

// Runs the tests of phazite_tests with the engine context they share, and as the environment asks.
int runWithEngineContext (const phazite::test::TestRun& run)
{
    phazite::useJuceMainThread();
    phazite::test::ignoreXErrors();
    phazite::test::makeWindowStateNames();

    // Without the presets a song's devices play their default sounds and nothing says so: what a test measures of it is another
    // song's (Check Mix's limits were first set on such, 2027-01-01).
    const auto presets = phazite::test::getFactoryPresetsFolder();

    if (! presets.isDirectory())
    {
        std::fprintf (stderr,
                      "No folder above %s holds resources/presets: the tests run from a build inside the source tree. Where the build's "
                      "folder is a link, start them from the tree, not from within that folder: Git Bash then starts them by the path it "
                      "leads to.\n",
                      juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName().toRawUTF8());
        std::fflush (stderr);
        return EXIT_FAILURE;
    }

    phazite::setOwnInstrumentsFolder (presets.getSiblingFile ("instruments"));

    // Asked: the whole run as where Phazite can't use the web (a Linux without libcurl), on any system
    // (services/Download.h: setActingWithoutWeb()), so that the tests show here what fails only there.
    if (juce::SystemStats::getEnvironmentVariable ("PHAZITE_TEST_NO_WEB", {}).isNotEmpty())
        phazite::Download::setActingWithoutWeb (true);

    // Audio is processed on one thread only, the one that calls the hosted device: the real-time
    // audit attributes everything that happens during processing to that thread.
    const auto engineContext = phazite::createEngineContext ({ .numAudioThreads = 1 });
    testEngineContext = engineContext.get();

    // Plug-ins in helpers start the tests' helper, which hosts the tests' stand-ins too (host/TestPlugins.h).
    phazite::getPluginHost (*engineContext).setHelperProgram (juce::File (PHAZITE_TEST_HOST));

    // As on a machine without a screen, such as CI's Linux ones: JUCE knows of no display (UiTestHelpers.h: ScopedDisplay).
    if (juce::SystemStats::getEnvironmentVariable ("PHAZITE_TEST_NO_DISPLAY", {}).isNotEmpty())
        const_cast<juce::Displays&> (juce::Desktop::getInstance().getDisplays()).displays.clear();

    auto result = run();

    // What fades still, as the image of something dragged does for a moment once it is let go: gone while its window can go.
    // JUCE workaround T18 (docs/juce-workarounds.md).
    juce::Desktop::getInstance().getAnimator().cancelAllAnimations (false);

    // What runs on after what started it went, ended before the program does: the library's walks left stuck as their
    // library went (its going waits for the others), the listings a library gone left behind with a stuck read
    // (Library::endListingsLeftBehind()) and the missing files' checks, which nothing waits for (services/Library.h,
    // song/project/ProjectContents.h). One still unwinding as static objects go trips JUCE's leak detector (a walk and a
    // check each run on a thread of its own, runLeftBehind(); a listing's read on a juce::Thread of its jobs'), which
    // fails the run after main() has returned.
    if (! waitForThreadsLeftToEnd() && result == 0)
        result = EXIT_FAILURE;

    testEngineContext = nullptr;

    return result;
} // the engine context is destroyed here, before JUCE shuts down
} // namespace

int main (int argc, char** argv)
{
    // The temporary folder spelled as the file system does (song/base/RealPath.h), as the app takes it: Windows may spell TEMP
    // with short (8.3) names.
    return phazite::test::runTests (argc, argv, phazite::getTemporaryFolder(), runWithEngineContext);
}
