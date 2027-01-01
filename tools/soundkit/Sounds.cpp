// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Sounds.h"

#include "engine/audio/Resampler.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>

namespace phazite::soundkit
{
void fail (const juce::String& message)
{
    std::cerr << message << std::endl;
    std::exit (1);
}

Buffer readSound (const juce::File& file)
{
    static auto& formats = []() -> juce::AudioFormatManager&
    {
        static juce::AudioFormatManager all;
        all.registerBasicFormats(); // WAV, AIFF, FLAC, Ogg Vorbis
        return all;
    }();

    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (reader == nullptr)
        fail ("Can't read " + file.getFullPathName());

    const auto channels = juce::jmin (2, (int) reader->numChannels);
    const auto length = (int) reader->lengthInSamples;
    Buffer buffer (channels, length);
    reader->read (&buffer, 0, length, 0, true, channels > 1);

    if (channels == 2)
    {
        auto same = true;

        for (int i = 0; i < length && same; ++i)
            same = std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) < 1.0e-4f;

        if (same)
            buffer.setSize (1, length, true);
    }

    return resample (buffer, reader->sampleRate);
}

Buffer resample (const Buffer& sound, double fromRate, double toRate)
{
    if (std::abs (fromRate - toRate) < 1.0e-6)
        return sound;

    constexpr int most = 1024;
    const auto length = (int) std::ceil (sound.getNumSamples() * toRate / fromRate);
    Buffer out (sound.getNumChannels(), length);
    out.clear();
    std::vector<double> piece ((size_t) most);

    for (int channel = 0; channel < sound.getNumChannels(); ++channel)
    {
        engine::Resampler resampler (fromRate, toRate, most);
        auto written = 0;

        // Past the sound's end, silence, until what the resampler still holds of it is out.
        for (int start = 0; written < length; start += most)
        {
            for (int i = 0; i < most; ++i)
                piece[(size_t) i] = start + i < sound.getNumSamples() ? sound.getSample (channel, start + i) : 0.0;

            const double* made = nullptr;
            const auto count = juce::jmin (resampler.process (piece.data(), most, made), length - written);

            for (int i = 0; i < count; ++i)
                out.setSample (channel, written + i, (float) made[i]);

            written += count;
        }
    }

    return out;
}

Buffer tune (const Buffer& sound, double semitones)
{
    return resample (sound, rate * std::exp2 (semitones / 12.0));
}

Buffer makeSilence (int length, int channels)
{
    Buffer buffer (channels, length);
    buffer.clear();
    return buffer;
}

Buffer inStereo (Buffer sound)
{
    if (sound.getNumChannels() == 1)
    {
        sound.setSize (2, sound.getNumSamples(), true);
        sound.copyFrom (1, 0, sound, 0, 0, sound.getNumSamples());
    }

    return sound;
}

float getPeak (const Buffer& buffer)
{
    return buffer.getMagnitude (0, buffer.getNumSamples());
}

void normalize (Buffer& buffer, float peakDecibels)
{
    if (const auto peak = getPeak (buffer); peak > 0.0f)
        buffer.applyGain (juce::Decibels::decibelsToGain (peakDecibels) / peak);
}

double getHitLevel (const Buffer& sound)
{
    const auto window = juce::jmin (sound.getNumSamples(), toSamples (0.05));
    auto sum = 0.0, loudest = 0.0;

    const auto power = [&sound] (int i)
    {
        auto total = 0.0;

        for (int channel = 0; channel < sound.getNumChannels(); ++channel)
            total += juce::square ((double) sound.getSample (channel, i));

        return total / sound.getNumChannels();
    };

    for (int i = 0; i < sound.getNumSamples(); ++i)
    {
        sum += power (i) - (i >= window ? power (i - window) : 0.0);
        loudest = juce::jmax (loudest, sum);
    }

    return 10.0 * std::log10 (loudest / juce::jmax (1, window) + 1.0e-12);
}

Buffer slice (const Buffer& buffer, int start, int length)
{
    auto part = makeSilence (length, buffer.getNumChannels());

    if (const auto count = juce::jmin (length, buffer.getNumSamples() - start); count > 0)
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            part.copyFrom (channel, 0, buffer, channel, start, count);

    return part;
}

void fadeIn (Buffer& buffer, double seconds)
{
    buffer.applyGainRamp (0, juce::jmin (buffer.getNumSamples(), (int) (seconds * rate)), 0.0f, 1.0f);
}

void fadeOut (Buffer& buffer, double seconds)
{
    const auto length = juce::jmin (buffer.getNumSamples(), (int) (seconds * rate));
    buffer.applyGainRamp (buffer.getNumSamples() - length, length, 1.0f, 0.0f);
}

void add (Buffer& into, const Buffer& sound, int at, double gain, double pan)
{
    if (at + sound.getNumSamples() > into.getNumSamples())
        into.setSize (into.getNumChannels(), at + sound.getNumSamples(), true, true);

    for (int channel = 0; channel < into.getNumChannels(); ++channel)
    {
        const auto side = channel == 0 ? juce::jmin (1.0, 1.0 - pan) : juce::jmin (1.0, 1.0 + pan);
        into.addFrom (channel, at, sound, juce::jmin (channel, sound.getNumChannels() - 1), 0, sound.getNumSamples(),
                      (float) (into.getNumChannels() == 1 ? gain : gain * side));
    }
}

namespace
{
    int findFirstAbove (const Buffer& buffer, float level)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                if (std::abs (buffer.getSample (channel, i)) > level)
                    return i;

        return 0;
    }

    int findLastAbove (const Buffer& buffer, float level)
    {
        for (int i = buffer.getNumSamples(); --i >= 0;)
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                if (std::abs (buffer.getSample (channel, i)) > level)
                    return i;

        return buffer.getNumSamples() - 1;
    }
} // namespace

Buffer shape (Buffer buffer, const Shape& how)
{
    normalize (buffer);

    if (! how.keepLength)
    {
        constexpr auto silence = 0.001f; // -60 dB
        const auto heard = juce::Decibels::decibelsToGain ((float) how.startDecibels) * getPeak (buffer);
        const auto start = juce::jmax (0, findFirstAbove (buffer, heard) - toSamples (0.0005));
        auto end = findLastAbove (buffer, silence) + toSamples (0.005);

        if (how.maxSeconds > 0.0)
            end = juce::jmin (end, start + toSamples (how.maxSeconds));

        buffer = slice (buffer, start, juce::jmin (end, buffer.getNumSamples()) - start);
    }

    if (how.reverse)
        buffer.reverse (0, buffer.getNumSamples());

    fadeIn (buffer, juce::jmax (how.fadeInSeconds, how.reverse ? 0.05 : 0.0002));
    fadeOut (buffer, how.fadeOutSeconds);
    normalize (buffer);
    return buffer;
}

Buffer closeLoop (const Buffer& sound, int length, double crossfadeSeconds, bool alike)
{
    auto out = slice (sound, 0, length);
    const auto fade = juce::jmin (toSamples (crossfadeSeconds), sound.getNumSamples() - length, length);

    for (int i = 0; i < fade; ++i)
    {
        const auto turn = juce::MathConstants<double>::halfPi * (i + 1.0) / (fade + 1.0);
        const auto in = alike ? juce::square (std::sin (turn)) : std::sin (turn);
        const auto away = alike ? juce::square (std::cos (turn)) : std::cos (turn);

        for (int channel = 0; channel < out.getNumChannels(); ++channel)
            out.setSample (channel, i, (float) (sound.getSample (channel, i) * in + sound.getSample (channel, length + i) * away));
    }

    return out;
}

juce::int64 getSeed (const juce::String& path)
{
    const auto hash = juce::SHA256 (path.toUTF8()).getRawData();
    const auto* bytes = static_cast<const juce::uint8*> (hash.getData());
    juce::uint64 seed = 0;

    for (size_t i = 0; i < 8; ++i)
        seed = (seed << 8) | juce::uint64 { bytes[i] };

    return (juce::int64) seed;
}

void writeSound (const Buffer& sound, const juce::File& file, juce::int64 seed)
{
    Buffer dithered (sound);
    juce::Random random (seed);

    for (int channel = 0; channel < dithered.getNumChannels(); ++channel)
        for (int i = 0; i < dithered.getNumSamples(); ++i)
            dithered.addSample (channel, i, (random.nextFloat() - random.nextFloat()) / 32768.0f);

    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::FlacAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                       .withSampleRate (rate)
                                                                       .withNumChannels (dithered.getNumChannels())
                                                                       .withBitsPerSample (16)
                                                                       .withQualityOptionIndex (8));

    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (dithered, 0, dithered.getNumSamples()))
        fail ("Can't write " + file.getFullPathName());
}
} // namespace phazite::soundkit
