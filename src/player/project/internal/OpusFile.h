// SPDX-License-Identifier: AGPL-3.0-or-later
// Opus sound in an MP4 file, as a share link has it (player/project/SharedSong.h): a song's (OpusWriter.h), or that of all
// its stems, a track for each (SharedStems.h). JUCE's writer codes each track, into an Ogg file in memory; its packets, each
// with 20 ms of sound, go from there into the MP4 file as they are. The MP4 file's index comes first and says where in the
// file each second of each track is, so that a browser jumps to a place in it at once, and says where in the packets the
// sound begins and ends, as Opus puts a little before it and fills the last packet up. Safari gets the length and the places
// of an Ogg file wrong (WebKit bug 293310), and those of an MP4 file right, as every other browser does.
//
// Several tracks take turns, a second of each and then the next second of each, so that what sounds together lies together
// and a browser asks for all of it at once.
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace phazite
{
// Stereo sound at the one sample rate Opus has (Export.h: opusSampleRate), coded in memory, and nowhere else: a minute at 256
// kbit/s in about 2 MB.
class OpusTrack
{
public:
    // At so many kbit/s, a bit rate JUCE's writer offers.
    explicit OpusTrack (int bitRate);
    ~OpusTrack();

    // The next samples of both channels: as floats, or as an audio format's writer has them. False once it couldn't.
    bool write (const juce::AudioBuffer<float>&, int start, int numSamples);
    bool write (const int** channels, int numSamples);

    // Ends the sound, which nothing is written to after it. False if there is none, or any of it couldn't be coded.
    bool finish();

    // A finished track's packets, one right after the other, and how many bytes each of them has; how many samples they have
    // before the sound begins; and how many it has itself.
    const char* getPackets() const noexcept { return packets; }
    const std::vector<std::uint32_t>& getSizes() const noexcept { return sizes; }
    int getNumSkipped() const noexcept { return numSkipped; }
    juce::int64 getNumSamples() const noexcept { return numSamples; }

private:
    juce::MemoryBlock ogg;                          // what the coder has made so far, and then the packets
    std::unique_ptr<juce::AudioFormatWriter> coder; // which holds the last of it until it goes
    const char* packets = nullptr;
    std::vector<std::uint32_t> sizes;
    int numSkipped = 0;
    juce::int64 numSamples = 0;
    bool failed = false;

    JUCE_DECLARE_NON_COPYABLE (OpusTrack)
};

// The bytes of the file that such tracks make, all of them finished and equally long.
juce::int64 measureOpusFile (const std::vector<const OpusTrack*>&);

// Writes them into the file. False if they aren't all as long as the first, or any of it couldn't be written.
bool writeOpusFile (juce::FileOutputStream&, const std::vector<const OpusTrack*>&);
} // namespace phazite
