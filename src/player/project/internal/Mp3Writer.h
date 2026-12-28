// SPDX-License-Identifier: AGPL-3.0-or-later
// Writes an MP3 file with LAME (external/lame/README.md), for an export (player/project/Export.h): stereo, at one bit rate
// from start to end, so that its size is known beforehand and a jump in a player lands where it should.
//
// An MP3 begins with a little silence of its coder's and ends with some, in whole frames of 1152 samples. The file's first
// frame, LAME's tag, says how much of each there is, so that a player that reads it, as most do, plays the song from its
// first sample to its last and nothing besides; so does Phazite's own reader (model/engine/Mp3File.h).
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>
#include <vector>

struct lame_global_struct; // LAME's encoder (lame.h)

namespace phazite
{
class Mp3Writer final : public juce::AudioFormatWriter
{
public:
    // A writer into a new file, at a sample rate and a bit rate (in kbit/s) that an export offers for an MP3 (Export.h), or
    // nothing if the file can't be written. LAME turns the song down a little at the lower bit rates (by 0.45 dB at 128
    // kbit/s), so that players clip less of what coding pushes over full scale; here it keeps its level at each of them, as a
    // WAV file of it does, and an export holds its ceiling by measuring the file it wrote.
    static std::unique_ptr<Mp3Writer> create (const juce::File&, double sampleRate, int bitRate);

    ~Mp3Writer() override;

    // The next samples, as floats, two channels of them (or one, for both). An MP3 keeps those over full scale; the wildest, as
    // a filter gone wrong plays on its way to infinity, are held at 60 dB over it, and what isn't a number is silent. False once
    // any of the file couldn't be written.
    bool write (const int** channels, int numSamples) override;

    // Ends the file: the frames whose samples LAME still holds, then the first frame, which only now is known, over the room
    // left for it. False if any of the file couldn't be written, now or before. Nothing is written after it; a writer that
    // goes without it leaves a file that isn't whole.
    bool finish();

private:
    struct Closing
    {
        void operator() (lame_global_struct*) const;
    };

    using Encoder = std::unique_ptr<lame_global_struct, Closing>;

    static Encoder makeEncoder (int sampleRate, int bitRate, float scale);
    Mp3Writer (Encoder, std::unique_ptr<juce::FileOutputStream>, double sampleRate);
    void writeEncoded (int numBytes); // what LAME left in its buffer; a negative number is an error of LAME's

    const Encoder encoder;
    juce::FileOutputStream& file;   // which the base class owns
    juce::AudioBuffer<float> sound; // the samples being written
    std::vector<unsigned char> encoded;
    bool failed = false;

    JUCE_DECLARE_NON_COPYABLE (Mp3Writer)
};
} // namespace phazite
