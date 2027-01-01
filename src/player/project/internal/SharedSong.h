// SPDX-License-Identifier: AGPL-3.0-or-later
// What a share link says of a song (player/project/SharedSong.h), read from it, and its waveform, measured on its sound. Not for
// the UI.
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <functional>
#include <vector>

namespace phazite
{
struct SharedSong;
class Song;

// What a link says of the song as it is now, but for its title and its version's name, which whoever shares it gives, and for
// what only its sound tells. A section starts with the bar whose line is nearest to its start: of two at one bar the later is
// kept, and none that starts at the song's end or after it, nor more than a link takes (maxSharedSections). Its stems are all
// of them, whether the link can have them or not (findWhyNoStems()): whoever shares it without them takes them out.
SharedSong describeForLink (const Song&);

// How loud a sound is all along its bars (SharedSong::bars), for its waveform: a number from 0 to 255 for each slice of each
// bar, as a share of the loudest one's level (RMS, of both channels mixed). Empty if it was told to stop.
std::vector<unsigned char> measureWaveform (juce::AudioFormatReader&, const std::vector<double>& bars,
                                            const std::function<bool()>& shouldStop);

// The slices of a bar, fewer where a song has so many bars that a link would take no more.
inline constexpr int waveformSlices = 32, maxWaveformBytes = 250'000;
} // namespace phazite
