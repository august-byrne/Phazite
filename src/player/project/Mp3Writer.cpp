// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Mp3Writer.h"

#include <lame.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>

namespace phazite
{
namespace
{
    // LAME's quality setting, 0 the slowest: 4 measures the same as the slower ones, in a quarter of that one's time, and those
    // smear hi-hats at a constant bit rate, which LAME's makers know of and advise 4 against (docs/design/projects-saving-export.md).
    constexpr int quality = 4;

    // 60 dB over full scale, which no music is near: a frame of what is 100 dB over it is more than an MP3 holds, and LAME gives
    // up on the whole file for it.
    constexpr float loudest = 1000.0f;

    // The room LAME asks for what it may give back at once (lame.h): of so many samples, and as a file ends.
    constexpr int getRoomFor (int numSamples)
    {
        return numSamples + numSamples / 4 + 7200;
    }

    // LAME keeps tables that all its encoders read, and writes them again, the same, as each is made (quantize_pvt.c:
    // iteration_init()): so none encodes while another is made, and two exports at once take turns, a few milliseconds each.
    std::mutex& getLameTurn()
    {
        static std::mutex turn;
        return turn;
    }
} // namespace

void Mp3Writer::Closing::operator() (lame_global_struct* encoder) const
{
    lame_close (encoder);
}

Mp3Writer::Encoder Mp3Writer::makeEncoder (int rate, int bitRate, float scale)
{
    const std::scoped_lock turn (getLameTurn());
    Encoder encoder (lame_init());

    if (encoder == nullptr)
        return nullptr;

    lame_set_errorf (encoder.get(), nullptr); // it says nothing on the console
    lame_set_debugf (encoder.get(), nullptr);
    lame_set_msgf (encoder.get(), nullptr);
    lame_set_num_channels (encoder.get(), 2);
    lame_set_in_samplerate (encoder.get(), rate);
    lame_set_out_samplerate (encoder.get(), rate); // LAME would resample for the lowest bit rates
    lame_set_VBR (encoder.get(), vbr_off);
    lame_set_brate (encoder.get(), bitRate);
    lame_set_quality (encoder.get(), quality);
    lame_set_scale (encoder.get(), scale);

    return lame_init_params (encoder.get()) >= 0 ? std::move (encoder) : nullptr;
}

std::unique_ptr<Mp3Writer> Mp3Writer::create (const juce::File& target, double rate, int bitRate)
{
    // The stream keeps nothing back, so that each write says whether the disk took it: of what it kept, the stream would say
    // nothing as the file ends, if the disk was full by then.
    auto stream = std::make_unique<juce::FileOutputStream> (target, 0);

    if (! stream->openedOk())
        return nullptr;

    const auto wholeRate = juce::roundToInt (rate);
    auto encoder = makeEncoder (wholeRate, bitRate, 1.0f);

    // How far LAME would turn the song down at this bit rate (presets.c), taken back.
    if (const auto scale = encoder != nullptr ? lame_get_scale (encoder.get()) : 1.0f; scale > 0.0f && scale < 1.0f)
        encoder = makeEncoder (wholeRate, bitRate, 1.0f / scale);

    if (encoder == nullptr)
        return nullptr;

    return std::unique_ptr<Mp3Writer> (new Mp3Writer (std::move (encoder), std::move (stream), rate));
}

Mp3Writer::Mp3Writer (Encoder e, std::unique_ptr<juce::FileOutputStream> stream, double rate)
    : juce::AudioFormatWriter (stream.get(), "MP3 file", rate, 2u, 32u), // not user text: the format's name, as JUCE's reader gives it
      encoder (std::move (e)),
      file (*stream.release())
{
    usesFloatingPointData = true;
}

Mp3Writer::~Mp3Writer() = default;

bool Mp3Writer::write (const int** channels, int numSamples)
{
    if (failed || numSamples <= 0)
        return ! failed;

    // A writer of floats is given them in the same array (juce::AudioFormatWriter::write()).
    const auto* const* samples = reinterpret_cast<const float* const*> (channels);
    sound.setSize (2, numSamples, false, false, true);

    for (int channel = 0; channel < 2; ++channel)
    {
        const auto* from = samples[channel] != nullptr ? samples[channel] : samples[0];
        std::transform (from, from + numSamples, sound.getWritePointer (channel),
                        [] (float sample) { return std::isfinite (sample) ? juce::jlimit (-loudest, loudest, sample) : 0.0f; });
    }

    encoded.resize (std::max (encoded.size(), (size_t) getRoomFor (numSamples)));

    const std::scoped_lock turn (getLameTurn());
    writeEncoded (lame_encode_buffer_ieee_float (encoder.get(), sound.getReadPointer (0), sound.getReadPointer (1), numSamples,
                                                 encoded.data(), (int) encoded.size()));
    return ! failed;
}

bool Mp3Writer::finish()
{
    if (failed)
        return false;

    encoded.resize (std::max (encoded.size(), (size_t) getRoomFor (0)));
    size_t firstFrame = 0;

    {
        const std::scoped_lock turn (getLameTurn());
        writeEncoded (lame_encode_flush (encoder.get(), encoded.data(), (int) encoded.size()));
        firstFrame = lame_get_lametag_frame (encoder.get(), encoded.data(), encoded.size());
    }

    if (firstFrame == 0 || firstFrame > encoded.size() || ! file.setPosition (0) || ! file.write (encoded.data(), firstFrame))
        failed = true;

    file.flush(); // onto the disk, which may only now say that it is full
    failed = failed || file.getStatus().failed();
    return ! failed;
}

void Mp3Writer::writeEncoded (int numBytes)
{
    if (numBytes < 0 || (numBytes > 0 && ! file.write (encoded.data(), (size_t) numBytes)))
        failed = true;
}
} // namespace phazite
