// SPDX-License-Identifier: AGPL-3.0-or-later
// A small mutation fuzzer that runs in every test run: valid files (the golden files, presets that ship, what Phazite
// writes) damaged in many ways, each fed to a reader, which must refuse it or read it into something that holds together.
// It never crashes, hangs, asserts (TestMain.cpp fails a test whose code makes JUCE assert), reads out of bounds or
// allocates without bound, which the test process shows by dying, by a failed check, or under the sanitizers.
//
// Each case has a seed of its own (from its name) and runs a fixed number of rounds, round r from the seed plus r, so that
// a failure happens again exactly: it prints the case, the seed and the round, and writes what was fed to the reader into
// the golden tests' actual folder (GoldenFiles.h: getActualFolder()). The environment variables:
//   PHAZITE_FUZZ_TIMES    how many times over each case runs its own rounds (a nightly run: 30; 10,000 at most)
//   PHAZITE_FUZZ_ROUND    one round alone, to run again the one that failed
// A case's own count of rounds is small where a round costs much (a round costs what its seed weighs, and what its reader
// does with it: a control message a few microseconds, a song into a project's versions more than a second), and its seeds
// small, so that the default run of the file stays at a few minutes in Debug and under the sanitizers (ctest gives a file
// ten minutes). So a longer run multiplies each case's own count, which keeps each case's share of the default run's time,
// where one count of rounds for every case gave the costly ones days (the nightly's 20,000, 2026-12-04).
#pragma once

#include "TestHelpers.h"

#include <functional>
#include <string>
#include <vector>

namespace phazite::test::fuzz
{
// What each round damages: bytes alone (any file), or, as well, what text holds (XML's elements and attributes, JSON's
// objects and arrays), which reaches the readers past their parsers.
enum class Shape
{
    bytes,
    xml,
    json
};

// The ways a file is damaged, chosen by a random number generator of the round's seed.
class Mutator
{
public:
    explicit Mutator (juce::int64 seed)
        : random (seed)
    {
    }

    juce::MemoryBlock mutate (const juce::MemoryBlock&, Shape);

    // One way each; mutate() takes one to three of them in a row.
    juce::MemoryBlock mutateBytes (const juce::MemoryBlock&);
    juce::String mutateXml (const juce::String&);
    juce::String mutateJson (const juce::String&);

    // A number taken to an edge: 0, -1, the largest and smallest of each integer type, a double's extremes, not a number and
    // infinity (as text).
    juce::String makeExtremeNumber();

    // Text a reader might trip on: very long, a path outside, a network path, characters XML can't hold.
    juce::String makeAwkwardText();

    juce::Random random;
};

// The rounds a case runs: its own, PHAZITE_FUZZ_TIMES times over.
int getRounds (int ownRounds);

// What a reader made of one input: empty if it held (refused the input, or read it into something consistent), else what
// went wrong.
using Reader = std::function<std::string (const juce::MemoryBlock&)>;

// Runs a case: for each round, one of the seeds, damaged, fed to the reader. A failure fails the test with the case's name,
// its seed, the round and what went wrong, and writes what was fed into the actual folder. Returns how many inputs the
// reader refused or took, for the case to say.
struct Totals
{
    int rounds = 0, failures = 0;
};

Totals run (const juce::String& name, const std::vector<juce::MemoryBlock>& seeds, Shape, int ownRounds, const Reader&);

// The same, for a case that damages what it feeds itself (one file of several, one piece of a song's), from the round's
// mutator: each round returns what went wrong, or nothing, and sets what it fed, which a failure writes.
using Round = std::function<std::string (Mutator&, juce::MemoryBlock& fed)>;
Totals runRounds (const juce::String& name, int ownRounds, const Round&);

// The first problems of a list, as one line; none for none.
std::string joinProblems (const std::vector<std::string>&);

juce::MemoryBlock toBlock (const juce::String&); // the bytes the text holds, UTF-8 or not

// A text read by JUCE's reader of XML, as the tests use it on texts the fuzzer made: none for a text that reader can't be
// handed (Fuzzer.cpp: one that holds a hexadecimal character reference without its end, past which it reads).
std::unique_ptr<juce::XmlElement> parseXmlWithJuce (const juce::String& text);
} // namespace phazite::test::fuzz
