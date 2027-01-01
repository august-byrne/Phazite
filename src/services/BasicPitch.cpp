// SPDX-License-Identifier: AGPL-3.0-or-later
// Ported from Basic Pitch, basic_pitch/inference.py (Copyright 2022 Spotify AB, Apache-2.0), changed: written in C++ for
// Phazite, which works the network out itself (BasicPitchNetwork.h). Each function says which of theirs it is.
#include "BasicPitch.h"

#include <PhaziteText/services.h>
#include <algorithm>
#include <cstddef>

namespace phazite::basicPitch
{
namespace words = ::phazite::text::services;

namespace
{
    // run_inference()'s: windows overlap by 30 frames, half of which go at each end of each answer, where the model hears only
    // part of what is around a frame.
    constexpr int overlapFrames = 30, frameHop = 256;
    constexpr int overlapSamples = overlapFrames * frameHop;
    constexpr int hop = windowSamples - overlapSamples;
    constexpr int keptFrames = windowFrames - overlapFrames;

    // The frames of a window's answer that stay, onto the end of all of them: unwrap_output()'s cut and concatenation.
    void append (const std::vector<float>& window, int wide, std::vector<float>& all)
    {
        const auto first = window.begin() + (std::ptrdiff_t) (overlapFrames / 2) * wide;
        all.insert (all.end(), first, first + (std::ptrdiff_t) keptFrames * wide);
    }
} // namespace

// get_audio_input(), window_audio_file() and unwrap_output().
juce::Result runInWindows (std::span<const float> samples, const RunWindow& runWindow, NoteActivations& all,
                           const std::function<bool()>& shouldStop, const std::function<void (double)>& progress)
{
    all = {};

    // The sound starts half an overlap into the first window, so that its first frames are ones that stay.
    constexpr auto silence = (std::size_t) (overlapSamples / 2);
    const auto length = silence + samples.size();
    std::vector<float> window ((std::size_t) windowSamples);
    NoteActivations answer;

    for (std::size_t start = 0; start < length; start += (std::size_t) hop)
    {
        if (shouldStop != nullptr && shouldStop())
            return juce::Result::ok();

        std::fill (window.begin(), window.end(), 0.0f); // past the sound's end, too

        const auto from = start < silence ? 0 : start - silence; // in the sound
        const auto into = start < silence ? silence - start : 0; // in the window
        const auto count = from < samples.size() ? std::min (window.size() - into, samples.size() - from) : 0;
        std::copy_n (samples.begin() + (std::ptrdiff_t) from, count, window.begin() + (std::ptrdiff_t) into);

        if (const auto result = runWindow (window, answer); result.failed())
            return result;

        if (answer.frames != windowFrames || ! answer.isWhole())
            return juce::Result::fail (words::models::notUnderstood);

        append (answer.notes, NoteActivations::notesWide, all.notes);
        append (answer.onsets, NoteActivations::notesWide, all.onsets);
        append (answer.contours, NoteActivations::pitchesWide, all.contours);
        all.frames += keptFrames;

        if (progress != nullptr)
            progress (std::min (1.0, (double) (start + (std::size_t) hop) / (double) length));
    }

    // As many frames as the sound is long, without those of the silence after it.
    all.frames = std::min (all.frames, (int) ((double) samples.size() / hop * keptFrames));
    all.notes.resize ((std::size_t) all.frames * NoteActivations::notesWide);
    all.onsets.resize ((std::size_t) all.frames * NoteActivations::notesWide);
    all.contours.resize ((std::size_t) all.frames * NoteActivations::pitchesWide);
    return juce::Result::ok();
}

juce::Result run (const juce::MemoryBlock& modelFile, std::span<const float> samples, NoteActivations& all,
                  const std::function<bool()>& shouldStop, const std::function<void (double)>& progress)
{
    const auto network = Network::read (modelFile);

    if (network == nullptr)
        return juce::Result::fail (words::models::notUnderstood);

    return runInWindows (
        samples, [&network] (const std::vector<float>& window, NoteActivations& answer) { return network->run (window, answer); }, all,
        shouldStop, progress);
}
} // namespace phazite::basicPitch
