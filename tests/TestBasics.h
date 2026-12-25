// SPDX-License-Identifier: AGPL-3.0-or-later
// doctest, and what the tests' runner (TestRunner.cpp) has for a test: the part of TestHelpers.h, which includes it, that needs
// nothing of Phazite's.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>

// doctest (external/doctest), whose warnings are off as a system header.
#include <doctest/doctest.h>

namespace phazite::test
{
// The system's temporary folder, which other programs share. The tests' temporary folder (juce::File::tempDirectory) is
// a folder in it of this test program's own, made by TestRunner.cpp: CTest runs a test program for each test file, several
// at once, and the tests give what they write there fixed names.
juce::File getSystemTemporaryFolder();

// How long a test waits for something it waits on to happen, unless it says otherwise: two minutes, which only a hang
// reaches. A test waits for a condition, never for a time, so that a machine busy with other work (ctest runs four test
// files at once, CI's sanitizers run slowly) slows it rather than fails it; and a short limit is kept only where how soon
// is what is tested, and says so. Eight minutes with MSVC's AddressSanitizer (windows-asan, a Debug build), where what
// takes seconds takes minutes: its first run stretched a loop for more than two (StatusBarTests, 2026-11-15).
#if defined(_MSC_VER) && defined(__SANITIZE_ADDRESS__)
inline constexpr int hangTimeout = 480000;
#else
inline constexpr int hangTimeout = 120000;
#endif

// The tests have no message loop, but some engine work happens on the message thread's timers (finding
// MIDI devices, for example). This runs the timers that are due, as the loop would, until the
// condition holds. Returns false if it still doesn't after timeoutMilliseconds.
bool runTimersUntil (const std::function<bool()>& condition, int timeoutMilliseconds = hangTimeout);

// While one lives, a JUCE assertion at this place (JUCE's file and line, "juce_ValueTree.cpp:569"; for an assertion
// written over several lines its first and last, "juce_Time.cpp:170-175", as compilers differ in which they give) doesn't
// fail the test it fires in (TestRunner.cpp fails a test for any other): for a test that makes, on purpose, the very fault
// JUCE asserts against. Several places are named with | between them. Made on the test's own thread, on any thread an
// assertion fires on (an audio thread's too); one made while another lives adds its places to the other's, for as long as
// it lives, and goes first.
class ExpectedAssertion
{
public:
    explicit ExpectedAssertion (const char* place);
    ~ExpectedAssertion();

    // How often it fired while this lived, at this one's places (an assertion at the places of several living counts for
    // the one made last): none in a build without JUCE's assertions.
    int getCount() const;

private:
    size_t level = 0; // its place among those living, the first 0

    ExpectedAssertion (const ExpectedAssertion&) = delete;
    ExpectedAssertion& operator= (const ExpectedAssertion&) = delete;
};

// How many JUCE assertions have fired on audio threads since the tests started (TestRunner.cpp): a block of the tests' audio
// device, the engine's workers. The assertion net notes each there without a lock or an allocation of its own, and fails
// the test it fired in from the test's thread; what JUCE's logAssertion() allocated for its message is left out of the
// real-time audit's counts, which say that an assertion fired instead (known bug 153).
int getNumAudioThreadAssertions();
} // namespace phazite::test
