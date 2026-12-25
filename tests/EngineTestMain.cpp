// SPDX-License-Identifier: AGPL-3.0-or-later
// phazite_engine_tests: its main(). It has nothing above the engine to link, so its test files include TestBasics.h, not
// TestHelpers.h, which needs the model. Its options are phazite_tests' (TestMain.cpp).
#include "TestRunner.h"

int main (int argc, char** argv)
{
    return phazite::test::runTests (argc, argv, juce::File::getSpecialLocation (juce::File::tempDirectory));
}
