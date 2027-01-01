// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SharedStems.h"
#include "Export.h"
#include "internal/OpusFile.h"
#include "internal/StemMastering.h"
#include "model/engine/AudioFiles.h"

#include <PhaziteText/model-project.h>
#include <PhaziteText/player-project.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <iterator>
#include <memory>
#include <numeric>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::project;
namespace writing = ::phazite::text::model::project::writing; // what the song's own files say too

namespace
{
    constexpr int bitRates[] { 160, 128, 112, 96 }; // kbit/s, of a stem: each sounds as good as the song at its own, or nearly
    constexpr float unheard = 1.0e-5f;              // 100 dB under full scale
    constexpr double countedShare = 0.05;           // of the work: looking how much of the stems sounds

    using Readers = std::vector<std::unique_ptr<juce::AudioFormatReader>>;
    using Tracks = std::vector<std::unique_ptr<OpusTrack>>;

    std::unique_ptr<juce::AudioFormatReader> openFloats (const juce::File& file)
    {
        juce::WavAudioFormat wav;
        auto stream = std::make_unique<juce::FileInputStream> (file);
        return stream->openedOk() ? makeAudioReader (wav, std::move (stream)) : nullptr;
    }

    // In how many seconds of the song a stem sounds.
    double countSoundingSeconds (juce::AudioFormatReader& stem, juce::int64 length, const std::function<bool()>& shouldStop)
    {
        juce::AudioBuffer<float> second (2, (int) opusSampleRate);
        auto count = 0.0;

        for (juce::int64 at = 0; at < length && ! shouldStop(); at += second.getNumSamples())
        {
            stem.read (&second, 0, second.getNumSamples(), at, true, true); // silence, after its end
            count += second.getMagnitude (0, second.getNumSamples()) > unheard ? 1.0 : 0.0;
        }

        return count;
    }

    // The stems as the song has them, coded, or none if it was told to stop or one couldn't be.
    Tracks codeStems (juce::AudioFormatReader& song, const Readers& stems, int bitRate, engine::Workers& workers,
                      const std::function<bool()>& shouldStop, const std::function<void (double)>& setProgress)
    {
        constexpr int blockSize = StemMastering::blockSize, latency = StemMastering::latency;
        const auto numStems = (int) stems.size();
        const auto end = song.lengthInSamples + latency;
        StemMastering mastering (numStems);
        juce::AudioBuffer<float> songBlock (2, blockSize);
        std::vector<juce::AudioBuffer<float>> blocks (stems.size(), songBlock);
        std::vector<char> coded (stems.size(), 1);
        Tracks tracks;

        for (int i = 0; i < numStems; ++i)
            tracks.push_back (std::make_unique<OpusTrack> (bitRate));

        for (juce::int64 at = 0; at < end; at += blockSize)
        {
            if (shouldStop())
                return {};

            song.read (&songBlock, 0, blockSize, at, true, true);
            runOnWorkers (workers, numStems, [&] (size_t stem) { stems[stem]->read (&blocks[stem], 0, blockSize, at, true, true); });
            mastering.process (songBlock, blocks, workers);

            // What comes out begins before the song, and may go on after it.
            const auto first = (int) std::max<juce::int64> (0, latency - at);
            const auto numSamples = (int) std::min<juce::int64> (blockSize, end - at) - first;
            runOnWorkers (workers, numStems,
                          [&] (size_t stem) { coded[stem] = coded[stem] && tracks[stem]->write (blocks[stem], first, numSamples); });
            setProgress ((double) std::min (at + blockSize, end) / (double) end);
        }

        runOnWorkers (workers, numStems, [&] (size_t stem) { coded[stem] = coded[stem] && tracks[stem]->finish(); });
        return std::all_of (coded.begin(), coded.end(), [] (char is) { return is != 0; }) ? std::move (tracks) : Tracks();
    }
} // namespace

int chooseStemsBitRate (double soundingSeconds, double silentSeconds, juce::int64 mostBytes)
{
    const auto fits = [&] (int bitRate, double room)
    {
        // Silence, with the index, takes about 500 bytes a second, or less.
        const auto sounding = soundingSeconds * bitRate * 1000.0 / 8.0;
        return sounding * (1.0 + room) + (soundingSeconds + silentSeconds) * 500.0 <= (double) mostBytes;
    };

    for (const auto bitRate : bitRates)
        if (fits (bitRate, 0.1))
            return bitRate;

    // With the last one they are made where they may fit: most sounds pack a little better than it says.
    constexpr auto last = bitRates[std::size (bitRates) - 1];
    return fits (last, -0.1) ? last : 0;
}

juce::Result writeSharedStems (const juce::File& song, const std::vector<juce::File>& stems, const juce::File& file, int numThreads,
                               const std::function<bool()>& shouldStop, const std::function<void (double)>& setProgress,
                               juce::int64 mostBytes)
{
    const auto failed = juce::Result::fail (writing::couldntWrite (file.getFileName()));
    const auto cancelled = juce::Result::fail (writing::cancelled);
    const auto songReader = openFloats (song);
    Readers readers;

    for (const auto& stem : stems)
        readers.push_back (openFloats (stem));

    if (songReader == nullptr || readers.empty() || std::find (readers.begin(), readers.end(), nullptr) != readers.end())
        return failed;

    engine::Workers workers;
    workers.setNumThreads (std::max (1, numThreads), engine::Workers::Use::render);
    std::vector<double> sounding (stems.size());
    runOnWorkers (workers, (int) stems.size(),
                  [&] (size_t stem) { sounding[stem] = countSoundingSeconds (*readers[stem], songReader->lengthInSamples, shouldStop); });
    setProgress (countedShare);

    const auto seconds = (double) songReader->lengthInSamples / opusSampleRate * (double) stems.size();
    const auto soundingSeconds = std::min (seconds, std::accumulate (sounding.begin(), sounding.end(), 0.0));

    // At the next lower bit rate once more, where they came out larger than a sound that packs badly.
    const auto first = chooseStemsBitRate (soundingSeconds, seconds - soundingSeconds, mostBytes);

    for (const auto* bitRate = std::find (std::begin (bitRates), std::end (bitRates), first); bitRate != std::end (bitRates); ++bitRate)
    {
        const auto coded = codeStems (*songReader, readers, *bitRate, workers, shouldStop,
                                      [&setProgress] (double done) { setProgress (countedShare + (1.0 - countedShare) * done); });

        if (coded.empty())
            return shouldStop() ? cancelled : failed;

        std::vector<const OpusTrack*> tracks;

        for (const auto& track : coded)
            tracks.push_back (track.get());

        if (measureOpusFile (tracks) > mostBytes)
            continue;

        file.deleteFile();
        juce::FileOutputStream stream (file, 0); // which keeps nothing back, so that each write says whether the disk took it
        return stream.openedOk() && writeOpusFile (stream, tracks) ? juce::Result::ok() : failed;
    }

    return shouldStop() ? cancelled : juce::Result::fail (words::sharing::stemsTooLarge);
}
} // namespace phazite
