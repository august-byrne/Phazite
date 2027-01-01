// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ClipAudio.h"
#include "engine/audio/Resampler.h"
#include "internal/AudioClips.h"
#include "internal/AudioWork.h"
#include "internal/ClipRenders.h"
#include "internal/Clips.h"
#include "model/base/MainThread.h"
#include "model/engine/AudioFiles.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <PhaziteText/model-arrangement.h>
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace phazite
{
namespace words = ::phazite::text::model::arrangement;

namespace
{
    // How far two times of one clip may differ and still be the same: far less than a sample.
    constexpr double sameTime = 1.0e-6;

    // What gets each piece of the sound as it is read: at most a second of it, in the file's channels.
    using TakePiece = std::function<void (const juce::AudioBuffer<float>& piece, int frames)>;

    // What the pieces are of, told before the first of them.
    struct Shape
    {
        double sampleRate = 0.0;
        int channels = 0;
        int frames = 0; // in all
        int most = 0;   // in a piece, at most
    };

    juce::Result cantRead (const ClipAudioSource& source)
    {
        return juce::Result::fail (words::clipAudio::cantRead (source.name));
    }

    // Reads what the clip plays a second at a time, so that it can stop between them, the render it plays made first where it
    // isn't there. What it reads past the file's end is silence.
    juce::Result readPieces (const ClipAudioSource& source, const ClipAudioStop& shouldStop, const ClipAudioProgress& progress,
                             const std::function<void (const Shape&)>& begin, const TakePiece& take)
    {
        jassert (! isMainThread());
        const auto stops = [&shouldStop] { return shouldStop != nullptr && shouldStop(); };

        if (source.length > longestClipAudio)
            return juce::Result::fail (words::clipAudio::tooLong (source.name, juce::roundToInt (longestClipAudio / 60.0)));

        // The render takes far longer than reading it: it has the first nine tenths of the progress where there is one to make.
        const auto rendering = source.render != nullptr ? 0.9 : 0.0;

        if (source.render != nullptr)
        {
            // What the project's background threads look for next finds it there and has it played (ClipRenders.h), so nothing is
            // announced here.
            const auto made = makeClipRenders ({ *source.render }, shouldStop,
                                               [&progress, rendering] (double done)
                                               {
                                                   if (progress != nullptr)
                                                       progress (done * rendering);
                                               });

            if (stops())
                return juce::Result::fail ({});

            if (made.isEmpty())
                return cantRead (source);
        }

        const auto reader = makeAudioReader (source.file);

        if (reader == nullptr || reader->numChannels > 64)
            return cantRead (source);

        const auto rate = reader->sampleRate;
        const auto first = (juce::int64) std::llround (source.offset * rate);
        const auto channels = (int) reader->numChannels;
        const auto frames = (int) std::llround (std::min (source.length * rate, 2.0e9));

        if (frames <= 0)
            return cantRead (source);

        const auto most = juce::jlimit (4096, 1 << 20, (int) rate);
        begin ({ rate, channels, frames, most });
        const auto bytesPerFrame = (juce::int64) channels * std::max (1, (int) reader->bitsPerSample / 8);
        juce::AudioBuffer<float> piece (channels, most);

        for (int at = 0; at < frames; at += most)
        {
            if (stops())
                return juce::Result::fail ({});

            const auto count = std::min (most, frames - at);
            piece.clear();

            if (! reader->read (&piece, 0, count, first + at, true, true))
                return cantRead (source);

            AudioWork::noteRead (count * bytesPerFrame);
            clearWhatIsNotSound (piece); // a float file can hold what isn't sound
            take (piece, count);

            if (progress != nullptr)
                progress (rendering + (1.0 - rendering) * (double) (at + count) / (double) frames);
        }

        return juce::Result::ok();
    }
} // namespace

std::optional<ClipAudioSource> takeClipAudio (const ProjectContext& context, ClipID clip)
{
    jassert (isMainThread());
    const auto* song = findSong (context);
    const auto value = song != nullptr ? getClipValue (*song, clip) : std::nullopt;

    if (! value.has_value() || ! value->isAudio())
        return std::nullopt;

    const auto played = getPlayedClip (*song, *value, ClipTempo (*song));
    ClipAudioSource source { .clip = clip,
                             .name = getClipName (*song, *value),
                             .file = played.file,
                             .offset = played.position.offset,
                             .length = played.position.end - played.position.start };

    // The render the clip plays, where it isn't there: asked for only where the clip plays one, as this looks at every clip's.
    if (played.file != getClipFile (*song, *value) && ! played.file.existsAsFile())
        for (const auto& missing : findMissingClipRenders (*song))
            if (missing.render == played.file)
                source.render = std::make_shared<const ClipRenderToMake> (missing);

    return source;
}

bool stillPlays (const ProjectContext& context, const ClipAudioSource& source)
{
    jassert (isMainThread());
    const auto* song = findSong (context);
    const auto value = song != nullptr ? getClipValue (*song, source.clip) : std::nullopt;

    if (! value.has_value() || ! value->isAudio())
        return false;

    const auto played = getPlayedClip (*song, *value, ClipTempo (*song));
    return played.file == source.file && std::abs (played.position.offset - source.offset) < sameTime
           && std::abs (played.position.end - played.position.start - source.length) < sameTime;
}

juce::Result readClipAudio (const ClipAudioSource& source, ClipAudio& audio, const ClipAudioStop& shouldStop,
                            const ClipAudioProgress& progress)
{
    auto at = 0;
    return readPieces (
        source, shouldStop, progress,
        [&audio] (const Shape& shape)
        {
            audio.sampleRate = shape.sampleRate;
            audio.samples.setSize (shape.channels, shape.frames);
        },
        [&audio, &at] (const juce::AudioBuffer<float>& piece, int frames)
        {
            for (int channel = 0; channel < audio.samples.getNumChannels(); ++channel)
                audio.samples.copyFrom (channel, at, piece, channel, 0, frames);

            at += frames;
        });
}

juce::Result readClipAudioMono (const ClipAudioSource& source, double sampleRate, std::vector<float>& samples,
                                const ClipAudioStop& shouldStop, const ClipAudioProgress& progress)
{
    jassert (sampleRate > 0.0);
    std::unique_ptr<engine::Resampler> resampler; // none where the file is at the rate asked for
    std::vector<double> mixed;
    std::size_t wanted = 0;
    samples.clear();

    // Gives the resampler some of the sound, and keeps what comes out of it, up to as much as the clip is long.
    const auto give = [&resampler, &samples, &wanted] (const std::vector<double>& input, int frames)
    {
        const auto* out = input.data();
        const auto count = resampler != nullptr ? resampler->process (input.data(), frames, out) : frames;

        for (int i = 0; i < count && samples.size() < wanted; ++i)
            samples.push_back ((float) out[i]);
    };

    const auto result = readPieces (
        source, shouldStop, progress,
        [&] (const Shape& shape)
        {
            wanted = (std::size_t) std::llround ((double) shape.frames / shape.sampleRate * sampleRate);
            samples.reserve (wanted);
            mixed.resize ((std::size_t) shape.most);

            if (! juce::approximatelyEqual (shape.sampleRate, sampleRate))
                resampler = std::make_unique<engine::Resampler> (shape.sampleRate, sampleRate, shape.most);
        },
        [&] (const juce::AudioBuffer<float>& piece, int frames)
        {
            const auto channels = piece.getNumChannels();

            for (int i = 0; i < frames; ++i)
            {
                auto sum = 0.0;

                for (int channel = 0; channel < channels; ++channel)
                    sum += (double) piece.getSample (channel, i);

                mixed[(std::size_t) i] = sum / channels;
            }

            give (mixed, frames);
        });

    if (result.failed())
        return result;

    // The end of the sound still in the resampler's filter, pushed out by silence: a second of it is far more than the filter
    // holds, and a filter that gives nothing for ten of them never will.
    std::fill (mixed.begin(), mixed.end(), 0.0);

    for (int second = 0; second < 10 && samples.size() < wanted; ++second)
        give (mixed, (int) mixed.size());

    samples.resize (wanted, 0.0f);
    return result;
}
} // namespace phazite
