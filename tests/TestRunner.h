// SPDX-License-Identifier: AGPL-3.0-or-later
// What a test program's main() runs its tests with: doctest inside a JUCE environment, with the nets that hold for every test.
// What one program's tests share besides, its main() sets up about their run.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <string>

namespace phazite::test
{
// Runs the tests that doctest's options choose, and returns doctest's result.
using TestRun = std::function<int()>;

// Runs this program's tests, and returns its exit code, for main() to return at once. They run on this thread, JUCE's message
// thread meanwhile. A JUCE assertion fails the test it fires in. Their temporary folder is one of this program's own in the
// system's, which is given. Where the tests share something, a function that is given too makes it, runs them, takes it down
// again and returns the exit code; JUCE is there from its start to its end.
int runTests (int argc, char** argv, const juce::File& temporaryFolder, const std::function<int (const TestRun&)>& around = {});

// Fails the run, for what is found when no test case can fail by it any more. The line is written to stderr as the run ends.
// Any thread.
void failRun (const std::string& line);
} // namespace phazite::test
