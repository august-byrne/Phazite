// SPDX-License-Identifier: AGPL-3.0-or-later
// An instrument the SFZ reader made (model/devices/Sfz.h), checked as anything it reads must be, whoever wrote the text:
// every region's index of a sound file in range; every number finite and within its field's range (Sfz.h's), every range
// of keys, velocities and random numbers with its low end at or below its high; every sound file's path once, and one
// that isAllowedPath() takes as it is; the lists sorted by name, each name once, each count above 0, within the limits;
// and nothing but the problem where there is one. A second statement of what the reader keeps, written on its own, for
// the reader's tests (SfzReaderTests.cpp) and the fuzzer (FuzzTests.cpp). And the instruments' texts those tests read,
// written for them (no one's instrument copied).
#pragma once

#include "model/devices/Sfz.h"

#include <map>
#include <string>
#include <vector>

namespace phazite::test
{
// The instrument's problems as lines, each starting with what it is about; empty for none.
std::string checkSfzInstrument (const sfz::Instrument&, const sfz::Limits& = {});

// An instrument's main text and the files it includes, by their paths from the main file's folder.
struct SfzText
{
    std::string main;
    std::map<std::string, std::string> files;
};

// The includes of an SfzText's files.
sfz::Includes includesOf (const SfzText&);

// Makes a FIFO (a named pipe that blocks whoever opens it to read until someone opens it to write) at a file's place, where
// the system makes them (Linux, macOS); false where it doesn't or couldn't.
bool makeFifo (const juce::File&);

// A text shaped as a grand piano's instrument is (SfzReaderTests.cpp says what it holds), and a few smaller ones of other
// shapes: a drum kit with keyswitches and round robins, one with every opcode Phazite reads, one that isn't UTF-8.
SfzText getPianoLikeSfz();
std::vector<SfzText> getSfzTestTexts();
} // namespace phazite::test
