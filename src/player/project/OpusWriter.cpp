// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/OpusWriter.h"
#include "Export.h"

#include <utility>

namespace phazite
{
namespace
{
    constexpr int bitRate = 256; // kbit/s: with room to spare over what sounds the same as the song itself
} // namespace

std::unique_ptr<OpusWriter> OpusWriter::create (const juce::File& target)
{
    // The stream keeps nothing back, so that each write says whether the disk took it.
    auto stream = std::make_unique<juce::FileOutputStream> (target, 0);
    return stream->openedOk() ? std::unique_ptr<OpusWriter> (new OpusWriter (std::move (stream))) : nullptr;
}

OpusWriter::OpusWriter (std::unique_ptr<juce::FileOutputStream> stream)
    : juce::AudioFormatWriter (stream.get(), "MP4 file", opusSampleRate, 2u, 32u), // not user text: the format's name
      file (*stream.release()),
      song (bitRate)
{
}

OpusWriter::~OpusWriter() = default;

bool OpusWriter::write (const int** channels, int numSamples)
{
    const int* both[] { channels[0], channels[1] != nullptr ? channels[1] : channels[0], nullptr };
    return song.write (both, numSamples);
}

bool OpusWriter::finish()
{
    return ! std::exchange (isFinished, true) && song.finish() && writeOpusFile (file, { &song });
}
} // namespace phazite
