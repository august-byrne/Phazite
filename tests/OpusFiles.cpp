// SPDX-License-Identifier: AGPL-3.0-or-later
#include "OpusFiles.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <memory>

namespace phazite::test
{
namespace
{
    std::string writeLittleEndian (int bytesEach, std::initializer_list<juce::int64> numbers)
    {
        std::string bytes;

        for (const auto number : numbers)
            for (int i = 0; i < bytesEach; ++i)
                bytes += (char) (number >> (8 * i));

        return bytes;
    }

    // An Ogg file's page with one packet on it, whose sound ends so many samples from the start (RFC 3533).
    std::string makePage (const std::string& packet, int number, int kind, juce::int64 end)
    {
        const auto numPieces = packet.size() / 255 + 1; // of 255 bytes each, and one shorter, which ends it
        REQUIRE (numPieces <= 255);
        auto page = "OggS" + std::string { 0, (char) kind } + writeLittleEndian (8, { end }) + writeLittleEndian (4, { 1, number, 0 })
                    + (char) numPieces + std::string (numPieces - 1, '\xff') + (char) (packet.size() % 255) + packet;
        std::uint32_t check = 0;

        for (const auto byte : page)
        {
            check ^= (std::uint32_t) (unsigned char) byte << 24;

            for (int bit = 0; bit < 8; ++bit)
                check = (check << 1) ^ ((check & 0x80000000u) != 0 ? 0x04c11db7u : 0u);
        }

        return page.replace (22, 4, writeLittleEndian (4, { check }));
    }
} // namespace

std::string readBytes (const juce::File& file)
{
    juce::MemoryBlock bytes;
    REQUIRE (file.loadFileAsData (bytes));
    return { bytes.begin(), bytes.end() };
}

int read16 (const std::string& bytes, size_t at)
{
    REQUIRE (at + 2 <= bytes.size());
    return ((unsigned char) bytes[at] << 8) + (unsigned char) bytes[at + 1];
}

juce::int64 read32 (const std::string& bytes, size_t at)
{
    return (juce::int64) read16 (bytes, at) * 65536 + read16 (bytes, at + 2);
}

//==============================================================================
Boxes::Boxes (const std::string& bytes)
{
    read (bytes, 0, {});
}

void Boxes::read (const std::string& bytes, size_t at, const std::string& path)
{
    // Those with others in them, and how much comes before these.
    static const std::map<std::string, size_t> outer { { "moov", 0 }, { "trak", 0 }, { "edts", 0 }, { "mdia", 0 },  { "minf", 0 },
                                                       { "dinf", 0 }, { "stbl", 0 }, { "stsd", 8 }, { "Opus", 28 }, { "dref", 8 } };

    while (at < bytes.size())
    {
        const auto size = (size_t) read32 (bytes, at);
        const auto name = bytes.substr (at + 4, 4);
        REQUIRE (size >= 8);
        REQUIRE (at + size <= bytes.size());
        const auto inside = bytes.substr (at + 8, size - 8);
        const auto place = path + name + (name == "trak" && ++numTracks > 1 ? std::to_string (numTracks) : "");
        CHECK (contents.count (place) == 0);
        contents[place] = inside;
        order << juce::String (place) << " ";

        if (const auto found = outer.find (name); found != outer.end())
            read (inside, found->second, place + "/");

        at += size;
    }
}

const std::string& Boxes::operator[] (const std::string& path) const
{
    const auto found = contents.find (path);
    REQUIRE_MESSAGE (found != contents.end(), path);
    return found->second;
}

const std::string& Boxes::ofTrack (int track, const std::string& path) const
{
    return (*this)["moov/trak" + (track > 1 ? std::to_string (track) : std::string()) + "/" + path];
}

std::vector<juce::int64> readTable (const std::string& table, int columns)
{
    std::vector<juce::int64> numbers;
    REQUIRE ((juce::int64) table.size() == 8 + 4 * columns * read32 (table, 4));

    for (size_t at = 8; at < table.size(); at += 4)
        numbers.push_back (read32 (table, at));

    return numbers;
}

std::vector<std::string> readPackets (const std::string& bytes, const Boxes& boxes, int track)
{
    const std::string tables ("mdia/minf/stbl/");
    const auto perChunk = readTable (boxes.ofTrack (track, tables + "stsc"), 3),
               chunks = readTable (boxes.ofTrack (track, tables + "stco"), 1);
    const auto& sizes = boxes.ofTrack (track, tables + "stsz");
    std::vector<std::string> packets;

    for (size_t chunk = 0, row = 0; chunk < chunks.size(); ++chunk)
    {
        // A row holds from its chunk to the next row's.
        if (3 * (row + 1) < perChunk.size() && perChunk[3 * (row + 1)] == (juce::int64) chunk + 1)
            ++row;

        auto at = (size_t) chunks[chunk];

        for (juce::int64 i = 0; i < perChunk[3 * row + 1]; ++i)
        {
            const auto size = (size_t) read32 (sizes, 12 + 4 * packets.size());
            REQUIRE (at + size <= bytes.size());
            packets.push_back (bytes.substr (at, size));
            at += size;
        }
    }

    CHECK ((juce::int64) packets.size() == read32 (sizes, 8));
    return packets;
}

juce::AudioBuffer<float> playTrack (const std::string& bytes, int track)
{
    const Boxes boxes (bytes);
    const auto packets = readPackets (bytes, boxes, track);
    const auto place = readTable (boxes.ofTrack (track, "edts/elst"), 3); // how long the sound is, and where in the packets
    REQUIRE (place.size() == 3);

    // What an Ogg file says of its sound before it: two channels, what to leave out before it, its rate, and who wrote it.
    auto ogg = makePage ("OpusHead" + std::string { 1, 2 } + writeLittleEndian (2, { place[1] }) + writeLittleEndian (4, { 48000 })
                             + std::string (3, 0),
                         0, 2, 0)
               + makePage ("OpusTags" + writeLittleEndian (4, { 0, 0 }), 1, 0, 0);

    for (size_t i = 0; i < packets.size(); ++i)
        ogg += makePage (packets[i], (int) i + 2, i + 1 == packets.size() ? 4 : 0,
                         std::min<juce::int64> (960 * ((juce::int64) i + 1), place[1] + place[0]));

    const std::unique_ptr<juce::AudioFormatReader> reader (juce::OpusAudioFormat().createReaderFor (
        std::make_unique<juce::MemoryInputStream> (ogg.data(), ogg.size(), false).release(), true));
    REQUIRE (reader != nullptr);
    REQUIRE (reader->lengthInSamples == place[0]);
    juce::AudioBuffer<float> played (2, (int) place[0]);
    REQUIRE (reader->read (&played, 0, played.getNumSamples(), 0, true, true));
    return played;
}
} // namespace phazite::test
