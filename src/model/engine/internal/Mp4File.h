// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound in an MP4 file (ISO/IEC 14496-12), and in the QuickTime file that it comes from: its tracks of sound, what each is
// coded in, where its packets lie in the file, and what of their sound is heard, as a coder begins with some silence. The
// file's outline may stand before the sound or after it, or in pieces between it, as what is recorded or sent bit by bit has
// it. Nothing the file says of itself is believed further than the file goes, so that a damaged one costs no more memory and
// time than it is long.
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace phazite
{
class Mp4File
{
public:
    struct Track
    {
        enum class Coding : std::uint8_t
        {
            aac,
            appleLossless,
            isProtected, // against copying, whatever is beneath
            other
        };

        Coding coding = Coding::other;
        juce::String codingName;             // as the file has it: four letters, and the number that MPEG-4 knows it by, if any
        std::span<const std::uint8_t> setup; // what its decoder begins with

        // What its packets are found by, in the file's own boxes.
        std::uint32_t number = 0;
        std::uint32_t timeScale = 0; // how many parts a second has in its times
        std::span<const std::uint8_t> tables, edits;
    };

    struct Packet
    {
        juce::int64 place = 0;
        std::uint32_t size = 0;
    };

    // Some of the packets' sound, in samples.
    struct Span
    {
        juce::int64 start = 0, length = 0;
    };

    struct Sound
    {
        std::vector<Packet> packets; // as far as the file has them
        std::vector<Span> heard;     // in order, each after the one before

        // Of Apple Lossless, in which a packet says itself how many samples it has: those before the last that the file has last
        // for fewer than most have, as where a program joined several sounds without coding them anew, or for no time at all
        // (the 4096 that last the shortest, those first).
        std::vector<std::size_t> shorter;
    };

    // Reads the file's outline. The stream stays the caller's, and is there as long as this is.
    explicit Mp4File (juce::InputStream&);

    bool isOne() const noexcept { return ! outline.empty(); }

    // The tracks of sound, those first that the file has switched on. What they point into is this file's.
    const std::vector<Track>& getTracks() const noexcept { return tracks; }

    // Finds a track's packets, whose sound has so many samples each.
    Sound findSound (const Track&, double sampleRate, int samplesPerPacket);

private:
    // A piece of the outline among the sound: where it begins in the file, and where it is in what was read of them all.
    struct Piece
    {
        juce::int64 place = 0;
        std::size_t from = 0, size = 0;
    };

    juce::InputStream& stream;
    const juce::int64 length;
    std::vector<std::uint8_t> outline, inPieces;
    std::vector<Piece> pieces;
    std::vector<Track> tracks;
    std::uint32_t timeScale = 0; // of the file's own times

    void readTrack (std::span<const std::uint8_t> box, std::vector<Track>& off);
    std::vector<std::uint8_t> read (juce::int64 place, juce::int64 size);
};
} // namespace phazite
