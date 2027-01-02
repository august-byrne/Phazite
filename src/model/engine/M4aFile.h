// SPDX-License-Identifier: AGPL-3.0-or-later
// M4A files: sound in an MP4 file (internal/Mp4File.h), as iPhones record it and many programs and shops write it, in AAC-LC
// or in Apple Lossless. Windows and Linux bring nothing that JUCE reads them with, so Phazite decodes both itself
// (internal/AacDecoder.h, AlacDecoder.h), on every system, where a file so plays the same.
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace phazite
{
// Reads them, and the QuickTime recordings (.qta) that newer iPhones make, which hold the same. From the sound's first sample
// to its last, without the silence that a coder puts before it, and each sample at its place however it is reached, the same
// to the last bit. Its reads don't fail: what is damaged or missing in the file is silent. Writes none.
class M4aFormat final : public juce::AudioFormat
{
public:
    M4aFormat();

    juce::Array<int> getPossibleSampleRates() override;
    juce::Array<int> getPossibleBitDepths() override;
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    bool isCompressed() override { return true; }

    juce::AudioFormatReader* createReaderFor (juce::InputStream*, bool deleteStreamIfOpeningFails) override;
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>&,
                                                              const juce::AudioFormatWriterOptions&) override;
    using juce::AudioFormat::createWriterFor;

    // Why a file can't be read, as a sentence for the user, who knows it by this name; empty for one that can. Any thread.
    juce::String describeProblem (const juce::File&, const juce::String& name);
};
} // namespace phazite
