// SPDX-License-Identifier: AGPL-3.0-or-later
// What AAC's standard fixes in tables (ISO/IEC 14496-3, subpart 4), as its decoder asks for it (AacDecoder.h): the Huffman
// codes that a packet's numbers are written in, and the bands its lines are in at each sample rate.
#pragma once

#include "BitReader.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace phazite::aac
{
// One of AAC's sets of codes, each of which stands for four values, two, or one: the lowest bits of a code say which it is
// among those of its length, so that how many there are of each length, and what they stand for in order, is all of it.
class Codebook
{
public:
    using Values = std::array<std::int8_t, 4>;

    // Signed codes stand for values with their sign, from -highest to highest, others for their size, from none to highest.
    Codebook (std::span<const std::uint8_t> counts, std::span<const std::uint16_t> symbols, int numValues, int highest, bool isSigned);

    // What the next code of a packet stands for. There is none that stands for nothing.
    const Values& read (BitReader&) const noexcept;

    int getNumValues() const noexcept { return numValues; }
    bool hasSigns() const noexcept { return withSigns; }

private:
    static constexpr int quickBits = 9;

    struct Code
    {
        std::uint16_t index = 0;
        std::uint8_t length = 0; // none for a longer code than quickBits
    };

    struct Length
    {
        std::uint32_t first = 0, count = 0; // the first code of this length, and how many there are
        std::uint32_t index = 0;            // the first one's
    };

    const int numValues;
    const bool withSigns;
    std::array<Code, 1 << quickBits> quick {}; // by the next bits
    std::vector<Length> lengths;               // by the length
    std::vector<Values> values;                // in the order of the codes
};

// The codes of a band's values (codebooks 1 to 11); those of how the scales of two bands differ, and by how much such a value
// is more than the difference it stands for.
const Codebook& getCodebook (int number);
const Codebook& getScaleCodebook();
inline constexpr int scaleDifferenceOffset = 60;

// The bands of a packet's 1024 lines, and of each of eight short windows' 128: where each starts, and where the last one ends;
// and the highest that temporal noise shaping reaches to.
struct Bands
{
    std::span<const std::uint16_t> edges;
    int numShaped = 0;

    int getNumBands() const noexcept { return (int) edges.size() - 1; }
};

const Bands& getBands (int rateIndex, bool isShort);

// The sample rates that a file names by their number, and the number of one whose tables another rate has.
inline constexpr std::array<int, 13> sampleRates {
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350
};
int findRateIndex (double sampleRate) noexcept;
} // namespace phazite::aac
