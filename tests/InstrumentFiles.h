// SPDX-License-Identifier: AGPL-3.0-or-later
// SFZ instruments for tests (src/model/devices/SamplerInstrumentModel.h): WAV files of sines with their own notes and
// loops, an instrument's text, the three-recording "Grand", instruments with what the load leaves out, one that can't be
// read and one of thousands of regions; and loads held back before they read each file, as a slow drive holds them.
#pragma once

#include "TestHelpers.h"
#include "player/devices/internal/SamplerInstruments.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <utility>

namespace phazite::test
{
// A WAV file of a sine, mono, 44.1 kHz, with its smpl chunk's note and loop where given.
inline juce::File writeTone (const juce::File& file, double frequency, double seconds, std::optional<int> unityNote = {},
                             std::optional<std::pair<int, int>> loop = {})
{
    constexpr double rate = 44100.0;
    juce::AudioBuffer<float> buffer (1, (int) (seconds * rate));

    for (int i = 0; i < buffer.getNumSamples(); ++i)
        buffer.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * i / rate));

    std::unordered_map<juce::String, juce::String> metadata;

    if (unityNote.has_value() || loop.has_value())
    {
        metadata["MidiUnityNote"] = juce::String (unityNote.value_or (60));
        metadata["NumSampleLoops"] = loop.has_value() ? "1" : "0";

        if (loop.has_value())
        {
            metadata["Loop0Type"] = "0";
            metadata["Loop0Start"] = juce::String (loop->first);
            metadata["Loop0End"] = juce::String (loop->second);
        }
    }

    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream,
        juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (16).withMetadataValues (metadata));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    return file;
}

inline juce::File writeText (const juce::File& file, const juce::String& text)
{
    file.getParentDirectory().createDirectory();
    REQUIRE (file.replaceWithText (text, false, false, "\n"));
    return file;
}

// An instrument of three recordings across the keys ("Grand"), in its own folder with its samples in a folder beside it.
inline juce::File writeGrand (const juce::File& folder)
{
    const auto instrument = folder.getChildFile ("Grand");
    writeTone (instrument.getChildFile ("samples/low.wav"), 130.81, 0.3);
    writeTone (instrument.getChildFile ("samples/mid.wav"), 261.63, 0.3);
    writeTone (instrument.getChildFile ("samples/high.wav"), 523.25, 0.3);
    return writeText (instrument.getChildFile ("Grand.sfz"), "<group> ampeg_release=0.2 cutoff=800\n"
                                                             "<region> sample=samples/low.wav lokey=0 hikey=54 pitch_keycenter=48\n"
                                                             "<region> sample=samples/mid.wav lokey=55 hikey=66 pitch_keycenter=60\n"
                                                             "<region> sample=samples/high.wav lokey=67 hikey=127 pitch_keycenter=72\n");
}

// An instrument that loads, but without some of what it says ("Upright"): two velocity layers on C3 to G3 and a release
// sound on C3 to F3; two settings Phazite doesn't read (one given twice); a region of a sound the player would make itself;
// and two regions whose files aren't there.
inline juce::File writeUpright (const juce::File& folder)
{
    const auto instrument = folder.getChildFile ("Upright");
    writeTone (instrument.getChildFile ("soft.wav"), 261.63, 0.2);
    writeTone (instrument.getChildFile ("loud.wav"), 261.63, 0.2);
    writeTone (instrument.getChildFile ("release.wav"), 261.63, 0.1);
    return writeText (instrument.getChildFile ("Upright.sfz"),
                      "<region> sample=soft.wav lokey=48 hikey=55 pitch_keycenter=60 lovel=1 hivel=63 xfin_lovel=1\n"
                      "<region> sample=loud.wav lokey=48 hikey=55 pitch_keycenter=60 lovel=64 hivel=127 xfin_lovel=64 rt_dead=1\n"
                      "<region> sample=release.wav lokey=48 hikey=53 trigger=release\n"
                      "<region> sample=*sine lokey=60 hikey=60\n"
                      "<region> sample=gone/one.wav lokey=61 hikey=61\n"
                      "<region> sample=gone/two.wav lokey=62 hikey=62\n");
}

// An instrument whose text can't be read: it includes a file that isn't there, on its second line ("Broken").
inline juce::File writeBroken (const juce::File& folder)
{
    return writeText (folder.getChildFile ("Broken/Broken.sfz"), "<region> sample=a.wav\n#include \"parts/missing.sfz\"\n");
}

// An instrument of many regions ("Many"): one recording on every key at so many velocity layers each.
inline juce::File writeMany (const juce::File& folder, int layers)
{
    const auto instrument = folder.getChildFile ("Many");
    writeTone (instrument.getChildFile ("one.wav"), 261.63, 0.05);
    juce::String text;

    for (int key = 0; key < 128; ++key)
        for (int layer = 0; layer < layers; ++layer)
            text << "<region> sample=one.wav key=" << key << " lovel=" << (1 + layer * 127 / layers)
                 << " hivel=" << ((layer + 1) * 127 / layers) << "\n";

    return writeText (instrument.getChildFile ("Many.sfz"), text);
}

// Holds every load before it reads a file, until let go of: what a slow drive does.
struct HeldLoads
{
    HeldLoads()
    {
        setInstrumentReadHook (
            [this] (const juce::File&)
            {
                entered = true;
                release.wait (hangTimeout);
            });
    }

    ~HeldLoads()
    {
        letGo();
        setInstrumentReadHook (nullptr);
    }

    void letGo() { release.signal(); }

    std::atomic<bool> entered { false };
    juce::WaitableEvent release { true };
};
} // namespace phazite::test
