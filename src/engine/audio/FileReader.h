// SPDX-License-Identifier: AGPL-3.0-or-later
// The thread that reads the audio files Phazite's engine plays (AudioFile.h), ahead of the audio thread, which never waits
// for the disk. It reads the files of the plans it is given, as long as any plan plays them, and the recordings of the
// instruments its engine plays (RecordingFile.h), as long as their instruments live. What it reads first in each round is
// what each file wants first (a jump's landing, the next stretch of a recording a voice began to read); then a chunk of each
// file in turn, after each of which what is wanted first is read again, so that it waits behind one read at most.
#pragma once

#include "AudioFile.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

namespace phazite::engine
{
class FileReader : private juce::Thread
{
public:
    FileReader();
    ~FileReader() override;

    // Message thread: a file a plan plays, read from now on until nothing holds it any more; it wakes this thread for what
    // it wants read first (AudioFile::want()). Found among those it reads by its serial, in a time that grows with the
    // logarithm of their number: an instrument adds its hundreds of recordings one by one.
    void add (const std::shared_ptr<AudioFile>&);

    // For a test whose engine plays faster than real time: waits until this thread, woken at once, has gone round every
    // file with nothing to read, after it was asked (what plays now read as far ahead as each file reads). Never while what
    // this thread reads is held back.
    void waitUntilCaughtUp();

    // How many times add() compared two files' serials, since this was made: for a test.
    std::uint64_t countComparisons();

private:
    // The files it reads, by their serials (AudioFile::getSerial(), never another file's), comparisons counted.
    struct BySerial
    {
        std::uint64_t* comparisons = nullptr;

        bool operator() (std::uint64_t a, std::uint64_t b) const noexcept
        {
            ++*comparisons;
            return a < b;
        }
    };

    std::mutex mutex;
    std::uint64_t comparisons = 0;
    std::map<std::uint64_t, std::weak_ptr<AudioFile>, BySerial> files;                          // its order given in the constructor
    const std::shared_ptr<juce::WaitableEvent> added = std::make_shared<juce::WaitableEvent>(); // a file, or a want
    std::atomic<std::uint64_t> asked { 0 }, caughtUp { 0 };                                     // waitUntilCaughtUp()'s
    juce::WaitableEvent roundDone;

    void run() override;
};
} // namespace phazite::engine
