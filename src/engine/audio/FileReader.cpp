// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FileReader.h"

#include <vector>

namespace phazite::engine
{
FileReader::FileReader()
    : juce::Thread ("Phazite audio files"),
      files (BySerial { &comparisons })
{
    startThread (juce::Thread::Priority::high);
}

FileReader::~FileReader()
{
    // Woken, and waited for however long the chunk it reads takes: never ended by force, which can leave a lock it held
    // held for ever.
    signalThreadShouldExit();
    added->signal();
    stopThread (-1);
}

void FileReader::add (const std::shared_ptr<AudioFile>& file)
{
    {
        const std::lock_guard lock (mutex);
        files.try_emplace (file->getSerial(), file);
    }

    file->setWake (added);
    added->signal();
}

std::uint64_t FileReader::countComparisons()
{
    const std::lock_guard lock (mutex);
    return comparisons;
}

void FileReader::waitUntilCaughtUp()
{
    const auto ticket = asked.fetch_add (1) + 1;
    added->signal();

    while (caughtUp.load() < ticket)
        roundDone.wait (-1);
}

void FileReader::run()
{
    std::vector<std::shared_ptr<AudioFile>> reading;

    while (! threadShouldExit())
    {
        const auto askedBefore = asked.load();

        {
            const std::lock_guard lock (mutex);
            std::erase_if (files, [] (const auto& entry) { return entry.second.expired(); });

            for (const auto& [serial, file] : files)
                if (auto held = file.lock())
                    reading.push_back (std::move (held));
        }

        // What a jump landed in, in every file, ahead of all else (known bug 36: it waited for a chunk of each other file);
        // then a chunk of each file at a time, round them all, until none has anything to read; then a look every 20 ms
        // (where a longer file plays moves on), or at once when a file comes or a jump wants one read. After each chunk read
        // ahead, what is wanted first again: what a voice that began meanwhile wants waits behind one read, not a round of
        // them (RecordingFile.h: the head's length).
        const auto readWanted = [&reading]
        {
            auto readOne = false;

            for (const auto& each : reading)
                readOne = each->readWanted() || readOne;

            return readOne;
        };

        auto readAny = readWanted();

        if (! readAny)
        {
            for (const auto& file : reading)
            {
                if (file->readNext())
                {
                    readAny = true;
                    readWanted();
                }
            }
        }

        reading.clear(); // the last hold on a file a plan has let go of goes here, off the audio thread

        if (! readAny)
        {
            caughtUp.store (askedBefore);
            roundDone.signal();
            added->wait (20);
        }
    }
}
} // namespace phazite::engine
