// SPDX-License-Identifier: AGPL-3.0-or-later
#include "M4aFile.h"

#include "internal/AacDecoder.h"
#include "internal/AlacDecoder.h"
#include "internal/Mp4File.h"
#include "internal/PastEnd.h"
#include "model/base/Utf8.h"

#include <PhaziteText/model-engine.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::engine;

namespace
{
    std::unique_ptr<PacketDecoder> makeDecoder (const Mp4File::Track& track, M4aProblem& problem)
    {
        using Coding = Mp4File::Track::Coding;

        switch (track.coding)
        {
            case Coding::aac:
                return makeAacDecoder (track.setup, problem);

            case Coding::appleLossless:
                return makeAlacDecoder (track.setup, problem);

            case Coding::isProtected:
                problem = { M4aProblem::Kind::isProtected };
                return {};

            case Coding::other:
            default:
                break;
        }

        const auto isSpatial = track.codingName == "apac"; // not user text: as the file names it
        problem = { M4aProblem::Kind::coding, isSpatial ? juce::String (words::m4a::codings::spatial) : track.codingName };
        return {};
    }

    // Takes out of what is heard what packets of Apple Lossless don't have, which is silent: where a program joined several sounds as
    // they were, the last packet of each says itself that it has fewer samples than the others, and lasts so much less. So does the
    // file's last, whose time a program that copied it may not have known. Where so many of those that last less, one after another,
    // have as many, the file's times only waver from there on, and no more of them are asked.
    void takeOutMissing (Mp4File::Sound& sound, const PacketDecoder& decoder, juce::InputStream& stream)
    {
        constexpr std::size_t enough = 16;
        const auto perPacket = decoder.getSound().samplesPerPacket;
        std::vector<Mp4File::Span> missing;

        const auto ask = [&] (std::size_t index)
        {
            std::array<std::uint8_t, PacketDecoder::bytesToCount> bytes {};
            const auto& packet = sound.packets[index];
            const auto size = (int) std::min<std::size_t> (bytes.size(), packet.size);
            const auto numRead = size > 0 && stream.setPosition (packet.place) ? stream.read (bytes.data(), size) : 0;
            const auto numSamples = decoder.countSamples ({ bytes.data(), (std::size_t) std::max (0, numRead) });

            if (numSamples < perPacket)
                missing.push_back ({ (juce::int64) index * perPacket + numSamples, perPacket - numSamples });

            return numSamples < perPacket;
        };

        for (std::size_t i = 0, numWhole = 0; i < sound.shorter.size() && numWhole < enough; ++i)
            numWhole = ask (sound.shorter[i]) ? 0 : numWhole + 1;

        if (! sound.packets.empty())
            ask (sound.packets.size() - 1);

        std::ranges::sort (missing, {}, &Mp4File::Span::start);
        std::vector<Mp4File::Span> left;
        auto next = missing.begin();

        for (const auto& span : sound.heard)
        {
            auto from = span.start;
            const auto end = span.start + span.length;
            const auto keepTo = [&left, &from] (juce::int64 to)
            {
                if (to > from)
                    left.push_back ({ from, to - from });
            };

            while (next != missing.end() && next->start + next->length <= from)
                ++next;

            for (auto gap = next; gap != missing.end() && gap->start < end; ++gap)
            {
                keepTo (gap->start);
                from = gap->start + gap->length;
            }

            keepTo (end);
        }

        sound.heard = std::move (left);
    }

    //==============================================================================
    class M4aReader final : public juce::AudioFormatReader
    {
    public:
        M4aReader (juce::InputStream* stream, const juce::String& format, std::unique_ptr<PacketDecoder> ofSound, Mp4File::Sound sound)
            : juce::AudioFormatReader (stream, format),
              decoder (std::move (ofSound)),
              kind (decoder->getSound()),
              packets (std::move (sound.packets)),
              samples ((std::size_t) kind.numChannels * (std::size_t) kind.samplesPerPacket)
        {
            sampleRate = kind.sampleRate;
            numChannels = (unsigned int) kind.numChannels;
            bitsPerSample = (unsigned int) kind.bitsPerSample;
            usesFloatingPointData = kind.isFloat;

            heard.reserve (sound.heard.size());

            for (const auto& span : sound.heard)
            {
                heard.push_back ({ lengthInSamples, span.start, span.length });
                lengthInSamples += span.length;
            }

            constexpr std::uint32_t most = 4 * 1024 * 1024; // bytes; a packet that says it has more isn't sound
            std::uint32_t longest = 0;

            for (const auto& packet : packets)
                if (packet.size <= most)
                    longest = std::max (longest, packet.size);

            bytes.resize (longest);

            for (int channel = 0; channel < kind.numChannels; ++channel)
                channels.push_back (samples.data() + (std::ptrdiff_t) channel * kind.samplesPerPacket);
        }

        // Whether the first packets can be made out, or others where it is damaged there, which says more than what the file says of
        // them, and hold no more than this makes of them: why it can't be read, if not.
        M4aProblem tryPackets()
        {
            constexpr std::size_t enough = 8;
            auto isSound = false;
            decoder->begin();

            for (std::size_t i = 0; i < std::min (enough, packets.size()); ++i)
                isSound = decode (i) || isSound;

            for (std::size_t i = 1; i <= enough && ! isSound; ++i)
            {
                decoder->begin();
                isSound = decode (packets.size() * i / (enough + 1));
            }

            if (decoder->leavesOut())
                return { M4aProblem::Kind::coding, words::m4a::codings::highEfficiency };

            return { isSound ? M4aProblem::Kind::none : M4aProblem::Kind::damaged };
        }

        bool readSamples (int* const* destination, int numDestChannels, int startOffset, juce::int64 start, int numSamples) override
        {
            numSamples = silencePastEnd (destination, numDestChannels, startOffset, start, numSamples, lengthInSamples);

            if (numSamples == 0)
                return true;

            auto span = std::prev (std::ranges::upper_bound (heard, start, {}, &Heard::from));

            while (numSamples > 0)
            {
                if (start >= span->from + span->length)
                    ++span;

                const auto place = span->start + start - span->from;
                const auto inPacket = (int) (place % kind.samplesPerPacket);
                const auto part =
                    (int) std::min<juce::int64> ({ numSamples, kind.samplesPerPacket - inPacket, span->from + span->length - start });
                hold ((std::size_t) (place / kind.samplesPerPacket));

                for (int channel = 0; channel < numDestChannels; ++channel)
                    if (destination[channel] != nullptr)
                        std::copy_n (channels[(std::size_t) std::min (channel, kind.numChannels - 1)] + inPacket, part,
                                     destination[channel] + startOffset);

                start += part;
                startOffset += part;
                numSamples -= part;
            }

            return true;
        }

    private:
        // A part of the packets' sound that is heard, and from where on in what is heard; none is empty.
        struct Heard
        {
            juce::int64 from = 0, start = 0, length = 0;
        };

        const std::unique_ptr<PacketDecoder> decoder;
        const PacketDecoder::Sound kind;
        const std::vector<Mp4File::Packet> packets;
        std::vector<Heard> heard;
        std::vector<std::uint8_t> bytes;     // of a packet
        std::vector<std::int32_t> samples;   // its sound
        std::vector<std::int32_t*> channels; // in there
        std::optional<std::size_t> held;     // the packet whose sound it is

        void hold (std::size_t index)
        {
            if (held == index)
                return;

            if (! held.has_value() || *held + 1 != index)
            {
                decoder->begin();

                for (auto before = index - std::min (index, (std::size_t) kind.packetsBefore); before < index; ++before)
                    decode (before);
            }

            decode (index);
            held = index;
        }

        // From the stream itself, a packet at a time, each in one read.
        bool decode (std::size_t index)
        {
            const auto& packet = packets[index];
            const auto isReadable = packet.size > 0 && packet.size <= bytes.size() && input->setPosition (packet.place);
            const auto numRead = isReadable ? input->read (bytes.data(), (int) packet.size) : 0;
            return decoder->decode ((std::int64_t) index, { bytes.data(), (std::size_t) std::max (0, numRead) }, channels.data());
        }
    };

    // A reader of the file's first track of sound that Phazite can read. None, and why its first one can't be, where it has none:
    // the stream is the caller's then, and else the reader's.
    std::unique_ptr<M4aReader> makeReader (juce::InputStream& stream, const juce::String& format, M4aProblem& problem)
    {
        Mp4File file (stream);
        problem = { file.isOne() ? M4aProblem::Kind::noSound : M4aProblem::Kind::damaged };
        constexpr int mostTried = 4; // tracks whose packets are looked for, which takes as long as the file has many
        auto numTried = 0;
        auto isFirst = true;

        for (const auto& track : file.getTracks())
        {
            M4aProblem ofTrack;

            if (auto decoder = makeDecoder (track, ofTrack))
            {
                if (++numTried > mostTried)
                    break;

                const auto kind = decoder->getSound();
                auto sound = file.findSound (track, kind.sampleRate, kind.samplesPerPacket);

                if (track.coding == Mp4File::Track::Coding::appleLossless)
                    takeOutMissing (sound, *decoder, stream);

                if (sound.heard.empty())
                {
                    ofTrack = { M4aProblem::Kind::noSound };
                }
                else
                {
                    auto reader = std::make_unique<M4aReader> (&stream, format, std::move (decoder), std::move (sound));
                    ofTrack = reader->tryPackets();

                    if (ofTrack.kind == M4aProblem::Kind::none)
                    {
                        problem = ofTrack;
                        return reader;
                    }

                    reader->input = nullptr;
                }
            }

            if (std::exchange (isFirst, false))
                problem = ofTrack;
        }

        return {};
    }
} // namespace

M4aFormat::M4aFormat()
    : juce::AudioFormat ("M4A file", ".m4a .qta") // not user text: a format's name as JUCE's have theirs, and the files' endings
{
}

juce::Array<int> M4aFormat::getPossibleSampleRates()
{
    return {};
}
juce::Array<int> M4aFormat::getPossibleBitDepths()
{
    return {};
}

juce::AudioFormatReader* M4aFormat::createReaderFor (juce::InputStream* stream, bool deleteStreamIfOpeningFails)
{
    std::unique_ptr<juce::InputStream> own (deleteStreamIfOpeningFails ? stream : nullptr);

    if (stream == nullptr)
        return nullptr;

    M4aProblem problem;
    auto reader = makeReader (*stream, getFormatName(), problem);

    if (reader != nullptr)
        own.release();

    return reader.release();
}

std::unique_ptr<juce::AudioFormatWriter> M4aFormat::createWriterFor (std::unique_ptr<juce::OutputStream>&,
                                                                     const juce::AudioFormatWriterOptions&)
{
    return {};
}

juce::String M4aFormat::describeProblem (const juce::File& file, const juce::String& name)
{
    M4aProblem problem { M4aProblem::Kind::damaged };

    if (auto stream = file.createInputStream())
        if (makeReader (*stream, getFormatName(), problem) != nullptr)
            stream.release(); // it went with the reader

    switch (problem.kind)
    {
        case M4aProblem::Kind::none:
            return {};

        case M4aProblem::Kind::noSound:
            return words::sounds::empty (name);

        case M4aProblem::Kind::isProtected:
            return words::m4a::isProtected (name);

        case M4aProblem::Kind::coding:
            return words::m4a::otherCoding (name, problem.coding);

        case M4aProblem::Kind::channels:
            return words::m4a::channels (name);

        case M4aProblem::Kind::layout:
            return words::m4a::layout (name);

        case M4aProblem::Kind::damaged:
        default:
            return words::m4a::damaged (name);
    }
}
} // namespace phazite
