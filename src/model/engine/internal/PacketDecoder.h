// SPDX-License-Identifier: AGPL-3.0-or-later
// What makes sound of an M4A file's packets, one at a time: AacDecoder.h's for AAC, AlacDecoder.h's for Apple Lossless. The
// file's reader (M4aFile.cpp) finds the packets, and puts the sound of each in its place.
#pragma once

#include "BitReader.h"

#include <juce_core/juce_core.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace phazite
{
// Why an M4A file's sound can't be read.
struct M4aProblem
{
    enum class Kind : std::uint8_t
    {
        none,
        damaged,     // or no M4A file at all
        noSound,     // a file of pictures, say
        isProtected, // against copying
        coding,      // in another coding than the two that Phazite reads, which the file or its packets name
        channels,    // in more channels than 5.1
        layout       // whose channels are laid out in a way of their own
    };

    Kind kind = Kind::none;
    juce::String coding {};
};

class PacketDecoder
{
public:
    struct Sound
    {
        double sampleRate = 0.0;
        int numChannels = 0;
        int samplesPerPacket = 0;
        int bitsPerSample = 0; // 32 for floats
        bool isFloat = false;  // or whole numbers
        int packetsBefore = 0; // how many packets before one it takes to have all of its sound
    };

    virtual ~PacketDecoder() = default;
    virtual Sound getSound() const noexcept = 0;

    // Forgets the packets before, as the next one doesn't follow the last, or is the file's first.
    virtual void begin() noexcept = 0;

    // Makes the next packet's sound: samplesPerPacket samples for each channel, as JUCE's readers give them, a float's bits or a
    // whole number with its highest bit at the top, in the channels' order in a WAV file. The number is the packet's place in the
    // file, so that what is random in its sound (AAC's noise) is the same each time. False where the packet can't be made out: it
    // is silent then, but for what sounds on from the one before.
    virtual bool decode (std::int64_t number, std::span<const std::uint8_t> packet, std::int32_t* const* channels) noexcept = 0;

    // Whether the packets so far hold more of the sound than this makes (HE-AAC's upper half, which only they may tell of).
    virtual bool leavesOut() const noexcept { return false; }

    // How many samples a packet has, by as many of its first bytes: fewer than the others where it says so itself.
    static constexpr std::size_t bytesToCount = 8;
    virtual int countSamples (std::span<const std::uint8_t>) const noexcept { return getSound().samplesPerPacket; }

protected:
    static constexpr int mostChannels = 6;

    // What a packet is made of, by the three bits that each part begins with, in both alike.
    enum class Part : std::uint8_t
    {
        channel,
        pair,
        coupling,
        lowFrequency, // a channel too
        data,
        layout,
        filling,
        end
    };

    // Goes past what a coder wrote along that isn't sound.
    static void skipData (BitReader& bits) noexcept
    {
        bits.skip (4); // its number
        const auto isOnBytes = bits.readFlag();
        const auto numBytes = readSize (bits, 8);

        if (isOnBytes)
            bits.skipToByte();

        bits.skip (numBytes * 8);
    }

    // How many bytes follow of what fills a packet up.
    static std::size_t readFillingSize (BitReader& bits) noexcept
    {
        const auto numBytes = readSize (bits, 4);
        return numBytes < 15 ? numBytes : numBytes - 1;
    }

    // Where a packet's channels go, which are in the same order in both: the centre, left and right, then left and right behind or
    // the centre there, and the low frequencies.
    static int getChannelPlace (int channel, int numChannels) noexcept
    {
        static constexpr std::array<std::array<std::uint8_t, mostChannels>, mostChannels> places { {
            { 0 },
            { 0, 1 },
            { 2, 0, 1 },
            { 2, 0, 1, 3 },
            { 2, 0, 1, 3, 4 },
            { 2, 0, 1, 4, 5, 3 },
        } };
        return places[(std::size_t) numChannels - 1][(std::size_t) channel];
    }

private:
    // A size in so many bits, or, where those are all ones, in eight more on top.
    static std::size_t readSize (BitReader& bits, int numBits) noexcept
    {
        const auto size = bits.read (numBits);
        return size + (size == (1u << numBits) - 1 ? bits.read (8) : 0u);
    }
};
} // namespace phazite
