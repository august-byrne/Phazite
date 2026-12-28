// SPDX-License-Identifier: AGPL-3.0-or-later
// MP3 files read in place. An MP3 is frames of 1152 samples (576 at 24 kHz and lower), and its coder puts a little silence
// before the sound, which LAME's tag in the file's first frame tells of: how much, and how much after its end. JUCE's
// reader plays that silence with the sound, about 25 ms, so that a song exported as an MP3 and imported again came in late,
// and a loop didn't come round in time. After a jump into the file it gives the sound up to some frames from where it gives
// it read from the start: a frame may begin its data in the frames before it, and JUCE's decoder, begun in the middle, leaves
// out a frame whose data it hasn't, or takes what isn't there for it. It leaves out a frame that is damaged too, so that the
// rest comes early. And it counts 1152 samples for every frame, twice what a file of 24 kHz or lower holds, and guesses how
// many frames a file without a tag has from the size of the first. JUCE workaround W97 (docs/juce-workarounds.md)
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>

namespace phazite
{
// A reader of what JUCE's reader of an MP3 file reads, in place: from the sound's first sample to its last, where LAME's tag
// says which those are, and each sample at its place however it is reached, the same to the last bit. Its reads don't fail:
// what is damaged or missing in the file is silent. Any other reader comes back as it is, and so does one of a file whose
// frames can't be made out. (makeAudioReader(), AudioFiles.h, asks for it.)
std::unique_ptr<juce::AudioFormatReader> readMp3InPlace (std::unique_ptr<juce::AudioFormatReader>);
} // namespace phazite
