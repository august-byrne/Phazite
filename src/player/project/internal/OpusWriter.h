// SPDX-License-Identifier: AGPL-3.0-or-later
// Writes a song as Opus at 256 kbit/s in an MP4 file, as a share link has it (player/project/SharedSong.h), for an export
// (player/project/Export.h). JUCE's writer codes the song, into an Ogg file in memory; its packets, each with 20 ms of sound,
// go from there into the MP4 file as they are. The MP4 file's index comes first and says where in the file each second of the
// song is, so that a browser jumps to a place in it at once, and says where in the packets the song begins and ends, as Opus
// puts a little before it and fills the last packet up. Safari gets the length and the places of an Ogg file wrong (WebKit bug
// 293310), and those of an MP4 file right, as every other browser does.
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>

namespace phazite
{
class OpusWriter final : public juce::AudioFormatWriter
{
public:
    // A writer into a new file, of stereo sound at the one sample rate Opus has (Export.h: opusSampleRate), or nothing if the
    // file can't be written.
    static std::unique_ptr<OpusWriter> create (const juce::File&);

    ~OpusWriter() override;

    // The next samples, two channels of them (or one, for both). It holds what it codes in memory, a minute in about 2 MB, as
    // the index in front of it is known only at the end.
    bool write (const int** channels, int numSamples) override;

    // Writes the file. False if nothing came to be written, or any of it couldn't be. Nothing is written after it; a writer
    // that goes without it leaves the file empty.
    bool finish();

private:
    explicit OpusWriter (std::unique_ptr<juce::FileOutputStream>);

    juce::FileOutputStream& file;                   // which the base class owns
    juce::MemoryBlock ogg;                          // what the coder has made so far
    std::unique_ptr<juce::AudioFormatWriter> coder; // which holds the last of it until it goes
    juce::int64 numWritten = 0;                     // the song's samples
    bool failed = false;

    JUCE_DECLARE_NON_COPYABLE (OpusWriter)
};
} // namespace phazite
