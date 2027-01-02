// SPDX-License-Identifier: AGPL-3.0-or-later
// M4A files (src/model/engine/M4aFile.h) made for a test packet by packet, as the repository holds no sound files: an MP4 file
// around any packets, in the forms that programs write; packets of AAC with all that AAC-LC has, and their sound worked out
// straight from what the standard says of each number in them, slowly and in double precision; and packets of Apple Lossless of
// any samples.
#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace phazite::test::m4a
{
using Bytes = std::vector<std::uint8_t>;

class BitWriter
{
public:
    void write (std::uint32_t value, int numBits);
    void write (const Bytes&);
    void writeFlag (bool flag) { write (flag ? 1u : 0u, 1); }
    void fillByte(); // with zeros
    const Bytes& getBytes() const noexcept { return bytes; }

private:
    Bytes bytes;
    int numFree = 0; // bits of the last byte
};

//==============================================================================
// A stretch of a track that is heard, as a list of edits has it: how long it is, and the sample it begins at; or silence, from -1.
struct Edit
{
    double seconds = 0.0;
    int start = 0;
};

struct Track
{
    Bytes description; // what its packets are coded in
    std::vector<Bytes> packets;
    int samplesPerPacket = 1024;
    int samplesInLast = 0; // where that holds fewer
    int sampleRate = 44100;
    std::vector<Edit> edits {};
    bool isOn = true;
    const char* kind = "soun";

    // A second description, and the packet from which on they are coded in that.
    Bytes otherDescription {};
    int otherFrom = 1 << 30;

    // How long the file says each packet lasts, where that isn't as long as it has samples (the end of each part of a file
    // joined of several); and the parts of a second it says it in, and where its edits begin, where these aren't samples.
    std::vector<int> lasting {};
    int timeScale = 0;
};

// How a file is laid out.
struct Form
{
    enum class Pieces
    {
        none,
        fromPiece, // each with its packets' places from where it begins
        fromLast,  // from where those of the track before in it end
        fromFile   // from the file's start
    };

    enum class Sizes
    {
        ofEach,
        inShort,     // in 16 bits
        once,        // as all packets are as long
        oncePerPiece // the same
    };

    enum class Length // of the sound, as the box around it says it
    {
        inShort, // in 32 bits
        inLong,  // in 64
        toEnd    // up to the end of the file
    };

    bool isOutlineLast = false;
    Pieces pieces = Pieces::none; // with outlines of their own, as a file sent while it is made has them
    int packetsInPiece = 3;
    std::vector<int> packetsInChunks { 2, 2, 3 }; // those after as many as the last
    Sizes sizes = Sizes::ofEach;
    Length length = Length::inShort;
    bool hasFarPlaces = false; // in 64 bits
    bool saysMore = false;     // pieces that tell of each packet what sound has no use for too
    int version = 0;           // of the boxes with times, which in the second are twice as long
    juce::String gapNote {};   // what Apple's programs say of the silence before the sound and after it
};

juce::MemoryBlock makeFile (const std::vector<Track>&, const Form& = {});

// Makes all packets as long as the longest one, with zeros after their end, where no decoder looks.
void makeEvenlyLong (Track&);

// What a description says: a sound's coding by its name in the file, the boxes inside, and QuickTime's version of it.
Bytes describe (const char* coding, const Bytes& inside, int version = 0);
Bytes makeBox (const char* name, const Bytes& inside);

// The box that says what an MPEG-4 decoder begins with, and by the standard's number what the sound is coded in.
Bytes makeMpeg4Setup (const Bytes& setup, int coding = 0x40, bool hasLongSizes = false);

// What an AAC decoder begins with: the form of AAC by its number (2 for AAC-LC), the rate by its own, and the channels.
Bytes makeAacSetup (int rateIndex, int numChannels, int form = 2);
inline Bytes describeAac (int rateIndex, int numChannels, int version = 0)
{
    return describe ("mp4a", makeMpeg4Setup (makeAacSetup (rateIndex, numChannels), 0x40, version > 0), version);
}

//==============================================================================
// AAC, as the standard has it (ISO/IEC 14496-3, subpart 4): what is in one channel's part of a packet.
struct AacBand
{
    int coding = 0; // none of its lines; lines by one of the codebooks from 1 to 11; noise, 13; the left channel's, 15, or 14 turned
                    // over; 12 is none that there is, and has a level alone
    int level = 0;  // the scale factor as it is written
    std::vector<int> numbers {}; // for its lines, in each window of its group
};

struct AacPulse
{
    int distance = 0, height = 0; // from the one before, or from the band's start
};

struct AacFilter
{
    int numBands = 0;
    bool isDownwards = false, isCoarse = false;
    std::vector<int> reflections {};
};

struct AacShapers // of one window
{
    bool isFine = true; // in four bits each, not three
    std::vector<AacFilter> filters {};
};

struct AacLayout
{
    int windows = 0; // one, 0; one that is steep at its end, 1; eight short ones, 2; one steep at its start, 3
    bool isSteepSided = false;
    int numBands = 0;
    std::vector<int> groups { 1 }; // of windows

    bool isShort() const noexcept { return windows == 2; }
    int countBands() const noexcept { return numBands * (int) groups.size(); }
};

struct AacChannel
{
    AacLayout layout;
    std::vector<AacBand> bands {}; // of each group in turn
    int pulseBand = 0;
    std::vector<AacPulse> pulses {};
    std::vector<AacShapers> shapers {}; // of each window, or none of any
    bool isSteered = false;             // says that its level changes within the packet, which AAC-LC hasn't
};

struct AacPart
{
    std::vector<AacChannel> channels {}; // one or two
    bool haveOneLayout = false;
    std::vector<bool> together {}; // the bands written as the sum and the difference of both
    bool isLowFrequency = false;
};

using AacPacket = std::vector<AacPart>;

Bytes writeAac (const AacPacket&, int rateIndex);

// The packets' sound in each channel, in the order the packets have them, as full scale is 1: noise is left out.
std::vector<std::vector<double>> playAac (const std::vector<AacPacket>&, int rateIndex);

// Packets with something of all of it but noise, for so many channels, with windows in an order that coders have them in and
// filters as gentle as theirs; or plain ones, with lines in some bands and nothing else.
std::vector<AacPacket> makeRandomAac (juce::Random&, int rateIndex, int numChannels, int numPackets, bool isPlain = false);

//==============================================================================
struct Lossless
{
    int bitsPerSample = 16, numChannels = 2, samplesPerPacket = 4096, sampleRate = 44100;
    int growth = 40, firstMean = 10, mostLowBits = 14; // as Apple's coder has them
};

Bytes describeLossless (const Lossless&, int version = 0);

// Packets of a sound, given for each channel in the packets' order. How each is written is a random choice: the samples come back
// the same whatever it is.
std::vector<Bytes> writeLossless (const std::vector<std::vector<int>>& channels, const Lossless&, juce::Random&);
} // namespace phazite::test::m4a
