// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Transients.h"
#include "devices/sampler/SampleAnalysis.h"
#include "internal/AudioWork.h"
#include "model/engine/AudioFiles.h"

#include <algorithm>
#include <cmath>
#include <juce_audio_formats/juce_audio_formats.h>
#include <limits>
#include <utility>

namespace phazite
{
Transients::Transients()
    : juce::Thread ("Phazite transients")
{
    addFileIdentityListener (*this);
}

Transients::~Transients()
{
    removeFileIdentityListener (*this);
    signalThreadShouldExit();
    wake.signal();
    // A long file's analysis finishes first: never ended by force, which can leave a lock it held held for ever.
    stopThread (-1);
}

juce::String Transients::getKey (const juce::File& file)
{
    // What an ask of the disk on the message thread last found (what plays asks about the files its clips play), or else
    // what the thread found as it analysed the file, which is kept as the one known from then on, so that an ask that
    // finds the file changed later tells of it (fileIdentityChanged()): none for a file neither has asked about. Under the
    // lock.
    const auto read = readKeys.find (file.getFullPathName());

    if (auto known = findKnownFileIdentity (file); known.isNotEmpty())
    {
        if (read != readKeys.end())
            readKeys.erase (read); // known otherwise by now

        return known;
    }

    if (read == readKeys.end())
        return {};

    const auto key = read->second;
    keepFileIdentity (file, key);
    readKeys.erase (read);
    return key;
}

void Transients::fileIdentityChanged (const juce::File& file)
{
    // Written again: what was found in it goes, and the next find() looks at it again, by its identity now, which is known.
    const auto path = file.getFullPathName();
    const auto start = path + "|";
    const std::scoped_lock scoped (lock);
    readKeys.erase (path);

    for (auto i = found.begin(); i != found.end();)
        i = i->first.startsWith (start) ? found.erase (i) : std::next (i);
}

std::optional<std::vector<double>> Transients::find (const juce::File& file)
{
    {
        const std::scoped_lock scoped (lock);
        const auto key = getKey (file);

        if (const auto hit = key.isNotEmpty() ? found.find (key) : found.end(); hit != found.end())
            return hit->second;

        // Once: not again while it waits, nor while it is being analysed. With the key it is asked for by, if any, which
        // the thread finds on the disk otherwise.
        if (file != analysing && std::none_of (waiting.begin(), waiting.end(), [&file] (const Waiting& each) { return each.file == file; }))
            waiting.push_back ({ file, key });
    }

    if (! isThreadRunning())
        startThread (juce::Thread::Priority::low);

    wake.signal();
    return std::nullopt;
}

std::optional<std::vector<double>> Transients::lookUp (const juce::File& file)
{
    const std::scoped_lock scoped (lock);

    if (const auto key = getKey (file); key.isNotEmpty())
        if (const auto hit = found.find (key); hit != found.end())
            return hit->second;

    return std::nullopt;
}

void Transients::keep (const juce::File& file, const std::vector<double>& hits)
{
    const std::scoped_lock scoped (lock);

    // A file no one has asked about has no key to keep them by: the thread finds them again if they are asked for.
    if (const auto key = getKey (file); key.isNotEmpty())
    {
        std::erase_if (waiting, [&file] (const Waiting& each) { return each.file == file; });
        found[key] = hits;
    }
}

std::optional<std::vector<double>> Transients::analyse (const juce::File& file, const std::function<bool()>& shouldStop,
                                                        const std::function<void (float)>& progress, juce::int64* framesKept)
{
    std::vector<double> hits;
    const auto reader = makeAudioReader (file);

    if (framesKept != nullptr)
        *framesKept = 0;

    if (reader == nullptr || ! (reader->sampleRate > 0.0) || reader->lengthInSamples <= 0 || reader->numChannels == 0
        || reader->numChannels > 64)
        return hits;

    // As much as longestSeconds, a second at a time, so that it can stop between them; its channels mixed as the onsets'
    // detection mixes them, and a rate over keptRate kept at a share of it (each so many frames averaged), so that what it
    // keeps is at most longestSeconds at keptRate, whatever the file says. Silence, but for the first second after a sound, is
    // kept only as a sound follows it: it is a pause then, and else a file's silent end, or what a reader makes up where a
    // header says that the file is longer than it is. Nor is any sound looked for after more of it than mostHeldBack, as a few
    // bytes can say hours of it, in many channels.
    constexpr float quietest = 1.0e-7f;           // no hit is found of less (devices::detectOnsets()); an Opus file's silence isn't zero
    constexpr juce::int64 mostHeldBack = 1 << 28; // samples, each channel's: over 11 minutes in stereo at 192 kHz
    const auto every = std::max (1, (int) std::ceil (reader->sampleRate / keptRate));
    const auto rate = reader->sampleRate / every;
    const auto frames = std::min (reader->lengthInSamples, (juce::int64) (longestSeconds * reader->sampleRate));
    const auto channels = (int) reader->numChannels;
    const auto piece = juce::jlimit (4096, 1 << 20, (int) reader->sampleRate / every * every);
    const auto bytesPerFrame = (juce::int64) channels * std::max (1, (int) reader->bitsPerSample / 8);
    const auto share = 1.0f / (float) channels;
    juce::AudioBuffer<float> read (channels, piece);
    // What it will hold, at most, held at once, and written straight into: no growing, nothing copied after.
    const auto most = (int) std::min ((juce::int64) (keptRate * longestSeconds), frames / every + 1);
    juce::AudioBuffer<float> audio (1, std::max (1, most));
    auto* kept = audio.getWritePointer (0);
    auto count = 0, numHeldBack = 0;
    auto wasSilent = true;

    for (juce::int64 start = 0; start < frames; start += piece)
    {
        if (shouldStop != nullptr && shouldStop())
            return std::nullopt;

        const auto length = (int) std::min ((juce::int64) piece, frames - start);

        if (! reader->read (&read, 0, length, start, true, true))
            read.clear (0, length);

        AudioWork::noteRead (length * bytesPerFrame);

        if (progress != nullptr)
            progress (0.5f * (float) ((double) (start + length) / (double) frames)); // then the hits are found

        const auto isSilent = read.getMagnitude (0, length) < quietest;

        if (std::exchange (wasSilent, isSilent) && isSilent)
        {
            numHeldBack += length / every;

            if ((juce::int64) numHeldBack * every * channels > mostHeldBack)
                break;

            continue;
        }

        for (; numHeldBack > 0; --numHeldBack)
            if (count < most)
                kept[count++] = 0.0f;

        for (int i = 0; i + every <= length; i += every)
        {
            auto sum = 0.0f;

            for (int k = 0; k < every; ++k)
            {
                auto mixed = 0.0f;

                for (int channel = 0; channel < channels; ++channel)
                    mixed += read.getSample (channel, i + k) * share;

                sum += mixed;
            }

            if (count < most)
                kept[count++] = sum / (float) every;
        }
    }

    if (framesKept != nullptr)
        *framesKept = count;

    if (count == 0)
        return hits;

    audio.setSize (1, count, true, false, true); // what it read, kept where it is

    const auto onsets = devices::detectOnsets (audio, rate, shouldStop);

    if (shouldStop != nullptr && shouldStop())
        return std::nullopt;

    for (const auto& onset : onsets)
        hits.push_back ((double) onset.sample / rate);

    if (progress != nullptr)
        progress (1.0f);

    return hits;
}

void Transients::run()
{
    while (! threadShouldExit())
    {
        Waiting next;

        {
            const std::scoped_lock scoped (lock);

            if (! waiting.empty())
            {
                next = waiting.front();
                waiting.erase (waiting.begin());
            }

            analysing = next.file;
        }

        // Nothing to do: it sleeps until a file comes (find()) or it is stopped (the destructor), each of which wakes it; a
        // wake that comes before it waits is kept for the wait.
        if (next.file == juce::File())
        {
            wake.wait (-1.0);
            continue;
        }

        // A file asked for without a key is known by what the disk says of it here, outside the lock, as it is analysed.
        const auto readKey = next.key.isEmpty() ? readFileIdentity (next.file) : juce::String();
        auto hits = analyse (next.file, [this] { return threadShouldExit(); });
        ++analysed;
        const std::scoped_lock scoped (lock);

        if (readKey.isNotEmpty())
            readKeys[next.file.getFullPathName()] = readKey;

        if (hits.has_value())
            found[next.key.isNotEmpty() ? next.key : readKey] = std::move (*hits);

        analysing = juce::File();
    }
}
} // namespace phazite
