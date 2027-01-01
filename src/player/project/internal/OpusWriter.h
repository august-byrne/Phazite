// SPDX-License-Identifier: AGPL-3.0-or-later
// Writes a song as Opus at 256 kbit/s in an MP4 file (OpusFile.h), as a share link has it (player/project/SharedSong.h), for
// an export (player/project/Export.h).
#pragma once

#include "OpusFile.h"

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

    juce::FileOutputStream& file; // which the base class owns
    OpusTrack song;
    bool isFinished = false;

    JUCE_DECLARE_NON_COPYABLE (OpusWriter)
};
} // namespace phazite
