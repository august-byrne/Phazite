// SPDX-License-Identifier: AGPL-3.0-or-later
// phazite_song_tests: its main(). It has no player to link, and gives the song no main thread: each of its tests gives one of
// its own (SongAloneTests.cpp). Its options are phazite_tests' (TestMain.cpp).
#include "TestRunner.h"
#include "model/base/RealPath.h"

int main (int argc, char** argv)
{
    return phazite::test::runTests (argc, argv, phazite::getTemporaryFolder()); // as the app takes it (model/base/RealPath.h)
}
