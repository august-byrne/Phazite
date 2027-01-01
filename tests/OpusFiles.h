// SPDX-License-Identifier: AGPL-3.0-or-later
// A file of Opus sound as a share link gets it (src/player/project/internal/OpusFile.h), read back for a test: an MP4 file's
// boxes, the packets that the index leads to for each of its tracks, and what a track plays, for which JUCE's reader of Ogg
// files is given those packets. Nothing in Phazite reads such a file.
#pragma once

#include "TestHelpers.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <map>
#include <string>
#include <vector>

namespace phazite::test
{
// A file's bytes, which there must be.
std::string readBytes (const juce::File&);

// A number of two bytes, or of four, the highest first, where the bytes have it.
int read16 (const std::string& bytes, size_t at);
juce::int64 read32 (const std::string& bytes, size_t at);

// What is in each box of an MP4 file, by the names of the boxes on the way to it ("moov/trak/tkhd"), and the names in their
// order. Of several tracks the second is "trak2", and so on.
class Boxes
{
public:
    explicit Boxes (const std::string& bytes);

    // The test fails where there is no such box.
    const std::string& operator[] (const std::string& path) const;

    // A track's box or one in it, by the track's number, from 1, and the names on the way from there ("mdia/mdhd").
    const std::string& ofTrack (int track, const std::string& path) const;

    juce::String order;
    int numTracks = 0;

private:
    std::map<std::string, std::string> contents;
    void read (const std::string& bytes, size_t at, const std::string& path);
};

// The numbers of a table, after how many rows it has.
std::vector<juce::int64> readTable (const std::string& table, int columns);

// A track's packets, as the index leads to them, and what they play: as many samples as the index says that it has.
std::vector<std::string> readPackets (const std::string& bytes, const Boxes&, int track = 1);
juce::AudioBuffer<float> playTrack (const std::string& bytes, int track = 1);
} // namespace phazite::test
