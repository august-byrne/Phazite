// SPDX-License-Identifier: AGPL-3.0-or-later
// A packet of coded sound read bit by bit, each byte's highest bit first, as AAC and Apple Lossless write theirs
// (AacDecoder.h, AlacDecoder.h). Nothing is read from past the packet's end: what would be there reads as zeros, and
// hasRunOut() says that it was asked for, so that a decoder can ask once after many values.
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace phazite
{
class BitReader
{
public:
    explicit BitReader (std::span<const std::uint8_t> packet) noexcept
        : bytes (packet)
    {
    }

    // The next bits, from none to 32 of them, as a whole number; peek() stays where it is.
    std::uint32_t peek (int numBits) const noexcept
    {
        if (numBits == 0)
            return 0;

        const auto byte = place / 8;
        std::uint64_t next = 0;

        if (byte + sizeof (next) <= bytes.size())
            next = juce::ByteOrder::bigEndianInt64 (bytes.data() + byte);
        else
            for (std::size_t i = 0; i < sizeof (next); ++i)
                next = (next << 8) | (byte + i < bytes.size() ? bytes[byte + i] : 0u);

        return (std::uint32_t) ((next << (place % 8)) >> (64 - numBits));
    }

    std::uint32_t read (int numBits) noexcept
    {
        const auto value = peek (numBits);
        skip ((std::size_t) numBits);
        return value;
    }

    bool readFlag() noexcept { return read (1) != 0; }

    // A number with its sign, in two's complement.
    int readSigned (int numBits) noexcept { return (int) (read (numBits) << (32 - numBits)) >> (32 - numBits); }

    void skip (std::size_t numBits) noexcept { place += numBits; }
    void skipToByte() noexcept { place = (place + 7) / 8 * 8; }

    std::size_t getPlace() const noexcept { return place; } // in bits
    bool hasRunOut() const noexcept { return place > bytes.size() * 8; }

private:
    std::span<const std::uint8_t> bytes;
    std::size_t place = 0;
};
} // namespace phazite
