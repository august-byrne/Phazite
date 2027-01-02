// SPDX-License-Identifier: AGPL-3.0-or-later
// M4A files (src/song/engine/M4aFile.h), made for the tests packet by packet (M4aFiles.h): their sound is what the standard
// makes of AAC's packets and to the last bit what went into Apple Lossless ones, from the first sample that is heard to the
// last, the same however a place is reached, in each form that programs write the file in; a file that can't be read says why;
// and one plays in Phazite as the same sound in a WAV file does. What an import says of files with nothing to play is in
// AudioWorkTests.cpp, and damaged files by the thousand are in FuzzTests.cpp.
#include "EnginePlayback.h"
#include "M4aFiles.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "devices/amp/Amp.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/Preview.h"
#include "services/Library.h"
#include "services/Settings.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/internal/AudioClips.h"
#include "song/arrangement/internal/AudioWork.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Import.h"
#include "song/arrangement/internal/Transients.h"
#include "song/devices/internal/AmpSound.h"
#include "song/devices/internal/ReverbSound.h"
#include "song/devices/internal/SamplerSound.h"
#include "song/engine/AudioFiles.h"
#include "song/engine/M4aFile.h"
#include "song/engine/internal/AacTables.h"
#include "song/engine/internal/BitReader.h"
#include "song/engine/internal/Mp4File.h"
#include "song/mixer/internal/Mixer.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace m4a = phazite::test::m4a;

namespace
{
using Samples = std::vector<std::vector<int>>; // of each channel, as a reader gives them: whole numbers, or a float's bits

std::unique_ptr<juce::AudioFormatReader> openFile (const juce::MemoryBlock& file)
{
    return std::unique_ptr<juce::AudioFormatReader> (phazite::M4aFormat().createReaderFor (new juce::MemoryInputStream (file, true), true));
}

Samples readPart (juce::AudioFormatReader& reader, juce::int64 start, int numSamples)
{
    Samples samples (reader.numChannels, std::vector<int> ((std::size_t) numSamples, -1));
    std::vector<int*> channels;

    for (auto& channel : samples)
        channels.push_back (channel.data());

    REQUIRE (reader.read (channels.data(), (int) channels.size(), start, numSamples, false));
    return samples;
}

Samples readAll (juce::AudioFormatReader& reader)
{
    return readPart (reader, 0, (int) reader.lengthInSamples);
}

Samples readFile (const juce::MemoryBlock& file)
{
    const auto reader = openFile (file);
    REQUIRE (reader != nullptr);
    return readAll (*reader);
}

Samples takePart (const Samples& samples, int start, int numSamples)
{
    Samples part;

    for (const auto& channel : samples)
        part.emplace_back (channel.begin() + start, channel.begin() + start + numSamples);

    return part;
}

Samples join (Samples samples, const Samples& more)
{
    for (std::size_t channel = 0; channel < samples.size(); ++channel)
        samples[channel].insert (samples[channel].end(), more[channel].begin(), more[channel].end());

    return samples;
}

// Where each channel of a packet is in a WAV file: the centre first, in every layout with more than two.
int getPlace (int channel, int numChannels)
{
    static constexpr int places[][6] { { 0 }, { 0, 1 }, { 2, 0, 1 }, { 2, 0, 1, 3 }, { 2, 0, 1, 3, 4 }, { 2, 0, 1, 4, 5, 3 } };
    return places[numChannels - 1][channel];
}

// How far a file's sound is from that of its packets at the most, in dB of the channel's own highest.
double getDifference (const Samples& read, const std::vector<std::vector<double>>& expected)
{
    auto worst = -300.0;

    for (std::size_t channel = 0; channel < expected.size(); ++channel)
    {
        const auto& samples = read[(std::size_t) getPlace ((int) channel, (int) expected.size())];
        REQUIRE (samples.size() == expected[channel].size());
        auto off = 0.0, highest = 1.0e-9;

        for (std::size_t i = 0; i < samples.size(); ++i)
        {
            off = std::max (off, std::abs ((double) std::bit_cast<float> (samples[i]) - expected[channel][i]));
            highest = std::max (highest, std::abs (expected[channel][i]));
        }

        worst = std::max (worst, 20.0 * std::log10 (off / highest + 1.0e-15));
    }

    return worst;
}

double getLevel (const std::vector<int>& samples, int start, int numSamples)
{
    auto sum = 0.0;

    for (int i = start; i < start + numSamples; ++i)
    {
        const auto sample = (double) std::bit_cast<float> (samples[(std::size_t) i]);
        sum += sample * sample;
    }

    return 10.0 * std::log10 (sum / numSamples + 1.0e-30);
}

m4a::Track makeTrack (const std::vector<m4a::AacPacket>& packets, int rateIndex, int numChannels, int version = 0)
{
    m4a::Track track { .description = m4a::describeAac (rateIndex, numChannels, version),
                       .packets = {},
                       .sampleRate = phazite::aac::sampleRates[(std::size_t) rateIndex] };

    for (const auto& packet : packets)
        track.packets.push_back (m4a::writeAac (packet, rateIndex));

    return track;
}

// Makes noise of some bands that have nothing, or lines.
void addNoise (std::vector<m4a::AacPacket>& packets, juce::Random& random)
{
    for (auto& packet : packets)
        for (auto& part : packet)
            for (auto& channel : part.channels)
                for (auto& band : channel.bands)
                    if (band.coding < 13 && random.nextInt (4) == 0)
                        band = { .coding = 13, .level = 40 + random.nextInt (20) };
}

constexpr int rate44 = 4; // AAC's number for 44.1 kHz

// Ten packets of stereo sound at 44.1 kHz, with all that a packet can have.
m4a::Track makeStereo (int seed = 1, int numPackets = 10)
{
    juce::Random random (seed * 7919);
    auto packets = m4a::makeRandomAac (random, rate44, 2, numPackets);
    addNoise (packets, random);
    return makeTrack (packets, rate44, 2);
}

// A sound for a coder that loses nothing: silent in places, loud in others, and as high and as low as it can be in some.
std::vector<std::vector<int>> makeSamples (juce::Random& random, int numChannels, int numSamples, int bitsPerSample)
{
    const auto highest = (double) ((juce::int64 { 1 } << (bitsPerSample - 1)) - 1);
    std::vector<std::vector<int>> channels ((std::size_t) numChannels);

    for (auto& channel : channels)
    {
        const auto turn = 0.01 + 0.2 * random.nextDouble();

        for (int i = 0; i < numSamples; ++i)
            switch (i / 200 % 6)
            {
                case 2:
                    channel.push_back (0);
                    break;

                case 3:
                    channel.push_back (random.nextInt (5) - 2);
                    break;

                case 4:
                    channel.push_back ((int) (random.nextBool() ? highest : -highest - 1.0));
                    break;

                case 5:
                    channel.push_back ((int) (highest * (random.nextDouble() - 0.5)));
                    break;

                default:
                    channel.push_back ((int) std::llround (highest * 0.7 * std::sin (turn * i)));
                    break;
            }
    }

    return channels;
}

m4a::Track makeLossless (const std::vector<std::vector<int>>& samples, const m4a::Lossless& form, juce::Random& random, int version = 0)
{
    const auto left = (int) samples[0].size() % form.samplesPerPacket;
    return { .description = m4a::describeLossless (form, version),
             .packets = m4a::writeLossless (samples, form, random),
             .samplesPerPacket = form.samplesPerPacket,
             .samplesInLast = left,
             .sampleRate = form.sampleRate };
}

// Files of a sound each joined into one as programs do it that leave the packets as they are: the last of each part has fewer
// samples than the others, which the file says by how long it lasts.
m4a::Track joinTracks (const std::vector<m4a::Track>& parts)
{
    auto all = parts.front();
    all.packets.clear();

    for (const auto& part : parts)
        for (std::size_t packet = 0; packet < part.packets.size(); ++packet)
        {
            const auto isShorter = packet + 1 == part.packets.size() && part.samplesInLast > 0;
            all.packets.push_back (part.packets[packet]);
            all.lasting.push_back (isShorter ? part.samplesInLast : part.samplesPerPacket);
        }

    return all;
}

m4a::Bytes fromHex (const char* hex)
{
    juce::MemoryBlock block;
    block.loadFromHexString (hex);
    return { block.begin(), block.end() };
}

// A channel of AAC at 44.1 kHz with lines in its first bands, in one window.
m4a::AacChannel makeChannel (int numBands = 8)
{
    const auto& edges = phazite::aac::getBands (rate44, false).edges;
    m4a::AacChannel channel;
    channel.layout.numBands = numBands;

    for (std::size_t band = 0; band < (std::size_t) numBands; ++band)
        channel.bands.push_back (
            { .coding = 1, .level = 120, .numbers = std::vector<int> ((std::size_t) (edges[band + 1] - edges[band]), 1) });

    return channel;
}

// A packet after what coders write along that isn't sound: so many bytes of filling, which end within a byte, and of data, which may
// begin on the next whole one.
m4a::Bytes putBehindOther (const m4a::Bytes& packet, int numBytesOfData, bool isOnByte, int numBytesOfFilling)
{
    m4a::BitWriter bits;
    bits.write (6, 3);
    bits.write ((std::uint32_t) std::min (numBytesOfFilling, 15), 4);

    if (numBytesOfFilling >= 15)
        bits.write ((std::uint32_t) numBytesOfFilling - 14, 8);

    for (int i = 0; i < numBytesOfFilling; ++i)
        bits.write (0xff, 8);

    bits.write (4, 3);
    bits.write (0, 4);
    bits.writeFlag (isOnByte);
    bits.write ((std::uint32_t) std::min (numBytesOfData, 255), 8);

    if (numBytesOfData >= 255)
        bits.write ((std::uint32_t) numBytesOfData - 255, 8);

    if (isOnByte)
        bits.fillByte();

    for (int i = 0; i < numBytesOfData; ++i)
        bits.write (0xff, 8);

    bits.write (packet);
    return bits.getBytes();
}

// Why a file can't be read, as the user is told.
juce::String explain (const juce::MemoryBlock& file, const juce::String& name = "Memo.m4a")
{
    const phazite::test::TemporaryFolder temp;
    const auto onDisk = temp.folder.getChildFile ("Copy.m4a");
    REQUIRE (onDisk.replaceWithData (file.getData(), file.getSize()));
    const auto why = phazite::M4aFormat().describeProblem (onDisk, name);
    CHECK ((openFile (file) == nullptr) == why.isNotEmpty());
    return why;
}

// Numbers as an MP4 file has them, each in so many bits; and parts of one, one after another.
m4a::Bytes toBytes (std::initializer_list<std::uint64_t> numbers, int numBits = 32)
{
    m4a::BitWriter bits;

    for (const auto number : numbers)
    {
        if (numBits > 32)
            bits.write ((std::uint32_t) (number >> 32), numBits - 32);

        bits.write ((std::uint32_t) number, std::min (numBits, 32));
    }

    return bits.getBytes();
}

m4a::Bytes joinBytes (std::initializer_list<m4a::Bytes> parts)
{
    m4a::Bytes joined;

    for (const auto& part : parts)
        joined.insert (joined.end(), part.begin(), part.end());

    return joined;
}

// A WAV file in the form for more than 4 GB, which says how many samples of sound it has, and has as many as given.
juce::File writeLongWav (const juce::File& file, juce::int64 lengthSaid, int numSamples, int numBytesPerSample = 1, int numChannels = 1,
                         int sampleRate = 8000)
{
    const auto numBytesPerFrame = numBytesPerSample * numChannels;
    const auto numBytesSaid = lengthSaid * numBytesPerFrame;
    juce::MemoryOutputStream out;
    out.write ("RF64", 4);
    out.writeInt (-1);
    out.write ("WAVEds64", 8);
    out.writeInt (28);
    out.writeInt64 (numBytesSaid + 72);
    out.writeInt64 (numBytesSaid);
    out.writeInt64 (lengthSaid);
    out.writeInt (0);
    out.write ("fmt ", 4);
    out.writeInt (16);
    out.writeShort (1); // plain numbers
    out.writeShort ((short) numChannels);
    out.writeInt (sampleRate);
    out.writeInt (sampleRate * numBytesPerFrame);
    out.writeShort ((short) numBytesPerFrame);
    out.writeShort ((short) (8 * numBytesPerSample));
    out.write ("data", 4);
    out.writeInt (numSamples * numBytesPerFrame);

    for (int i = 0; i < numSamples * numBytesPerFrame; ++i)
        out.writeByte ((char) (i % 100));

    REQUIRE (file.replaceWithData (out.getData(), out.getDataSize()));
    return file;
}

// A file's bytes, which count how often another place in them is looked up.
class CountedPlaces final : public juce::MemoryInputStream
{
public:
    CountedPlaces (const juce::MemoryBlock& file, int& numLookedUp)
        : juce::MemoryInputStream (file, true),
          count (numLookedUp)
    {
    }

    bool setPosition (juce::int64 place) override
    {
        ++count;
        return juce::MemoryInputStream::setPosition (place);
    }

private:
    int& count;
};

// A kind of file of which nothing is there but how long it says its sound is, in how many channels, and how many bytes it has.
struct Said
{
    juce::int64 numSamples;
    int numChannels;
    juce::int64 numBytes;
};

class SaidFormat final : public juce::AudioFormat
{
public:
    explicit SaidFormat (const Said& ofFile)
        : juce::AudioFormat ("Said", ".said"),
          said (ofFile)
    {
    }

    juce::Array<int> getPossibleSampleRates() override { return {}; }
    juce::Array<int> getPossibleBitDepths() override { return {}; }
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }

    juce::AudioFormatReader* createReaderFor (juce::InputStream* stream, bool) override { return new Reader (stream, said); }
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>&,
                                                              const juce::AudioFormatWriterOptions&) override
    {
        return {};
    }
    using juce::AudioFormat::createWriterFor;

    struct Stream final : juce::InputStream
    {
        explicit Stream (juce::int64 numBytes)
            : length (numBytes)
        {
        }

        juce::int64 getTotalLength() override { return length; }
        bool isExhausted() override { return true; }
        int read (void*, int) override { return 0; }
        juce::int64 getPosition() override { return 0; }
        bool setPosition (juce::int64) override { return true; }

        const juce::int64 length;
    };

private:
    struct Reader final : juce::AudioFormatReader
    {
        Reader (juce::InputStream* stream, const Said& ofFile)
            : juce::AudioFormatReader (stream, "Said")
        {
            sampleRate = 48000.0;
            bitsPerSample = 16;
            lengthInSamples = ofFile.numSamples;
            numChannels = (unsigned int) ofFile.numChannels;
        }

        bool readSamples (int* const*, int, int, juce::int64, int) override { return true; }
    };

    const Said said;
};
} // namespace

//==============================================================================
TEST_CASE ("M4A: an AAC packet's numbers become the sound that the standard makes of them, at every rate and in every layout")
{
    juce::Random random (20270101);

    for (int rate = 0; rate < (int) phazite::aac::sampleRates.size(); ++rate)
        for (const auto numChannels : { 1 + rate % 6, 1 + (rate + 3) % 6 })
        {
            CAPTURE (rate);
            CAPTURE (numChannels);
            constexpr int numPackets = 5;
            const auto packets = m4a::makeRandomAac (random, rate, numChannels, numPackets);
            const auto reader = openFile (m4a::makeFile ({ makeTrack (packets, rate, numChannels) }));
            REQUIRE (reader != nullptr);
            CHECK (reader->sampleRate == doctest::Approx (phazite::aac::sampleRates[(std::size_t) rate]));
            CHECK (reader->numChannels == (unsigned int) numChannels);
            REQUIRE (reader->lengthInSamples == numPackets * 1024);
            CHECK (reader->usesFloatingPointData);
            CHECK (getDifference (readAll (*reader), m4a::playAac (packets, rate)) < -100.0);
        }
}

TEST_CASE ("M4A: AAC's codes and bands are the standard's, each of them")
{
    // All of them as one number, as it was when FFmpeg's decoder made the same sound of packets with every code, at every rate.
    namespace aac = phazite::aac;
    std::uint64_t all = 0xcbf29ce484222325u;
    const auto add = [&all] (int value)
    {
        for (int shift = 0; shift < 32; shift += 8)
            all = (all ^ (((std::uint32_t) value >> shift) & 0xffu)) * 0x100000001b3u;
    };

    static constexpr int numCodes[] { 121, 81, 81, 81, 81, 81, 81, 64, 64, 169, 169, 289 };

    for (int book = 0; book <= 11; ++book)
    {
        CAPTURE (book);
        const auto& codebook = book == 0 ? aac::getScaleCodebook() : aac::getCodebook (book);
        auto count = 0;
        std::uint64_t next = 0;

        for (; next < (std::uint64_t) 1 << 32; ++count) // each code begins where the one before it ends
        {
            m4a::BitWriter code;
            code.write ((std::uint32_t) next, 32);
            phazite::BitReader bits (code.getBytes());
            const auto values = codebook.read (bits);
            const auto length = (int) bits.getPlace();
            REQUIRE (length > 0);
            add (length);

            for (const auto value : values)
                add (value);

            next += (std::uint64_t) 1 << (32 - length);
        }

        CHECK (count == numCodes[book]);
        CHECK (next == (std::uint64_t) 1 << 32);
    }

    for (int rate = 0; rate < (int) aac::sampleRates.size(); ++rate)
        for (const auto isShort : { false, true })
        {
            const auto& bands = aac::getBands (rate, isShort);
            CHECK (bands.edges.front() == 0);
            CHECK (bands.edges.back() == (isShort ? 128 : 1024));
            add (bands.numShaped);

            for (const auto edge : bands.edges)
                add (edge);
        }

    CHECK (all == 14458207175190654262u);
}

TEST_CASE ("M4A: packets that other programs' coders wrote sound as other programs play them")
{
    SUBCASE ("AAC by Fraunhofer's: a note of 440 Hz that swells and fades, as FFmpeg plays it")
    {
        m4a::Track track {
            .description = m4a::describeAac (8, 1),
            .packets = { fromHex ("01404280a307"),
                         fromHex ("00e89fb03f37c032204c82be0503120af81a4c5f143f38be341c7f54f6bb01114c66694054a02a5015280899b1eb"
                                  "b810091484603329c652e452428c4b178423dbfd2f971ce4430f02092e27788c942617e67471260acd12217b2735"
                                  "63e359a01859e5ddde5b3462dd2566a1401b19f3f3f8fa077f4fb4beef8b73a7fb5c7c52319a4b99f9bc8e651591"
                                  "fda765724eaadbb97b092dce877de4b07508eb6c63e8a47a07be31f672653f295e3dcdc4789685d946bd5e623fef"
                                  "8849ed8163c6563375b6dfc0"),
                         fromHex ("0124f588965619143414f447934353389c01e3ea0da78ff1f01df7f721933541a0d065a7b72e51ad4e443a325c6f"
                                  "244a94af98cfd98a9a8b3abcd8b03bbbe1238337c7c19df7d04ffc7c01ef08e0"),
                         fromHex ("01163580d620d88402210108cff0aa02e45cebb423e26fa244be33fd0325ce7619f97a8015280160b800002510b3"
                                  "6c0b001c"),
                         fromHex ("01363580cc30190c0626090849ff7b70701a9b16da1b823f5082aa2023f8fb3e0fdd220045145145144810ad6a06"
                                  "a4210d4842108522002917") },
            .sampleRate = 16000
        };
        const auto sound = readFile (m4a::makeFile ({ track }));
        static constexpr double expected[] { -0.056325, 0.060213, 0.025235,  -0.192694, 0.354360, -0.388430, 0.227054, 0.063556,
                                             -0.338820, 0.458045, -0.374945, 0.166397,  0.033236, -0.126381, 0.111122 };
        REQUIRE (sound[0].size() == 5 * 1024);

        for (std::size_t i = 0; i < std::size (expected); ++i)
        {
            CAPTURE (i);
            CHECK (std::abs (std::bit_cast<float> (sound[0][2400 + 160 * i]) - expected[i]) < 2.0e-6);
        }
    }

    SUBCASE ("Apple Lossless by FFmpeg's: a plucked note on the left, a steady one on the right, to the last bit")
    {
        const m4a::Lossless form { .sampleRate = 44100 };
        const m4a::Track track {
            .description = m4a::describeLossless (form),
            .packets = { fromHex ("200010000000c000000b0c00d1fefa00a9ffb20029fff40b0c00c7fef600d5ff740053ffe60ff89b17fe2248fddefb9d94a0a38a"
                                  "4042498228f433c3b05092630e439f12d0610c88b02c9f0000448c7ec591d8ef8479a86e2f1080cd4ef495ca273c6e5126241604"
                                  "559cbace5c616a6804a2a567d8847e21d8c5a307863b5e86c39e1b300454a1001c3c98e64621920f07fc3e77ff0ceb77f8d673c5"
                                  "f2c63c14239294f4e4ae4ae8d21a22bc67b7e7329ab32d280136099ee390ba3e21464536a860fe6e37a00363c53e41afcf718370"
                                  "728db5be4398240049323c9778dc750a5261ded0fedcdf00367928c835fdf331ae9ca36d6f90e60900124c8f25de371d42949877"
                                  "b43ff0") },
            .samplesPerPacket = 4096,
            .samplesInLast = 96,
            .sampleRate = 44100
        };
        const auto sound = readFile (m4a::makeFile ({ track }));
        REQUIRE (sound.size() == 2);
        REQUIRE (sound[0].size() == 96);

        for (std::size_t i = 0; i < 96; ++i)
        {
            CAPTURE (i);
            constexpr auto turn = 2.0 * std::numbers::pi;
            const auto left = 0.6 * std::exp ((double) i / -40.0) * std::sin (turn * (double) i / 24.0);
            const auto right = 0.3 * std::sin (turn * (double) i / 15.0);
            CHECK ((sound[0][i] >> 16) == std::lround (left * 32768.0));
            CHECK ((sound[1][i] >> 16) == std::lround (right * 32768.0));
        }
    }
}

TEST_CASE ("M4A: a rate that AAC has no number for is read as it is written, with the bands of the one nearest to it")
{
    juce::Random random (5);
    const auto packets = m4a::makeRandomAac (random, rate44, 1, 4);
    auto track = makeTrack (packets, rate44, 1);
    const auto byNumber = readFile (m4a::makeFile ({ track }));

    for (const auto rate : { 44100, 40000 })
    {
        CAPTURE (rate);
        m4a::BitWriter setup;
        setup.write (2, 5);
        setup.write (15, 4);
        setup.write ((std::uint32_t) rate, 24);
        setup.write (1, 4);
        setup.write (0, 3);
        track.description = m4a::describe ("mp4a", m4a::makeMpeg4Setup (setup.getBytes()));
        track.sampleRate = rate;
        const auto reader = openFile (m4a::makeFile ({ track }));
        REQUIRE (reader != nullptr);
        CHECK (reader->sampleRate == doctest::Approx (rate));
        CHECK ((readAll (*reader) == byNumber));
    }
}

TEST_CASE ("M4A: the noise of an AAC file is as loud as it says, the same each time, and the same in both channels where they share it")
{
    const auto& bands = phazite::aac::getBands (rate44, false);
    auto band = 0;

    while (bands.edges[(std::size_t) band + 1] - bands.edges[(std::size_t) band] != 32)
        ++band;

    constexpr int numPackets = 40, level = 60;

    // A channel in which only that band has anything, or it and those after it.
    const auto makeChannel = [&] (const std::vector<m4a::AacBand>& ofBands)
    {
        m4a::AacChannel channel;
        channel.layout.numBands = bands.getNumBands();
        channel.bands.resize ((std::size_t) bands.getNumBands());
        std::copy (ofBands.begin(), ofBands.end(), channel.bands.begin() + band);
        return channel;
    };

    const m4a::AacBand noise { .coding = 13, .level = level };

    SUBCASE ("Loudness: that of lines with as much in them")
    {
        std::vector<m4a::AacPacket> ofNoise, ofLines;
        juce::Random random (3);

        for (int i = 0; i < numPackets; ++i)
        {
            m4a::AacBand lines { .coding = 1, .level = 100 + level - 2 * 5 }; // 2^5 lines of 1, whose squares add up to the noise's

            for (int line = 0; line < 32; ++line)
                lines.numbers.push_back (random.nextBool() ? 1 : -1);

            ofNoise.push_back ({ { .channels = { makeChannel ({ noise }) } } });
            ofLines.push_back ({ { .channels = { makeChannel ({ lines }) } } });
        }

        const auto sound = readFile (m4a::makeFile ({ makeTrack (ofNoise, rate44, 1) }))[0];
        const auto asLoud = readFile (m4a::makeFile ({ makeTrack (ofLines, rate44, 1) }))[0];
        constexpr int first = 1024, length = (numPackets - 2) * 1024;
        CHECK (getLevel (sound, first, length) == doctest::Approx (getLevel (asLoud, first, length)).epsilon (0.005));

        // And what the standard says: the squares of the band's lines add up to 2^(level / 2), half of which a cosine has in its
        // mean, where full scale is 32768 times the lines.
        const auto getExpected = [] (double squares) { return 10.0 * std::log10 (squares / 2.0) - 20.0 * std::log10 (32768.0 * 1024.0); };
        CHECK (getLevel (sound, first, length) == doctest::Approx (getExpected (std::exp2 (level / 2.0))).epsilon (0.005));

        // It isn't the same in one packet as in the next.
        CHECK_FALSE (std::equal (sound.begin() + 4096, sound.begin() + 5120, sound.begin() + 5120));

        // And of several bands each is as loud as it says: the last one louder than the others.
        const std::vector<m4a::AacPacket> several (
            (std::size_t) numPackets,
            { { .channels = { makeChannel ({ noise, { .coding = 13, .level = 48 }, { .coding = 13, .level = 66 } }) } } });
        CHECK (getLevel (readFile (m4a::makeFile ({ makeTrack (several, rate44, 1) }))[0], first, length)
               == doctest::Approx (getExpected (std::exp2 (30.0) + std::exp2 (24.0) + std::exp2 (33.0))).epsilon (0.005));
    }

    SUBCASE ("Two channels")
    {
        const auto play = [&] (bool isTogether, const m4a::AacBand& ofRight)
        {
            m4a::AacPart part { .channels = { makeChannel ({ noise }), makeChannel ({ ofRight }) }, .haveOneLayout = true };
            part.together.resize ((std::size_t) bands.getNumBands());
            part.together[(std::size_t) band] = isTogether;
            return readFile (m4a::makeFile ({ makeTrack (std::vector<m4a::AacPacket> (4, { part }), rate44, 2) }));
        };

        const auto shared = play (true, noise), apart = play (false, noise);
        CHECK ((shared[0] == shared[1]));
        CHECK_FALSE ((apart[0] == apart[1]));
        CHECK ((apart[0] == shared[0]));
        CHECK ((play (false, noise) == apart));

        // The right channel's as the left one's, at half the height, and turned over.
        const auto half = play (false, { .coding = 14, .level = 4 });
        auto differs = false;

        for (std::size_t i = 0; i < half[0].size(); ++i)
            differs = differs || std::abs (std::bit_cast<float> (half[0][i]) + 2.0f * std::bit_cast<float> (half[1][i])) > 1.0e-6f;

        CHECK_FALSE (differs);
        CHECK ((half[0] == shared[0]));
    }
}

TEST_CASE ("M4A: what goes into Apple Lossless comes out to the last bit, at each depth and in every layout")
{
    juce::Random random (11);

    for (const auto depth : { 16, 20, 24, 32 })
        for (int numChannels = 1; numChannels <= 6; ++numChannels)
        {
            CAPTURE (depth);
            CAPTURE (numChannels);
            const m4a::Lossless form { .bitsPerSample = depth,
                                       .numChannels = numChannels,
                                       .samplesPerPacket = numChannels == 2 ? 4096 : 512,
                                       .sampleRate = depth == 16 ? 44100 : 96000 };
            const auto samples = makeSamples (random, numChannels, 5000, depth);
            const auto reader = openFile (m4a::makeFile ({ makeLossless (samples, form, random) }));
            REQUIRE (reader != nullptr);
            CHECK (reader->sampleRate == doctest::Approx (form.sampleRate));
            CHECK (reader->bitsPerSample == (unsigned int) (depth == 20 ? 24 : depth));
            CHECK_FALSE (reader->usesFloatingPointData);
            REQUIRE (reader->numChannels == (unsigned int) numChannels);
            REQUIRE (reader->lengthInSamples == 5000);
            const auto read = readAll (*reader);
            auto numWrong = 0;

            for (int channel = 0; channel < numChannels; ++channel)
                for (std::size_t i = 0; i < 5000; ++i)
                    if (read[(std::size_t) getPlace (channel, numChannels)][i] >> (32 - depth) != samples[(std::size_t) channel][i])
                        ++numWrong;

            CHECK (numWrong == 0);
        }
}

TEST_CASE ("M4A: what coders write into packets besides the sound is passed over, however much it is")
{
    juce::Random random (13);
    const auto lossless = makeLossless (makeSamples (random, 2, 2000, 16), { .samplesPerPacket = 512 }, random);

    for (const auto& track : { makeStereo (10, 4), lossless })
    {
        const auto plain = readFile (m4a::makeFile ({ track }));

        for (const auto& [numBytesOfData, isOnByte, numBytesOfFilling] :
             { std::tuple (3, false, 3), { 3, true, 14 }, { 254, true, 15 }, { 255, false, 16 }, { 400, true, 269 } })
        {
            const auto ofData = numBytesOfData, ofFilling = numBytesOfFilling;
            CAPTURE (ofData);
            CAPTURE (ofFilling);
            auto other = track;

            for (auto& packet : other.packets)
                packet = putBehindOther (packet, numBytesOfData, isOnByte, numBytesOfFilling);

            CHECK ((readFile (m4a::makeFile ({ other })) == plain));
        }
    }
}

TEST_CASE ("M4A: a packet with what its coding doesn't have is silent as a whole, and harms none after it")
{
    // Whether one among good packets sounds like one of no bytes, which is silent.
    const auto isSilent = [] (m4a::Track track, const m4a::Bytes& good, const m4a::Bytes& packet)
    {
        track.packets = { good, good, packet, good, good };
        const auto read = readFile (m4a::makeFile ({ track }));
        track.packets[2].clear();
        return read == readFile (m4a::makeFile ({ track }));
    };
    const auto withBits = [] (m4a::Bytes bytes, int place, std::uint32_t value, int numBits)
    {
        for (int i = 0; i < numBits; ++i)
        {
            auto& byte = bytes[(std::size_t) ((place + i) / 8)];
            const auto bit = (std::uint8_t) (0x80u >> ((place + i) % 8));
            byte = (std::uint8_t) ((value >> (numBits - 1 - i) & 1) != 0 ? byte | bit : byte & ~bit);
        }

        return bytes;
    };

    SUBCASE ("AAC in one channel")
    {
        const m4a::Track track { .description = m4a::describeAac (rate44, 1), .packets = {} };
        const auto write = [] (const m4a::AacChannel& channel) { return m4a::writeAac ({ { .channels = { channel } } }, rate44); };
        const auto good = write (makeChannel());
        const auto isRefused = [&] (const m4a::Bytes& packet) { return isSilent (track, good, packet); };
        const auto numBands = phazite::aac::getBands (rate44, false).getNumBands();
        CHECK_FALSE (isRefused (good));

        // By where a bit is: the packet's window is in the 17th and the 18th, how many bands it has in the 20th to the 25th, and then
        // whether it is told from the packets before; the codings of the bands begin there, in stretches whose lengths have five.
        auto wide = makeChannel();
        wide.layout.numBands = numBands;
        wide.bands.resize ((std::size_t) numBands);
        CHECK (numBands == 49);
        CHECK_FALSE (isRefused (write (wide)));
        CHECK (isRefused (withBits (withBits (write (wide), 19, 63, 6), 44, 63 - 8 - 31, 5))); // more bands than there are
        CHECK (isRefused (withBits (good, 25, 1, 1)));

        auto unknown = makeChannel();
        unknown.bands.push_back ({ .coding = 12 });
        unknown.layout.numBands = 9;
        CHECK (isRefused (write (unknown)));

        for (const auto& [level, next] : { std::pair (250, 260), { 5, -5 } }) // levels that no number in a packet stands for
        {
            auto outside = makeChannel();
            outside.bands[0].level = level;

            for (std::size_t band = 1; band < outside.bands.size(); ++band)
                outside.bands[band].level = next;

            CHECK (isRefused (write (outside)));

            for (auto& band : outside.bands)
                band.level = level;

            CHECK_FALSE (isRefused (write (outside)));
        }

        auto pulses = makeChannel (numBands);
        pulses.pulseBand = numBands - 1;
        pulses.pulses = { { 31, 1 }, { 31, 1 } };
        CHECK_FALSE (isRefused (write (pulses)));
        pulses.pulses = { { 31, 1 }, { 31, 1 }, { 31, 1 }, { 31, 1 } }; // the last one past the highest line
        CHECK (isRefused (write (pulses)));

        auto filters = makeChannel();
        filters.shapers = { { .filters = { { .numBands = 48, .reflections = std::vector<int> (12, 1) } } } };
        CHECK_FALSE (isRefused (write (filters)));
        filters.shapers[0].filters[0].reflections.resize (13, 1);
        CHECK (isRefused (write (filters)));

        auto steered = makeChannel();
        steered.isSteered = true;
        CHECK (isRefused (write (steered)));

        // Short windows, which have no pulses.
        m4a::AacChannel inShort;
        inShort.layout = { .windows = 2, .numBands = 1, .groups = { 8 } };
        inShort.bands = { { .coding = 1, .level = 120, .numbers = std::vector<int> (32, 1) } };
        CHECK_FALSE (isRefused (write (inShort)));
        inShort.pulses = { { 1, 1 } };
        CHECK (isRefused (write (inShort)));

        // Parts of another layout, or that no program writes.
        CHECK (isRefused (m4a::writeAac ({ { .channels = { makeChannel(), makeChannel() } } }, rate44)));
        CHECK (isRefused (m4a::writeAac ({ { .channels = { makeChannel() } }, { .channels = { makeChannel() } } }, rate44)));

        for (const auto part : { 2u, 5u })
        {
            m4a::BitWriter before;
            before.write (part, 3);
            before.write (good);
            CHECK (isRefused (before.getBytes()));
        }
    }

    SUBCASE ("AAC in two channels: one alone, or a band as the left channel's in windows of another length")
    {
        const m4a::Track track { .description = m4a::describeAac (rate44, 2), .packets = {} };
        const auto good = m4a::writeAac ({ { .channels = { makeChannel(), makeChannel() } } }, rate44);
        CHECK_FALSE (isSilent (track, good, good));
        CHECK (isSilent (track, good, m4a::writeAac ({ { .channels = { makeChannel() } } }, rate44)));

        m4a::AacChannel inShort;
        inShort.layout = { .windows = 2, .numBands = 1, .groups = { 8 } };
        inShort.bands = { { .coding = 1, .level = 120, .numbers = std::vector<int> (32, 1) } };
        CHECK_FALSE (isSilent (track, good, m4a::writeAac ({ { .channels = { makeChannel(), inShort } } }, rate44)));
        inShort.bands = { { .coding = 15 } };
        CHECK (isSilent (track, good, m4a::writeAac ({ { .channels = { makeChannel(), inShort } } }, rate44)));
    }

    SUBCASE ("Apple Lossless: fewer channels than the file has, more, or more samples than a packet of it holds")
    {
        juce::Random random (37);
        const auto writeOne = [&random] (int numChannels, int numSamples)
        {
            const m4a::Lossless form { .numChannels = numChannels, .samplesPerPacket = numSamples };
            return m4a::writeLossless (
                std::vector<std::vector<int>> ((std::size_t) numChannels, std::vector<int> ((std::size_t) numSamples, 99)), form,
                random)[0];
        };
        const m4a::Track track { .description = m4a::describeLossless ({ .samplesPerPacket = 512 }),
                                 .packets = {},
                                 .samplesPerPacket = 512 };
        const auto good = writeOne (2, 512);
        CHECK_FALSE (isSilent (track, good, good));
        CHECK (isSilent (track, good, writeOne (1, 512)));
        CHECK (isSilent (track, good, writeOne (3, 512)));
        CHECK (isSilent (track, good, withBits (withBits (writeOne (2, 512), 19, 1, 1), 23, 513, 32)));

        m4a::BitWriter before;
        before.write (2, 3);
        before.write (good);
        CHECK (isSilent (track, good, before.getBytes()));
    }
}

TEST_CASE ("M4A: an Apple Lossless packet with fewer samples than the others is silent after them")
{
    juce::Random random (41);
    const m4a::Lossless form { .samplesPerPacket = 512 };
    const auto first = makeLossless (makeSamples (random, 2, 1024, 16), form, random);
    const auto shorter = makeLossless (makeSamples (random, 2, 200, 16), form, random);
    auto track = first;
    track.packets.insert (track.packets.begin() + 1, shorter.packets[0]);

    const auto whole = readFile (m4a::makeFile ({ first })), part = readFile (m4a::makeFile ({ shorter }));
    REQUIRE (part[0].size() == 200);
    const Samples silence (2, std::vector<int> (312));
    const auto read = readFile (m4a::makeFile ({ track }));
    CHECK ((read == join (join (join (takePart (whole, 0, 512), part), silence), takePart (whole, 512, 512))));

    const auto reader = openFile (m4a::makeFile ({ track }));
    REQUIRE (reader != nullptr);
    CHECK ((readPart (*reader, 600, 300) == takePart (read, 600, 300)));
}

TEST_CASE ("M4A: sounds joined into one file follow on each other without a gap, each whole")
{
    // By programs that leave each packet as it is: the last one of each has fewer samples than the others, which the times in
    // the file tell, whose sum is the sound's length.
    juce::Random random (43);

    SUBCASE ("Apple Lossless: as the sounds themselves one after another, to the last bit")
    {
        const m4a::Lossless form { .samplesPerPacket = 512 };
        std::vector<m4a::Track> parts;
        Samples all (2);

        std::vector<int> lengths { 1300, 1022, 1024, 700, 30, 2000 };
        lengths.resize (30, 600); // and more of them than the first few

        for (const auto length : lengths)
        {
            parts.push_back (makeLossless (makeSamples (random, 2, length, 16), form, random));
            all = join (all, readFile (m4a::makeFile ({ parts.back() })));
        }

        const auto length = (int) all[0].size();
        REQUIRE (length == 6076 + 24 * 600);
        const auto track = joinTracks (parts);

        for (const auto pieces : { m4a::Form::Pieces::none, m4a::Form::Pieces::fromPiece })
        {
            CAPTURE ((int) pieces);
            const auto read = [&] (std::vector<m4a::Edit> edits)
            {
                auto edited = track;
                edited.edits = std::move (edits);
                return readFile (m4a::makeFile ({ edited }, { .pieces = pieces }));
            };
            CHECK ((read ({}) == all));
            CHECK ((read ({ { length / 44100.0, 0 } }) == all)); // with a list of edits that takes all of it
            CHECK ((read ({ { 0.05, 1500 } }) == takePart (all, 1500, 2205)));
            CHECK ((read ({ { 0.02, 1250 }, { 0.0, 3050 } }) == join (takePart (all, 1250, 882), takePart (all, 3050, length - 3050))));
        }

        // Nor does the file need to tell of the last packet, or of one in the middle: a program that copies packets without knowing
        // how long the last one is says that it lasts no time.
        for (const auto packet : { track.lasting.size() - 1, std::size_t { 2 } })
        {
            CAPTURE (packet);
            REQUIRE (track.lasting[packet] < 512);
            auto untold = track;
            untold.lasting[packet] = 0;

            for (const auto pieces : { m4a::Form::Pieces::none, m4a::Form::Pieces::fromPiece })
                CHECK ((readFile (m4a::makeFile ({ untold }, { .pieces = pieces })) == all));
        }

        // Any place of it, by itself.
        const auto reader = openFile (m4a::makeFile ({ track }));
        REQUIRE (reader != nullptr);

        for (int i = 0; i < 200; ++i)
        {
            const auto start = random.nextInt (length - 1), count = 1 + random.nextInt (std::min (900, length - start));
            CAPTURE (start);
            CAPTURE (count);
            REQUIRE ((readPart (*reader, start, count) == takePart (all, start, count)));
        }

        // Where the last packet of one is damaged, whole or before it says how much it has, or doesn't begin with its sound,
        // nothing of it is known: it is silent for as long as the others last.
        auto cut = track.packets[2], overwritten = cut, without = cut; // of the first one, which has 276 samples in it
        cut.resize (6);
        std::fill (overwritten.begin(), overwritten.end(), (std::uint8_t) 0xff);
        std::fill (without.begin(), without.end(), (std::uint8_t) 0);
        without[0] = 0xe0; // the packet's end, where its sound would be; and then, if it were one, that it has no samples
        without[2] = 0x10;

        for (const auto* last : { &cut, &overwritten, &without })
        {
            CAPTURE ((int) (*last)[0]);
            auto damaged = track;
            damaged.packets[2] = *last;
            const auto read = readFile (m4a::makeFile ({ damaged }));
            REQUIRE ((int) read[0].size() == length + 512 - 276);
            CHECK ((takePart (read, 0, 1024) == takePart (all, 0, 1024)));
            CHECK ((takePart (read, 1024, 512) == Samples (2, std::vector<int> (512))));
            CHECK ((takePart (read, 1536, length - 1300) == takePart (all, 1300, length - 1300)));
        }
    }

    SUBCASE ("Times in thousandths of a second: none of the sound taken for a gap by how they round")
    {
        // A packet lasts 11.6 of them, and so each now 11, now 12, or the file says so of all.
        auto track = makeLossless (makeSamples (random, 2, 20 * 512, 16), { .samplesPerPacket = 512 }, random);
        const auto whole = readFile (m4a::makeFile ({ track }));
        track.timeScale = 1000;

        for (int i = 0; i < 20; ++i)
            track.lasting.push_back ((int) std::lround ((i + 1) * 512 / 44.1) - (int) std::lround (i * 512 / 44.1));

        CHECK ((readFile (m4a::makeFile ({ track })) == whole));
        track.edits = { { 0.1, 50 } }; // from 50 thousandths on: 2205 samples
        const auto read = readFile (m4a::makeFile ({ track }));
        const auto numSamples = (int) read[0].size();
        CHECK (std::abs (numSamples - 4410) <= 60); // as near as such times tell
        auto from = 2205 - 60;

        while (from < 2205 + 60 && read != takePart (whole, from, numSamples))
            ++from;

        CHECK (from < 2205 + 60);

        // A time at which a packet ends is the end of its sound, though it covers 485 samples; and one in which it has ended for
        // long is the next one's start.
        track.lasting.assign (20, 11);
        track.edits = { { 0.055, 0 } };
        CHECK ((readFile (m4a::makeFile ({ track })) == takePart (whole, 0, 5 * 512)));
        track.lasting[0] = 20;
        track.edits = { { 0.0, 15 } };
        CHECK ((readFile (m4a::makeFile ({ track })) == takePart (whole, 512, 19 * 512)));
    }

    SUBCASE ("Times that waver, as those of another clock do, leave nothing out of packets that have as much as the others")
    {
        auto track = makeLossless (makeSamples (random, 2, 20 * 512, 16), { .samplesPerPacket = 512 }, random);
        const auto whole = readFile (m4a::makeFile ({ track }));

        for (int i = 0; i < 20; ++i)
            track.lasting.push_back (i % 3 == 0 ? 472 : 532);

        CHECK ((readFile (m4a::makeFile ({ track })) == whole));
    }

    SUBCASE ("Times that waver, and a sound that ends among them: the gap is found behind however many of those")
    {
        const m4a::Lossless form { .samplesPerPacket = 512 };
        const auto before = makeLossless (makeSamples (random, 2, 60 * 512 + 100, 16), form, random),
                   after = makeLossless (makeSamples (random, 2, 60 * 512 + 30, 16), form, random);
        const auto both = join (readFile (m4a::makeFile ({ before })), readFile (m4a::makeFile ({ after })));
        auto track = joinTracks ({ before, after });
        REQUIRE (track.lasting.size() == 122);

        for (std::size_t packet = 0; packet < track.lasting.size(); ++packet)
            if (track.lasting[packet] == 512)
                track.lasting[packet] = packet % 3 == 0 ? 472 : 532;

        CHECK ((readFile (m4a::makeFile ({ track })) == both));
        track.lasting.back() = 532;
        CHECK ((readFile (m4a::makeFile ({ track })) == both));
    }

    SUBCASE ("Times that waver all along a long sound: a few of its packets are asked how much they have, and no more")
    {
        const m4a::Lossless form { .samplesPerPacket = 512 };
        const auto before = makeLossless (makeSamples (random, 2, 5 * 512 + 100, 16), form, random),
                   after = makeLossless (makeSamples (random, 2, 900 * 512, 16), form, random);
        const auto both = join (readFile (m4a::makeFile ({ before })), readFile (m4a::makeFile ({ after })));
        auto track = joinTracks ({ before, after });

        for (std::size_t packet = 0; packet < track.lasting.size(); ++packet)
            if (track.lasting[packet] == 512)
                track.lasting[packet] = packet % 3 == 0 ? 472 : 532;

        auto numLookedUp = 0;
        const std::unique_ptr<juce::AudioFormatReader> reader (
            phazite::M4aFormat().createReaderFor (new CountedPlaces (m4a::makeFile ({ track }), numLookedUp), true));
        REQUIRE (reader != nullptr);
        CHECK (numLookedUp < 100); // with those of the file's outline, where 300 packets last less than they have
        CHECK ((readAll (*reader) == both));
    }

    SUBCASE ("Times that mislead: each gap is found as long as some are, however many whole packets lie between them")
    {
        // Twenty sounds of a whole packet and one of 100 samples. By the times the file gives them, each of these comes right after
        // a whole one.
        const m4a::Lossless form { .samplesPerPacket = 512 };
        std::vector<m4a::Track> parts;
        Samples all (2);

        for (int i = 0; i < 20; ++i)
        {
            parts.push_back (makeLossless (makeSamples (random, 2, 512 + 100, 16), form, random));
            all = join (all, readFile (m4a::makeFile ({ parts.back() })));
        }

        auto track = joinTracks (parts);
        REQUIRE (track.lasting.size() == 40);

        for (std::size_t packet = 0; packet < track.lasting.size(); ++packet)
            track.lasting[packet] = 300 + (int) packet;

        REQUIRE (all[0].size() == 20 * 612);
        CHECK ((readFile (m4a::makeFile ({ track })) == all));
    }

    SUBCASE ("AAC: each packet as it sounds, and the sound to its end")
    {
        // What its coder put around each part is heard there, as in other programs: nothing in the file tells of it.
        auto track = makeStereo (11, 12);
        const auto whole = readFile (m4a::makeFile ({ track }));
        track.lasting.assign (12, 1024);
        track.lasting[4] = 314; // it ends after a tenth of a second
        track.lasting[7] = 10;
        const auto time = 10 * 1024 + 324;

        for (const auto pieces : { m4a::Form::Pieces::none, m4a::Form::Pieces::fromPiece })
        {
            CAPTURE ((int) pieces);
            const auto read = [&] (std::vector<m4a::Edit> edits)
            {
                auto edited = track;
                edited.edits = std::move (edits);
                return readFile (m4a::makeFile ({ edited }, { .pieces = pieces }));
            };
            CHECK ((read ({}) == whole));
            CHECK ((read ({ { time / 44100.0, 0 } }) == whole));

            // A place in time: in the sixth packet, which begins where the fifth one's time is over; and up to there, as far as
            // that time covers the fifth.
            CHECK ((read ({ { 0.0, 4410 + 70 } }) == takePart (whole, 5 * 1024 + 70, 7 * 1024 - 70)));
            CHECK ((read ({ { 0.1, 0 } }) == takePart (whole, 0, 4410)));
        }

        // And the last packet as long as it says.
        track.lasting.back() = 200;
        CHECK ((readFile (m4a::makeFile ({ track })) == takePart (whole, 0, 11 * 1024 + 200)));
    }
}

TEST_CASE ("M4A: each sample is the same to the last bit however it is reached, and silence lies around them")
{
    juce::Random random (17);
    const auto samples = makeSamples (random, 2, 9000, 16);
    const auto lossless = m4a::makeFile ({ makeLossless (samples, { .samplesPerPacket = 512 }, random) });
    auto inAac = makeStereo();
    inAac.edits = { { 0.1, 1024 }, { 0.05, 7000 } }; // from inside a packet, and on in another

    for (const auto& file : { m4a::makeFile ({ inAac }), lossless })
    {
        const auto whole = readFile (file);
        const auto length = (int) whole[0].size();
        const auto reader = openFile (file);
        REQUIRE (reader != nullptr);

        for (int i = 0; i < 300; ++i)
        {
            const auto start = random.nextInt (length + 2000) - 1000, count = 1 + random.nextInt (i % 3 == 0 ? 20 : 3000);
            CAPTURE (start);
            CAPTURE (count);
            const auto part = readPart (*reader, start, count);
            auto isSame = true;

            for (std::size_t channel = 0; channel < 2; ++channel)
                for (int at = 0; at < count; ++at)
                {
                    const auto place = start + at;
                    const auto expected = place >= 0 && place < length ? whole[channel][(std::size_t) place] : 0;
                    isSame = isSame && part[channel][(std::size_t) at] == expected;
                }

            REQUIRE (isSame);
        }

        // As far past its end as a place can be: where it is further than a whole number of 32 bits counts, nothing is read from
        // a place that one would make of it.
        for (const auto past :
             { 1LL << 31, (1LL << 31) + 5000, 3LL << 30, (1LL << 32) - 1, 1LL << 32, (1LL << 32) + length / 2, 1LL << 40 })
        {
            CAPTURE (past);
            CHECK ((readPart (*reader, length + past, 600) == Samples (2, std::vector<int> (600))));
        }
    }
}

TEST_CASE ("M4A: several threads read files at once, each the same")
{
    juce::Random random (19);
    const auto file = m4a::makeFile ({ makeStereo (2) });
    const auto lossless = m4a::makeFile ({ makeLossless (makeSamples (random, 2, 4000, 24), { .bitsPerSample = 24 }, random) });
    const auto expected = readFile (file), expectedLossless = readFile (lossless);
    std::vector<std::pair<Samples, Samples>> read (4);
    std::vector<std::thread> threads;

    for (auto& result : read)
        threads.emplace_back ([&file, &lossless, &result] { result = { readFile (file), readFile (lossless) }; });

    for (auto& thread : threads)
        thread.join();

    for (const auto& result : read)
    {
        CHECK ((result.first == expected));
        CHECK ((result.second == expectedLossless));
    }
}

TEST_CASE ("M4A: a file's sound is the same in each form that programs write it in")
{
    using Form = m4a::Form;
    using Pieces = Form::Pieces;
    using Sizes = Form::Sizes;
    juce::Random random (23);
    const auto samples = makeSamples (random, 2, 7000, 16);
    auto inAac = makeStereo (3);
    inAac.samplesInLast = 300;
    const m4a::Lossless form { .samplesPerPacket = 1024 };
    const auto packets = makeLossless (samples, form, random);

    const std::vector<std::pair<const char*, Form>> forms {
        { "the outline after the sound", { .isOutlineLast = true } },
        { "in pieces, places from each piece's start", { .pieces = Pieces::fromPiece } },
        { "in pieces, places from where the packets before end", { .pieces = Pieces::fromLast } },
        { "in pieces, places from the file's start", { .pieces = Pieces::fromFile, .packetsInPiece = 4 } },
        { "in pieces that say more of each packet", { .pieces = Pieces::fromPiece, .saysMore = true } },
        { "in pieces, one size for all packets", { .pieces = Pieces::fromPiece, .sizes = Sizes::once } },
        { "in pieces, one size for those of each", { .pieces = Pieces::fromFile, .sizes = Sizes::oncePerPiece, .saysMore = true } },
        { "a packet in each chunk", { .packetsInChunks = { 1 } } },
        { "all packets in one chunk", { .packetsInChunks = { 100 } } },
        { "sizes in 16 bits", { .sizes = Sizes::inShort } },
        { "one size for all packets", { .sizes = Sizes::once } },
        { "the sound's length in 64 bits", { .length = Form::Length::inLong } },
        { "the same, in pieces", { .pieces = Pieces::fromPiece, .length = Form::Length::inLong } },
        { "no length of the sound, as it goes on to the file's end", { .length = Form::Length::toEnd } },
        { "places in 64 bits", { .hasFarPlaces = true } },
        { "times in 64 bits", { .isOutlineLast = true, .version = 1 } },
    };

    for (const auto& track : { inAac, packets })
    {
        const auto plain = readFile (m4a::makeFile ({ track }));
        REQUIRE (plain[0].size() == (track.packets.size() - 1) * 1024 + (std::size_t) track.samplesInLast);
        auto even = track;
        m4a::makeEvenlyLong (even);

        for (const auto& [name, ofFile] : forms)
        {
            const juce::String what (name);
            CAPTURE (what);
            const auto isOnce = ofFile.sizes == Sizes::once || ofFile.sizes == Sizes::oncePerPiece;
            CHECK ((readFile (m4a::makeFile ({ isOnce ? even : track }, ofFile)) == plain));
        }

        // A second way that its packets may be coded in: which none are, or those from one on, which end the sound.
        for (const auto pieces : { Pieces::none, Pieces::fromPiece })
        {
            even.otherDescription = m4a::describe ("enca", {});
            even.otherFrom = 100;
            CHECK ((readFile (m4a::makeFile ({ even }, { .pieces = pieces })) == plain));
            even.otherFrom = 6;
            CHECK ((readFile (m4a::makeFile ({ even }, { .pieces = pieces, .packetsInChunks = { 2 } })) == takePart (plain, 0, 6 * 1024)));
        }
    }

    // By MPEG-2's number for AAC, and with more behind what its decoder begins with than one byte can count.
    auto setup = m4a::makeAacSetup (rate44, 2);
    const auto plain = readFile (m4a::makeFile ({ inAac }));
    inAac.description = m4a::describe ("mp4a", m4a::makeMpeg4Setup (setup, 0x67));
    CHECK ((readFile (m4a::makeFile ({ inAac })) == plain));
    setup.resize (256);

    for (const auto hasLongSizes : { false, true })
    {
        inAac.description = m4a::describe ("mp4a", m4a::makeMpeg4Setup (setup, 0x40, hasLongSizes));
        CHECK ((readFile (m4a::makeFile ({ inAac })) == plain));
    }

    // The outline last, without a size, which says that it goes on to the file's end.
    auto file = m4a::makeFile ({ inAac }, { .isOutlineLast = true });
    const std::string_view name ("moov");
    auto* const bytes = static_cast<std::uint8_t*> (file.getData());
    auto* const outline = std::find_end (bytes, bytes + file.getSize(), name.begin(), name.end());
    REQUIRE (outline != bytes + file.getSize());
    std::fill_n (outline - 4, 4, (std::uint8_t) 0);
    CHECK ((readFile (file) == plain));

    // As QuickTime's files describe a sound, in both of their later ways.
    for (const auto version : { 1, 2 })
    {
        CAPTURE (version);
        auto track = inAac;
        track.description = m4a::describeAac (rate44, 2, version);
        CHECK ((readFile (m4a::makeFile ({ track })) == plain));

        auto lossless = packets;
        lossless.description = m4a::describeLossless (form, version);
        CHECK ((readFile (m4a::makeFile ({ lossless })) == readFile (m4a::makeFile ({ packets }))));
    }
}

TEST_CASE ("M4A: what is heard begins and ends where the file says, without the silence that a coder puts around it")
{
    auto track = makeStereo (4);
    const auto whole = readFile (m4a::makeFile ({ track }));
    const auto length = (int) whole[0].size();
    REQUIRE (length == 10240);

    const auto withEdits = [&] (std::vector<m4a::Edit> edits, const juce::String& gapNote = {})
    {
        auto edited = track;
        edited.edits = std::move (edits);
        return readFile (m4a::makeFile ({ edited }, { .gapNote = gapNote }));
    };

    constexpr double tenth = 0.1; // of a second: 4410 samples
    const auto from = [&] (int start, int numSamples) { return takePart (whole, start, numSamples); };

    SUBCASE ("An edit")
    {
        CHECK ((withEdits ({ { tenth, 2112 } }) == from (2112, 4410)));
        CHECK ((withEdits ({ { (length - 2112) / 44100.0, 2112 } }) == from (2112, length - 2112)));
        CHECK ((withEdits ({ { (length - 2135) / 44100.0, 2135 } }) == from (2135, length - 2135))); // 20 samples less, as it rounds
        CHECK ((withEdits ({ { 0.0, 2112 } }) == from (2112, length - 2112)));                       // as long as there is sound
        CHECK ((withEdits ({ { 100.0, 2112 } }) == from (2112, length - 2112)));

        // In a file that doesn't tell how long a packet lasts: as long as it sounds.
        track.lasting.assign (track.packets.size(), 0);
        CHECK ((withEdits ({ { tenth, 2112 } }) == from (2112, 4410)));
    }

    SUBCASE ("Several")
    {
        CHECK ((withEdits ({ { tenth, 1024 }, { 0.05, 5434 } }) == from (1024, 4410 + 2205))); // the one goes on from the other
        CHECK ((withEdits ({ { tenth, 1024 }, { 0.05, 5464 } }) == from (1024, 4440 + 2205))); // nearly, as the first one's length rounds
        CHECK ((withEdits ({ { tenth, 1024 }, { 0.05, 5404 } }) == from (1024, 4380 + 2205)));
        CHECK ((withEdits ({ { tenth, 1024 }, { 0.05, 7000 } }) == join (from (1024, 4410), from (7000, 2205))));
        CHECK ((withEdits ({ { 0.2, -1 }, { tenth, 1024 } }) == from (1024, 4410))); // silence before it
        CHECK ((withEdits ({ { tenth, 5434 }, { tenth, 1024 } }) == whole));         // back again: not followed
        CHECK ((withEdits ({ { tenth, 20000 } }) == whole));                         // past the sound
        CHECK ((withEdits ({ { tenth, 1024 }, { tenth, 20000 }, { 0.05, 7000 } }) == join (from (1024, 4410), from (7000, 2205))));

        // One no longer than the times round, a 600th of a second, and the next from where it began; or from inside a longer one.
        CHECK ((withEdits ({ { 1.0 / 600.0, 5000 }, { tenth, 5000 } }) == from (5000, 4410)));
        CHECK ((withEdits ({ { 1.0 / 600.0, 5000 }, { 1.0 / 600.0, 5000 }, { 1.0 / 600.0, 5000 } }) == from (5000, 74)));
        CHECK ((withEdits ({ { tenth, 1024 }, { 1.0 / 600.0, 5434 - 74 } }) == from (1024, 4410)));
    }

    SUBCASE ("One from a little before another that is no longer than the times round: none of that one is taken back")
    {
        // At 32 kHz a 600th of a second is 53.3 samples, and the next edit counts as going on from it from 54 before its end.
        juce::Random random (59);
        auto slower = makeLossless (makeSamples (random, 2, 9000, 16), { .samplesPerPacket = 512, .sampleRate = 32000 }, random);
        const auto all = readFile (m4a::makeFile ({ slower }));
        const auto read = [&slower] (std::vector<m4a::Edit> edits)
        {
            slower.edits = std::move (edits);
            return readFile (m4a::makeFile ({ slower }));
        };
        CHECK ((read ({ { 1.0 / 600.0, 5000 } }) == takePart (all, 5000, 53)));
        CHECK ((read ({ { 1.0 / 600.0, 5000 }, { 1.0 / 600.0, 4999 } }) == takePart (all, 5000, 53)));
        CHECK ((read ({ { 1.0 / 600.0, 5000 }, { tenth, 4999 } }) == takePart (all, 5000, 3199)));
        CHECK ((read ({ { 1.0 / 600.0, 5000 }, { 1.0 / 600.0, 4999 }, { 1.0 / 600.0, 4998 } }) == all)); // back again: not followed
    }

    SUBCASE ("More of them than any program makes, each of which costs a packet: not followed")
    {
        juce::Random random (61);
        auto longer = makeLossless (makeSamples (random, 1, 310 * 512, 16), { .numChannels = 1, .samplesPerPacket = 512 }, random);

        for (int i = 0; i < 1000; ++i)
            longer.edits.push_back ({ 1.0 / 600.0, i * 150 });

        CHECK (openFile (m4a::makeFile ({ longer }))->lengthInSamples == 1000 * 74);
        longer.edits.push_back ({ 1.0 / 600.0, 1000 * 150 });
        CHECK (openFile (m4a::makeFile ({ longer }))->lengthInSamples == 310 * 512);
    }

    SUBCASE ("Apple's programs' own note of it, where its numbers are those of the sound")
    {
        const juce::String note (" 00000000 00000840 000001C0 0000000000001E00 00000000 00000000 00000000 00000000"); // not user text
        CHECK ((withEdits ({}, note) == from (0x840, 0x1e00)));

        // Beside a list of edits that says the same less exactly, or takes all there is; but not beside one that takes less, as a
        // program that trims a sound writes, which may leave the note as it was.
        CHECK ((withEdits ({ { 0x1e00 / 44100.0, 0x840 } }, note) == from (0x840, 0x1e00)));
        CHECK ((withEdits ({ { length / 44100.0, 0 } }, note) == from (0x840, 0x1e00)));
        CHECK ((withEdits ({ { tenth, 1024 } }, note) == from (1024, 4410)));
        CHECK ((withEdits ({ { tenth, 4000 } }, note) == from (4000, 4410)));
        CHECK ((withEdits ({ { 0.0, 3000 } }, note) == from (3000, length - 3000)));
        CHECK ((withEdits ({ { tenth, 0x840 }, { tenth, 8000 } }, note) == join (from (0x840, 4410), from (8000, length - 8000))));
        CHECK ((withEdits ({ { tenth, 1024 } }, note.replace ("1E00", "1D00")) == from (1024, 4410)));
        CHECK ((withEdits ({ { tenth, 1024 } }, " 00000000 00000840") == from (1024, 4410)));
        CHECK ((withEdits ({ { tenth, 1024 } }, " 0 FFFFFFFFFFFFF000 1 3000") == from (1024, 4410)));

        // Damaged, with a letter that no number has, here one of two bytes.
        const auto other = "0000" + juce::String::charToString (0xe9) + "840";
        CHECK ((withEdits ({ { tenth, 1024 } }, note.replace ("00000840", other)) == from (1024, 4410)));
    }

    SUBCASE ("A last packet that isn't full")
    {
        track.samplesInLast = 100;
        CHECK ((withEdits ({}) == from (0, 9 * 1024 + 100)));
        CHECK ((withEdits ({ { 100.0, 2112 } }) == from (2112, 9 * 1024 + 100 - 2112)));
    }
}

TEST_CASE ("M4A: what is heard lies within the packets there are, however many of them and however long they say that they last")
{
    // Packets of four bytes that last as long as a number of 32 bits can say, all of them in one box after another by hand, as no
    // coder writes such a file; then some that last three parts of a second and as many that last five, or none; and an edit.
    constexpr std::uint64_t longest = 0xffffffff, soun = 0x736f756e;
    constexpr int perPacket = 1024;

    const auto find =
        [] (std::uint64_t numLong, std::uint64_t numShort, std::uint64_t timeScale, double rate, std::uint64_t from, std::uint64_t length)
    {
        const auto numPackets = numLong + 2 * numShort;
        const auto times = joinBytes ({ toBytes ({ 0, numShort > 0 ? 3u : 1u, numLong, longest }),
                                        numShort > 0 ? toBytes ({ numShort, 3, numShort, 5 }) : m4a::Bytes() });
        const auto tables =
            joinBytes ({ m4a::makeBox ("stsd", joinBytes ({ toBytes ({ 0, 1 }), m4a::describeAac (rate44, 1) })),
                         m4a::makeBox ("stts", times), m4a::makeBox ("stsc", toBytes ({ 0, 1, 1, numPackets, 1 })),
                         m4a::makeBox ("stsz", toBytes ({ 0, 4, numPackets })), m4a::makeBox ("stco", toBytes ({ 0, 1, 0 })) });
        const auto edit = joinBytes ({ toBytes ({ 1u << 24, 1 }), toBytes ({ length, from }, 64), toBytes ({ 0x10000 }) });
        const auto track = joinBytes ({ m4a::makeBox ("tkhd", toBytes ({ 7, 0, 0, 1 })), m4a::makeBox ("edts", m4a::makeBox ("elst", edit)),
                                        m4a::makeBox ("mdia", joinBytes ({ m4a::makeBox ("mdhd", toBytes ({ 0, 0, 0, timeScale })),
                                                                           m4a::makeBox ("hdlr", toBytes ({ 0, 0, soun })),
                                                                           m4a::makeBox ("minf", m4a::makeBox ("stbl", tables)) })) });
        const auto file = joinBytes (
            { m4a::makeBox ("moov", joinBytes ({ m4a::makeBox ("mvhd", toBytes ({ 0, 0, 0, timeScale })), m4a::makeBox ("trak", track) })),
              m4a::makeBox ("mdat", m4a::Bytes ((std::size_t) (4 * numPackets))) });
        juce::MemoryInputStream stream (file.data(), file.size(), false);
        phazite::Mp4File mp4 (stream);
        REQUIRE (mp4.getTracks().size() == 1);
        auto sound = mp4.findSound (mp4.getTracks()[0], rate, perPacket);
        REQUIRE (sound.packets.size() == (std::size_t) numPackets);
        REQUIRE_FALSE (sound.heard.empty());

        for (const auto& span : sound.heard)
        {
            CHECK (span.start >= 0);
            CHECK (span.length > 0);
            CHECK (span.start + span.length <= (juce::int64) numPackets * perPacket);
        }

        return sound.heard;
    };

    // Past 2^53 of them, a sum of such times as a fraction (a double) is no longer exact: each that is added to it rounds, and a place
    // behind the end would be before it, or one in a packet far behind the last.
    constexpr std::uint64_t many = (1u << 21) + 1;
    const auto all = find (many, 1000, 44100, 44100.0, many * longest + 8500, 300);
    CHECK (all.size() == 1);
    CHECK (all[0].start == 0);

    struct Place
    {
        std::uint64_t from, length, firstPacket, lastPacket; // behind the long ones
    };

    for (const auto& place : { Place { 900, 600, 300, 500 }, Place { 3500, 1000, 1100, 1300 } })
    {
        CAPTURE (place.from);
        const auto within = find (many, 1000, 44100, 44100.0, many * longest + place.from, place.length);
        REQUIRE (within.size() == 1);
        const auto start = within[0].start, end = start + within[0].length;
        CHECK (std::abs (start - (juce::int64) (many + place.firstPacket) * perPacket) <= perPacket);
        CHECK (std::abs (end - (juce::int64) (many + place.lastPacket) * perPacket) <= perPacket);
    }

    const auto alike = find (many + 2000, 0, 44100, 44100.0, (many + 2000) * longest + 100, 1000);
    CHECK (alike.size() == 1);
    CHECK (alike[0].start == 0);

    // And at the highest rate that a file can say, in whole seconds, a packet lasts for more samples than a number of 64 bits counts.
    const auto late = find (3, 0, 1, (double) longest, 2 * longest - 1, longest);
    REQUIRE (late.size() == 1);
    CHECK (late[0].start == 2 * perPacket);
}

TEST_CASE ("M4A: of several tracks the first that Phazite can read plays, those that the file has switched off last")
{
    auto first = makeStereo (5), second = makeStereo (6, 4);
    const auto ofFirst = readFile (m4a::makeFile ({ first })), ofSecond = readFile (m4a::makeFile ({ second }));
    auto pictures = second, spatial = second;
    pictures.kind = "vide";
    spatial.description = m4a::describe ("apac", m4a::makeBox ("dapa", m4a::Bytes (20)));

    CHECK ((readFile (m4a::makeFile ({ first, second })) == ofFirst));
    CHECK ((readFile (m4a::makeFile ({ second, first })) == ofSecond));
    CHECK ((readFile (m4a::makeFile ({ pictures, first })) == ofFirst));
    CHECK ((readFile (m4a::makeFile ({ first, second }, { .pieces = m4a::Form::Pieces::fromPiece })) == ofFirst));
    CHECK ((readFile (m4a::makeFile ({ second, first }, { .pieces = m4a::Form::Pieces::fromFile })) == ofSecond));

    // In pieces the packets of each may begin where those of the one before end, whose sizes may be said once.
    for (const auto sizes : { m4a::Form::Sizes::ofEach, m4a::Form::Sizes::once })
        for (const auto pieces : { m4a::Form::Pieces::fromPiece, m4a::Form::Pieces::fromLast })
        {
            auto even = first, before = spatial;
            m4a::makeEvenlyLong (even);
            m4a::makeEvenlyLong (before);
            CHECK ((readFile (m4a::makeFile ({ before, even }, { .pieces = pieces, .sizes = sizes })) == ofFirst));
        }

    // Of those whose packets turn out to be none of the coding they say, as many are tried as a file may have, no more: each
    // takes the time that reading all the places of its packets takes.
    auto garbage = second;

    for (auto& packet : garbage.packets)
        std::fill (packet.begin(), packet.end(), (std::uint8_t) 0xff);

    for (const auto pieces : { m4a::Form::Pieces::none, m4a::Form::Pieces::fromPiece })
    {
        CAPTURE ((int) pieces);
        std::vector<m4a::Track> tracks (3, garbage);
        tracks.push_back (first);
        CHECK ((readFile (m4a::makeFile (tracks, { .pieces = pieces })) == ofFirst));
        tracks.insert (tracks.begin(), garbage);
        CHECK (openFile (m4a::makeFile (tracks, { .pieces = pieces })) == nullptr);
    }

    // So many as no file has aren't all tried.
    std::vector<m4a::Track> many (63, pictures);
    many.insert (many.end(), 63, spatial);
    many.push_back (first);
    CHECK ((readFile (m4a::makeFile (many)) == ofFirst));
    many.insert (many.begin(), spatial);
    CHECK (openFile (m4a::makeFile (many)) == nullptr);

    first.isOn = false;
    CHECK ((readFile (m4a::makeFile ({ first, second })) == ofSecond));
    CHECK ((readFile (m4a::makeFile ({ spatial, first })) == ofFirst)); // as an iPhone's spatial recording has a plain copy
}

TEST_CASE ("M4A: a file that Phazite can't read says why")
{
    const auto track = makeStereo (7, 4);
    const auto withDescription = [&track] (const m4a::Bytes& description)
    {
        auto other = track;
        other.description = description;
        return m4a::makeFile ({ other });
    };
    const auto withSetup = [&] (const m4a::Bytes& setup, int coding = 0x40)
    { return withDescription (m4a::describe ("mp4a", m4a::makeMpeg4Setup (setup, coding))); };

    const auto isIn = [] (const juce::String& coding)
    { return "The sound in Memo.m4a is " + coding + ", which Phazite can't read. It reads M4A files in AAC-LC and Apple Lossless."; };

    CHECK (explain (m4a::makeFile ({ track })).isEmpty());

    SUBCASE ("Other forms of AAC")
    {
        CHECK (explain (withSetup (m4a::makeAacSetup (7, 2, 5))) == isIn ("HE-AAC"));
        CHECK (explain (withSetup (m4a::makeAacSetup (7, 1, 29))) == isIn ("HE-AAC"));
        CHECK (explain (withSetup (m4a::makeAacSetup (4, 2, 1))) == isIn ("AAC Main"));
        CHECK (explain (withSetup (m4a::makeAacSetup (4, 2, 4))) == isIn ("another form of AAC"));

        m4a::BitWriter unified, shorter, marked;
        unified.write (31, 5);
        unified.write (42 - 32, 6);
        unified.write (4, 4);
        unified.write (2, 4);
        CHECK (explain (withSetup (unified.getBytes())) == isIn ("xHE-AAC"));

        shorter.write (2, 5);
        shorter.write (4, 4);
        shorter.write (2, 4);
        shorter.write (4, 3); // packets of 960 samples
        CHECK (explain (withSetup (shorter.getBytes())) == isIn ("another form of AAC"));

        // HE-AAC of which an older program plays the lower half says so after that, or only in its packets.
        marked.write (m4a::makeAacSetup (7, 2));
        marked.write (0x2b7, 11);
        marked.write (5, 5);
        marked.writeFlag (true);
        marked.write (4, 4);
        CHECK (explain (withSetup (marked.getBytes())) == isIn ("HE-AAC"));

        auto inside = track;

        for (auto& packet : inside.packets)
        {
            m4a::BitWriter bits;
            bits.write (6, 3);
            bits.write (4, 4);
            bits.write (13, 4);
            bits.write (0, 28);
            bits.write (packet);
            packet = bits.getBytes();
        }

        CHECK (explain (m4a::makeFile ({ inside })) == isIn ("HE-AAC"));

        auto once = track; // one packet is enough, whatever those after it say
        once.packets[0] = inside.packets[0];
        CHECK (explain (m4a::makeFile ({ once })) == isIn ("HE-AAC"));

        // But not one that only damaged packets say it of, which needn't be what they say.
        auto damaged = inside;

        for (std::size_t packet = 0; packet < damaged.packets.size(); ++packet)
            damaged.packets[packet] =
                packet < 2 ? m4a::Bytes (damaged.packets[packet].begin(), damaged.packets[packet].begin() + 12) : track.packets[packet];

        CHECK (explain (m4a::makeFile ({ damaged })).isEmpty());
    }

    SUBCASE ("Other codings, and copy protection")
    {
        CHECK (explain (withDescription (m4a::describe ("apac", {}))) == isIn ("Apple's spatial sound (APAC)"));
        CHECK (explain (withDescription (m4a::describe ("ac-3", {}))) == isIn ("ac-3"));
        CHECK (explain (withDescription (m4a::describe ("\x01pu ", {}))) == isIn ("?pu?"));
        CHECK (explain (withSetup (m4a::makeAacSetup (4, 2), 0x6b)) == isIn ("mp4a.6b")); // MP3

        const juce::String isProtected ("Memo.m4a is protected against copying, so only the program it was bought for can play it.");
        CHECK (explain (withDescription (m4a::describe ("drms", {}))) == isProtected);
        CHECK (explain (withDescription (m4a::describe ("enca", m4a::makeMpeg4Setup (m4a::makeAacSetup (4, 2))))) == isProtected);

        // Of several tracks the first.
        auto other = track, locked = track;
        other.description = m4a::describe ("ac-3", {});
        locked.description = m4a::describe ("drms", {});
        CHECK (explain (m4a::makeFile ({ locked, other })) == isProtected);
        CHECK (explain (m4a::makeFile ({ other, locked })) == isIn ("ac-3"));
    }

    SUBCASE ("More channels than 5.1, or in an order of their own")
    {
        const juce::String channels ("Memo.m4a has more channels than Phazite can read from an M4A file.");
        CHECK (explain (withSetup (m4a::makeAacSetup (4, 7))) == channels);
        CHECK (explain (withSetup (m4a::makeAacSetup (4, 0)))
               == juce::String ("Phazite can't read how the channels in Memo.m4a are laid out."));
        CHECK (explain (withDescription (m4a::describeLossless ({ .numChannels = 7 }))) == channels);
        CHECK (explain (withDescription (m4a::describeLossless ({ .numChannels = 8 }))) == channels);
    }

    SUBCASE ("No sound in it")
    {
        const juce::String empty ("There is no sound in Memo.m4a.");
        auto none = track, pictures = track;
        none.packets.clear();
        pictures.kind = "vide";
        CHECK (explain (m4a::makeFile ({ none })) == empty);
        CHECK (explain (m4a::makeFile ({ pictures })) == empty);
        CHECK (explain (m4a::makeFile ({})) == empty);
    }

    SUBCASE ("No M4A file, or one that is damaged")
    {
        const juce::String damaged ("Phazite can't read Memo.m4a: it is damaged, or not an M4A file.");
        const juce::String text ("Only some words, in a file with another's name.");
        CHECK (explain ({ text.toRawUTF8(), text.getNumBytesAsUTF8() }) == damaged);
        CHECK (explain ({}) == damaged);
        const auto nothing = m4a::makeBox ("moov", {});
        CHECK (explain ({ nothing.data(), nothing.size() }) == damaged);
        CHECK (explain (withSetup ({})) == damaged);
        CHECK (explain (withDescription (m4a::describe ("alac", {}))) == damaged);
        CHECK (explain (withDescription (m4a::describeLossless ({ .bitsPerSample = 17 }))) == damaged);

        // In Apple Lossless a packet of fewer samples than the file says tells how many it has, and the file may say only so many.
        juce::Random random (5);
        const auto samples = makeSamples (random, 1, 100, 16);
        CHECK (explain (m4a::makeFile ({ makeLossless (samples, { .numChannels = 1, .samplesPerPacket = 16384 }, random) })).isEmpty());
        CHECK (explain (m4a::makeFile ({ makeLossless (samples, { .numChannels = 1, .samplesPerPacket = 16385 }, random) })) == damaged);

        auto garbage = track, hollow = track;

        for (auto& packet : garbage.packets)
            std::fill (packet.begin(), packet.end(), (std::uint8_t) 0xff);

        for (auto& packet : hollow.packets)
            packet.clear();

        CHECK (explain (m4a::makeFile ({ garbage })) == damaged);
        CHECK (explain (m4a::makeFile ({ hollow })) == damaged);
    }
}

TEST_CASE ("M4A: a file cut short plays what it still has, and a damaged packet harms only itself and what sounds over it")
{
    juce::Random random (29);
    const auto lossless = makeLossless (makeSamples (random, 2, 6000, 16), { .samplesPerPacket = 512 }, random);

    for (const auto& track : { makeStereo (8), lossless })
    {
        const auto perPacket = (int) track.samplesPerPacket;
        const auto file = m4a::makeFile ({ track });
        const auto whole = readFile (file);
        std::size_t ofSound = 0;

        for (const auto& packet : track.packets)
            ofSound += packet.size();

        // Each cut in the sound: as many packets as are whole before it.
        for (std::size_t packet = 0, place = file.getSize() - ofSound; packet < track.packets.size();
             place += track.packets[packet++].size())
        {
            CAPTURE (packet);
            const auto reader = openFile ({ file.getData(), place + track.packets[packet].size() / 2 });
            REQUIRE ((reader != nullptr) == (packet > 0));

            if (reader != nullptr)
            {
                REQUIRE (reader->lengthInSamples == (juce::int64) packet * perPacket);
                CHECK ((readAll (*reader) == takePart (whole, 0, (int) packet * perPacket)));
            }
        }

        // Any cut in what is before the sound: none that is read wrongly.
        for (std::size_t size = 0; size < file.getSize() - ofSound; size += 13)
            CHECK (openFile ({ file.getData(), size }) == nullptr);

        // The longest of those in the middle, so that there is something to hear of it.
        auto damaged = track;
        const auto isShorter = [] (const m4a::Bytes& a, const m4a::Bytes& b) { return a.size() < b.size(); };
        const auto packet = std::max_element (damaged.packets.begin() + 3, damaged.packets.begin() + 7, isShorter);
        const auto bad = (int) std::distance (damaged.packets.begin(), packet);
        std::fill (packet->begin(), packet->end(), (std::uint8_t) 0xff);
        const auto read = readFile (m4a::makeFile ({ damaged }));
        REQUIRE (read[0].size() == whole[0].size());
        const auto after = (bad + 2) * perPacket, left = (int) whole[0].size() - after;
        CHECK ((takePart (read, 0, bad * perPacket) == takePart (whole, 0, bad * perPacket)));
        CHECK_FALSE ((takePart (read, bad * perPacket, perPacket) == takePart (whole, bad * perPacket, perPacket)));
        CHECK ((takePart (read, after, left) == takePart (whole, after, left)));
    }

    // Damaged where it begins, for longer than the first packets that tell whether Phazite can read it: silent there alone.
    for (const auto& track :
         { makeStereo (13, 20), makeLossless (makeSamples (random, 2, 20 * 512, 16), { .samplesPerPacket = 512 }, random) })
    {
        const auto perPacket = track.samplesPerPacket, after = 15 * perPacket, left = 5 * perPacket;
        const auto whole = readFile (m4a::makeFile ({ track }));
        auto damaged = track;

        for (std::size_t packet = 0; packet < 14; ++packet)
            std::fill (damaged.packets[packet].begin(), damaged.packets[packet].end(), (std::uint8_t) 0xff);

        const auto reader = openFile (m4a::makeFile ({ damaged }));
        REQUIRE (reader != nullptr);
        REQUIRE (reader->lengthInSamples == (juce::int64) whole[0].size());
        CHECK ((readPart (*reader, after, left) == takePart (whole, after, left)));
        CHECK ((readPart (*reader, 0, 13 * perPacket) == Samples (2, std::vector<int> ((std::size_t) (13 * perPacket)))));
    }

    // A piece that says it has four billion packets of no bytes: no more of them than the file has bytes for.
    auto file = m4a::makeFile ({ makeStereo (8) }, { .pieces = m4a::Form::Pieces::fromFile });
    auto* const bytes = static_cast<std::uint8_t*> (file.getData());
    const std::string_view name ("trun");
    auto* const run = std::find_end (bytes, bytes + file.getSize(), name.begin(), name.end());
    REQUIRE (run + 12 < bytes + file.getSize());
    std::fill_n (run + 4, 4, (std::uint8_t) 0);    // that no packet has a size of its own
    std::fill_n (run + 8, 4, (std::uint8_t) 0xff); // how many there are
    const auto reader = openFile (file);
    REQUIRE (reader != nullptr);
    CHECK (reader->lengthInSamples > 10 * 1024);
    CHECK (reader->lengthInSamples <= (juce::int64) file.getSize() / 4 * 1024);

    // And many packets of a byte each, which hold no sound, of which Apple Lossless says that each has thousands of samples.
    auto hollow = makeLossless (makeSamples (random, 1, 4 * 16384, 16), { .numChannels = 1, .samplesPerPacket = 16384 }, random);
    hollow.packets.resize (hollow.packets.size() + 50000, m4a::Bytes { 0xff });
    const auto inHollow = m4a::makeFile ({ hollow }, { .sizes = m4a::Form::Sizes::inShort });
    const auto hollowReader = openFile (inHollow);
    REQUIRE (hollowReader != nullptr);
    CHECK (hollowReader->lengthInSamples >= 4 * 16384);
    CHECK (hollowReader->lengthInSamples <= (juce::int64) inHollow.getSize() / 8 * 16384);

    // But all of the smallest that are sound: silence of one channel, four bytes each.
    m4a::BitWriter silence;
    silence.write (0, 3 + 4);             // a channel
    silence.write (100, 8);               // how loud its bands are, of which it has none
    silence.write (0, 1 + 2 + 1 + 6 + 1); // in one long window
    silence.write (0, 3);                 // and nothing else
    silence.write (7, 3);                 // the packet's end
    REQUIRE (silence.getBytes().size() == 4);
    const m4a::Track quiet { .description = m4a::describeAac (rate44, 1), .packets = std::vector<m4a::Bytes> (3000, silence.getBytes()) };
    CHECK ((readFile (m4a::makeFile ({ quiet }, { .sizes = m4a::Form::Sizes::once })) == Samples (1, std::vector<int> (3000 * 1024))));
}

TEST_CASE ("A sound file that says it is longer than all of its bytes could be isn't read, whatever its kind")
{
    // As the waveforms take memory by what a file says: a day in stereo at 48 kHz is believed of any, and more of one that has a
    // byte for 256 samples of it, each channel's counted.
    constexpr juce::int64 aDay = 1LL << 32;

    struct Case
    {
        Said said;
        bool isBelieved;
    };

    const Case cases[] {
        { { aDay, 2, 44 }, true },
        { { aDay + 1, 2, 44 }, false },
        { { 2 * aDay, 1, 44 }, true },
        { { 2 * aDay + 1, 1, 44 }, false },
        { { aDay / 4, 8, 44 }, true },
        { { aDay / 4 + 1, 8, 44 }, false },
        { { aDay, 8, 44 }, false },
        { { aDay, 8, aDay / 32 }, true },
        { { aDay, 8, aDay / 32 - 1 }, false },
        { { 2 * aDay, 2, aDay / 64 }, true },
        { { 2 * aDay, 2, aDay / 64 - 1 }, false },
        { { 1LL << 62, 2, 1LL << 40 }, false },
        { { 1LL << 62, 2, -1 }, true }, // of a stream that can't say how long it is
    };

    for (const auto& [said, isBelieved] : cases)
    {
        CAPTURE (said.numSamples);
        CAPTURE (said.numChannels);
        CAPTURE (said.numBytes);
        SaidFormat format (said);
        CHECK ((phazite::makeAudioReader (format, std::make_unique<SaidFormat::Stream> (said.numBytes)) != nullptr) == isBelieved);
    }

    // And what a file says that is believed or not, as the user hears of it: a WAV file's header, and hardly more.
    const phazite::test::TemporaryFolder temp;
    const auto write = [&temp] (const juce::String& name, juce::int64 lengthSaid, int numSamples)
    { return writeLongWav (temp.folder.getChildFile (name), lengthSaid, numSamples); };

    const auto tooLong = write ("Too long.wav", 1LL << 36, 400);
    CHECK (phazite::makeAudioReader (tooLong) == nullptr);
    CHECK (phazite::findWhyNoSound (tooLong, "Too long.wav")
           == juce::String ("Phazite can't read Too long.wav: it is damaged, or in a form that Phazite doesn't know."));

    // One whose header is right, and one that says a day, which is believed: it may have been cut short.
    for (const auto length : { juce::int64 { 400 }, 1LL << 32 })
    {
        CAPTURE (length);
        const auto file = write ("Believed.wav", length, 400);
        const auto reader = phazite::makeAudioReader (file);
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == length);
        CHECK (phazite::findWhyNoSound (file, "Believed.wav").isEmpty());
    }

    // And a large one that JUCE finds nothing in isn't called empty: a program that hands a WAV file on as it writes it can't say
    // how long it is, and says the most that its header can.
    juce::MemoryBlock piped;
    REQUIRE (phazite::test::writeSound (temp.folder.getChildFile ("Piped.wav"), 2.0).loadFileAsData (piped));
    const std::string_view name ("data");
    auto* const bytes = static_cast<std::uint8_t*> (piped.getData());
    auto* const data = std::search (bytes, bytes + piped.getSize(), name.begin(), name.end());
    REQUIRE (data + 8 < bytes + piped.getSize());
    std::fill_n (data + 4, 4, (std::uint8_t) 0xff);
    REQUIRE (temp.folder.getChildFile ("Piped.wav").replaceWithData (piped.getData(), piped.getSize()));
    CHECK (phazite::findWhyNoSound (temp.folder.getChildFile ("Piped.wav"), "Piped.wav")
           == juce::String ("Phazite can't read Piped.wav: it is damaged, or in a form that Phazite doesn't know."));
}

TEST_CASE ("The hits after a pause in an M4A file are found as in a WAV file")
{
    // The search leaves out the silence that no sound follows: not the pause, though the reader has read the file to its end by then.
    const phazite::test::TemporaryFolder temp;
    const auto wav = phazite::test::writeHits (temp.folder.getChildFile ("Hits.wav"), 3.5, { 0.2, 2.9, 3.2 });
    const auto reader = phazite::makeAudioReader (wav);
    REQUIRE (reader != nullptr);
    auto samples = readAll (*reader);

    for (auto& sample : samples[0])
        sample >>= 16;

    const auto memo = temp.folder.getChildFile ("Hits.m4a");
    const auto inWav = phazite::Transients::analyse (wav);
    REQUIRE (inWav.has_value());
    REQUIRE (inWav->size() == 3);

    for (const auto isOutlineLast : { false, true })
    {
        CAPTURE (isOutlineLast);
        juce::Random random (47);
        const auto file = m4a::makeFile ({ makeLossless (samples, { .numChannels = 1 }, random) }, { .isOutlineLast = isOutlineLast });
        REQUIRE (file.getSize() < 65536); // which a buffer may hold whole
        REQUIRE (memo.replaceWithData (file.getData(), file.getSize()));
        const auto hits = phazite::Transients::analyse (memo);
        REQUIRE (hits.has_value());
        CHECK ((*hits == *inWav));
    }
}

TEST_CASE ("The hits of a sound that begins with more than a second of silence are found in each kind of file")
{
    // Of silence, a second is kept, and the rest only as a sound follows it: as long as it was there, at any rate.
    const phazite::test::TemporaryFolder temp;
    const std::vector<double> times { 1.5, 3.5, 4.5 };
    const auto wav = phazite::test::writeHits (temp.folder.getChildFile ("Late.wav"), 5.0, times);
    const auto reader = phazite::makeAudioReader (wav);
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> sound (1, (int) reader->lengthInSamples);
    REQUIRE (reader->read (&sound, 0, sound.getNumSamples(), 0, true, true));
    std::vector<juce::File> files { wav };

    juce::AiffAudioFormat aiff;
    juce::FlacAudioFormat flac;
    juce::OggVorbisAudioFormat vorbis;

    // Ogg Vorbis at half the rate, as the encoder JUCE brings reads one past a table of its own at this one, which the sanitizer of
    // undefined behaviour stops at. JUCE workaround T10 (docs/juce-workarounds.md).
    juce::AudioBuffer<float> slow (1, sound.getNumSamples() / 2);

    for (int i = 0; i < slow.getNumSamples(); ++i)
        slow.setSample (0, i, sound.getSample (0, 2 * i));

    for (auto* format : std::initializer_list<juce::AudioFormat*> { &aiff, &flac, &vorbis })
    {
        const auto isVorbis = format == &vorbis;
        const auto& audio = isVorbis ? slow : sound;
        files.push_back (temp.folder.getChildFile ("Late" + format->getFileExtensions()[0]));
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (files.back());
        const auto writer = format->createWriterFor (
            stream,
            juce::AudioFormatWriterOptions {}.withSampleRate (isVorbis ? 22050.0 : 44100.0).withNumChannels (1).withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    }

    const auto writeWav = [&temp] (const juce::String& name, const juce::AudioBuffer<float>& audio, double sampleRate)
    {
        const auto file = temp.folder.getChildFile (name);
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        const auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}
                        .withSampleRate (sampleRate)
                        .withNumChannels (1)
                        .withBitsPerSample (32)
                        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        return file;
    };
    juce::AudioBuffer<float> fast (1, 4 * sound.getNumSamples()); // at a higher rate than the search keeps

    for (int i = 0; i < fast.getNumSamples(); ++i)
        fast.setSample (0, i, sound.getSample (0, i / 4));

    files.push_back (writeWav ("Late at 176 kHz.wav", fast, 4.0 * 44100.0));

    for (const auto& file : files)
    {
        const auto name = file.getFileName();
        CAPTURE (name);
        const auto hits = phazite::Transients::analyse (file);
        REQUIRE (hits.has_value());
        REQUIRE (hits->size() == times.size());

        // Ogg Vorbis spreads a hit over the block it is in: 46 ms at the most, at this rate.
        for (std::size_t i = 0; i < times.size(); ++i)
            CHECK (std::abs ((*hits)[i] - times[i]) < (file.hasFileExtension ("ogg") ? 0.05 : 0.01));
    }

    // And a header alone, which says that days of sound follow it, costs nothing. In 16 bits, as JUCE's reader takes what isn't
    // there for zeros, which aren't silence in 8.
    juce::int64 kept = -1;
    const auto header = writeLongWav (temp.folder.getChildFile ("Header.wav"), 1LL << 32, 0, 2);
    REQUIRE (phazite::makeAudioReader (header) != nullptr);
    REQUIRE (phazite::makeAudioReader (header)->lengthInSamples == 1LL << 32);
    const auto none = phazite::Transients::analyse (header, nullptr, nullptr, &kept);
    REQUIRE (none.has_value());
    CHECK (none->empty());
    CHECK (kept == 0);

    // Nor does a silence that isn't quite none, as that of an Opus file is: a second of a sound, and five of it.
    juce::AudioBuffer<float> trails (1, 6 * 44100);
    juce::FloatVectorOperations::fill (trails.getWritePointer (0), 1.0e-20f, trails.getNumSamples());
    trails.copyFrom (0, 0, sound, 0, (int) (4.0 * 44100.0), 44100);
    const auto hits = phazite::Transients::analyse (writeWav ("Trails.wav", trails, 44100.0), nullptr, nullptr, &kept);
    REQUIRE (hits.has_value());
    CHECK (hits->size() == 1);
    CHECK (kept == 2 * 44100);

    // And a header that says minutes of it in many channels is given up on, after as much as 11 minutes of a song at 192 kHz.
    auto numSteps = 0;
    const auto wide = writeLongWav (temp.folder.getChildFile ("Wide.wav"), 1LL << 27, 0, 2, 64, 768000);
    REQUIRE (phazite::makeAudioReader (wide) != nullptr);
    REQUIRE (phazite::makeAudioReader (wide)->lengthInSamples == 1LL << 27);
    REQUIRE (phazite::Transients::analyse (wide, nullptr, [&numSteps] (float) { ++numSteps; }, &kept).has_value());
    CHECK (kept == 0);
    CHECK (numSteps < 10); // of 175 seconds
}

TEST_CASE ("M4A files are among those that Phazite reads, whatever the case of their names")
{
    const phazite::test::TemporaryFolder temp;
    const auto track = makeStereo (9, 4);
    const auto file = m4a::makeFile ({ track });
    const auto expected = readFile (file);

    for (const auto* name : { "Memo.m4a", "Memo.M4A", "Layers.qta" })
    {
        const juce::String shown (name);
        CAPTURE (shown);
        const auto onDisk = temp.folder.getChildFile (name);
        REQUIRE (onDisk.replaceWithData (file.getData(), file.getSize()));
        CHECK (phazite::getFileKind (onDisk) == phazite::FileKind::audio);
        const auto reader = phazite::makeAudioReader (onDisk);
        REQUIRE (reader != nullptr);
        CHECK (reader->getFormatName() == "M4A file");
        CHECK ((readAll (*reader) == expected));
        CHECK (phazite::findWhyNoSound (onDisk, name).isEmpty());
        CHECK (juce::WildcardFileFilter (phazite::getSoundFilePattern(), {}, {}).isFileSuitable (onDisk));
    }

    // A file chooser for sounds offers all that the browser lists.
    for (const auto& extension : phazite::test::getEngineContext().getAudioFileExtensions())
    {
        CAPTURE (extension);
        CHECK (juce::WildcardFileFilter (phazite::getSoundFilePattern(), {}, {})
                   .isFileSuitable (temp.folder.getChildFile ("Sound" + extension)));
    }

    // A file whose kind has no words of its own for what is wrong gets Phazite's general ones.
    const auto text = temp.folder.getChildFile ("Words.wav"), empty = temp.folder.getChildFile ("Empty.wav");
    REQUIRE (text.replaceWithText ("Only some words."));
    CHECK (phazite::findWhyNoSound (text, "Words.wav")
           == juce::String ("Phazite can't read Words.wav: it is damaged, or in a form that Phazite doesn't know."));
    CHECK (phazite::findWhyNoSound (phazite::test::writeSound (empty, 0.0), "Empty.wav")
           == juce::String ("There is no sound in Empty.wav."));

    for (const juce::String gone : { "Gone.wav", "Gone.m4a" })
        CHECK (phazite::findWhyNoSound (temp.folder.getChildFile (gone), gone) == "Phazite couldn't open " + gone + ".");

    REQUIRE (temp.folder.getChildFile ("Words.m4a").replaceWithText ("Only some words."));
    CHECK (phazite::findWhyNoSound (temp.folder.getChildFile ("Words.m4a"), "Words.m4a")
           == juce::String ("Phazite can't read Words.m4a: it is damaged, or not an M4A file."));
}

TEST_CASE ("A voice memo shows in the browser, previews, and plays from the playlist as the same sound from a WAV file does")
{
    const phazite::test::TemporaryFolder temp;
    constexpr int rate = 48000, length = rate; // a second, two beats of a new song

    // The same sound in both kinds of files.
    juce::Random random (31);
    std::vector<std::vector<int>> samples (1);

    for (int i = 0; i < length; ++i)
        samples[0].push_back ((int) std::lround (8000.0 * std::sin (0.05 * i) * std::exp (-3.0 * i / length)));

    const auto memo = temp.folder.getChildFile ("Voice Memo.m4a"), wav = temp.folder.getChildFile ("As Before.wav");
    const auto file =
        m4a::makeFile ({ makeLossless (samples, { .numChannels = 1, .sampleRate = rate }, random) }, { .isOutlineLast = true });
    REQUIRE (memo.replaceWithData (file.getData(), file.getSize()));

    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (wav);
        const auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        juce::AudioBuffer<float> sound (1, length);

        for (int i = 0; i < length; ++i)
            sound.setSample (0, i, (float) samples[0][(std::size_t) i] / 32768.0f);

        REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, length));
    }

    SUBCASE ("The browser")
    {
        phazite::Settings settings;
        phazite::Library library (phazite::test::getEngineContext(), settings, {});
        library.addUserFolder (temp.folder);
        const auto listed = library.listFolder (temp.folder);
        REQUIRE (listed.size() == 2);
        CHECK (listed[1].name == juce::String ("Voice Memo"));
        CHECK (listed[1].kind == phazite::LibraryItem::Kind::sound);
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
        CHECK (library.search ("memo").size() == 1);

        phazite::test::TestSong song;
        const auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());
        CHECK (previewer->play (memo, song.context));
        CHECK (previewer->getFile() == memo);
        previewer->stop();
    }

    SUBCASE ("The playlist")
    {
        const auto playDropped = [] (const juce::File& dropped)
        {
            phazite::test::TestSong song;
            REQUIRE (
                phazite::importFilesInBackground (song.context, { dropped.getFullPathName() }, song.firstTrack, phazite::test::at (0.0)));
            phazite::test::waitForAudioWork (song.context);
            const auto& model = *phazite::findSong (song.context);
            const auto clips = phazite::getClips (model, song.firstTrack);
            REQUIRE (clips.size() == 1);
            CHECK (phazite::getClipFile (model, clips[0]) == song.getProject().getAudioFolder().getChildFile (dropped.getFileName()));
            CHECK (phazite::getClipRange (model, clips[0]).getLength().inBeats() == doctest::Approx (2.0));

            phazite::test::EnginePlayback playback;
            phazite::test::EnginePlayback::waitForFiles();
            song.run ("transport.playStop");
            return playback.play (0.9);
        };

        const auto played = playDropped (memo), asBefore = playDropped (wav);
        CHECK (played.getMagnitude (0, played.getNumSamples()) > 0.1f);

        for (int channel = 0; channel < 2; ++channel)
            CHECK (std::equal (played.getReadPointer (channel), played.getReadPointer (channel) + played.getNumSamples(),
                               asBefore.getReadPointer (channel)));
    }

    SUBCASE ("The devices that play a sound file, each with the project's own copy of it")
    {
        phazite::test::TestSong song;
        auto& model = *phazite::findSong (song.context);
        const auto sampler = song.setInstrument (song.firstTrack, phazite::devices::Sampler::typeID);
        const auto reverb = song.addEffect (song.firstTrack, phazite::devices::Reverb::typeID);
        const auto amp = song.addEffect (song.firstTrack, phazite::devices::Amp::typeID);
        CHECK (phazite::setSampleFile (model, sampler, memo));
        CHECK (phazite::setImpulseFile (model, reverb, memo));
        CHECK (phazite::setCabinetFile (model, amp, memo));
        CHECK (phazite::getDeviceSoundFiles (model).size() == 3);

        // What they have of it: the sampler its sound, the reverb and the amp's cabinet a response.
        const auto areSame = [] (const auto& a, const auto& b)
        {
            const auto numSamples = a.audio.getNumSamples();
            return juce::exactlyEqual (a.sampleRate, b.sampleRate) && a.audio.getNumChannels() == b.audio.getNumChannels() && numSamples > 0
                   && numSamples == b.audio.getNumSamples()
                   && std::equal (a.audio.getReadPointer (0), a.audio.getReadPointer (0) + numSamples, b.audio.getReadPointer (0));
        };
        const auto sampled = phazite::getSampleSound (model, sampler), sampledAsBefore = phazite::readSampleSound (wav);
        REQUIRE (sampled != nullptr);
        REQUIRE (sampledAsBefore != nullptr);
        CHECK (areSame (*sampled, *sampledAsBefore));
        const auto response = phazite::getImpulseSound (model, reverb), responseAsBefore = phazite::readImpulseSound (wav);
        REQUIRE (response != nullptr);
        REQUIRE (responseAsBefore != nullptr);
        CHECK (areSame (*response, *responseAsBefore));
    }
}
