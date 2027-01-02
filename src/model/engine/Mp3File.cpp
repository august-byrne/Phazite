// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Mp3File.h"
#include "internal/PastEnd.h"
#include "model/base/Numbers.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    constexpr int headBytes = 38;           // of a frame, which say all that is asked of it here
    constexpr int smallestFrame = 24;       // bytes: one of 8 kbps at 24 kHz
    constexpr int framesAhead = 100;        // looked for at once, as a sound is mostly read on
    constexpr int furthestGap = 1 << 16;    // bytes that aren't frames, looked through for the next one
    constexpr int decoderDelay = 529;       // samples a decoder gives before the sound, which LAME's tag leaves out
    constexpr int samplesPerRound = 4608;   // after which a decoder's filter bank is where it was: nine rounds of its 16 steps of
                                            // 32 samples, which are whole frames of either length
    constexpr int highestBitRateIndex = 14; // of the largest frames, which have room for all that one may reach back to

    constexpr const char* titlesWords[] { "ID3" };                 // not user text: how a tag of titles, a picture and the like begins
    constexpr const char* oldTitlesWords[] { "TAG" };              // not user text: how an older kind of them, at a file's end, does
    constexpr const char* tagWords[] { "Info", "Xing" };           // not user text: how the tag in a file's first frame begins
    constexpr const char* coderWords[] { "LAME", "Lavf", "Lavc" }; // not user text: how LAME's part of it does, or FFmpeg's in its form

    // Whether some bytes start with one of a few words.
    template <size_t numWords>
    bool startsWithAny (const std::uint8_t* bytes, const char* const (&words)[numWords])
    {
        return std::any_of (std::begin (words), std::end (words),
                            [bytes] (const char* word) { return std::memcmp (bytes, word, std::strlen (word)) == 0; });
    }

    // What a frame of MPEG audio, layer III, says of itself in its first bytes (ISO/IEC 11172-3 and 13818-3).
    struct Frame
    {
        std::uint32_t header = 0;
        int sampleRate = 0, numChannels = 0;
        int bitRate = 0;     // in kbps
        int samples = 0;     // for each channel: 1152, or 576 at 24 kHz and lower
        int bytes = 0;       // its whole length
        int data = 0;        // where in it the data of the sound begins, after what says how it is coded
        int reachesBack = 0; // how many bytes of the data in the frames before it its own begins
        int needs = 0;       // how many bytes its own data has, from there on

        bool isLike (const Frame& other) const { return sampleRate == other.sampleRate && samples == other.samples; }
        int getRoom() const { return bytes - data; } // for data, its own and that of the frames after it
    };

    std::optional<Frame> readFrame (const std::uint8_t (&head)[headBytes])
    {
        Frame frame;
        frame.header = juce::ByteOrder::bigEndianInt (head);
        const auto bits = [&frame] (int lowest, std::uint32_t mask) { return (int) ((frame.header >> lowest) & mask); };
        const auto version = bits (19, 3); // 3 for MPEG-1, 2 for MPEG-2, 0 for its extension to lower rates
        const auto bitRateIndex = bits (12, 15), rate = bits (10, 3);

        if (bits (21, 0x7ff) != 0x7ff || version == 1 || bits (17, 3) != 1 || bitRateIndex == 0 || bitRateIndex == 15 || rate == 3
            || bits (0, 3) == 2) // which JUCE's decoder passes over
            return {};

        constexpr int bitRates[2][16] { { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 },
                                        { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 } };
        constexpr int rates[] { 44100, 48000, 32000 };
        const auto isFull = version == 3;
        const auto isMono = bits (6, 3) == 3;
        const auto checksum = bits (16, 1) == 0 ? 2 : 0; // bytes, after the header

        frame.sampleRate = rates[rate] >> (isFull ? 0 : version == 2 ? 1 : 2);
        frame.numChannels = isMono ? 1 : 2;
        frame.samples = isFull ? 1152 : 576;
        frame.bitRate = bitRates[isFull ? 1 : 0][bitRateIndex];
        frame.bytes = frame.samples * 125 * frame.bitRate / frame.sampleRate + bits (9, 1);
        frame.data = 4 + checksum + (isFull ? (isMono ? 17 : 32) : (isMono ? 9 : 17));

        // How the sound is coded: where its data begins, and then for each part of it, a channel of 576 samples, how long its
        // data is, in bits, and more.
        const auto* coding = head + 4 + checksum;
        const auto read = [coding] (int first, int count) // of its bits, 12 at most
        {
            const auto three = (coding[first / 8] << 16) | (coding[first / 8 + 1] << 8) | coding[first / 8 + 2];
            return (three >> (24 - count - first % 8)) & ((1 << count) - 1);
        };

        const auto numParts = frame.numChannels * (isFull ? 2 : 1);
        auto part = isFull ? (isMono ? 18 : 20) : (isMono ? 9 : 10);
        auto length = 0;

        for (int i = 0; i < numParts; ++i, part += isFull ? 59 : 63)
            length += read (part, 12);

        frame.reachesBack = read (0, isFull ? 9 : 8);
        frame.needs = (length + 7) / 8;
        return frame;
    }

    std::optional<Frame> readFrame (juce::InputStream& stream, juce::int64 place)
    {
        std::uint8_t head[headBytes] {}; // a short frame at the file's end has fewer

        if (! stream.setPosition (place))
            return {};

        const auto numRead = stream.read (head, headBytes);
        const auto frame = readFrame (head);
        return frame.has_value() && numRead >= frame->data ? frame : std::nullopt;
    }

    // Whether a frame that isn't made out here stands at a place: one of layer I or II, or one that doesn't say its length.
    bool isOtherFrame (juce::InputStream& stream, juce::int64 place)
    {
        if (! stream.setPosition (place))
            return false;

        const auto header = (std::uint32_t) stream.readIntBigEndian();
        const auto isFrame = (header >> 21) == 0x7ff && ((header >> 19) & 3) != 1 && ((header >> 17) & 3) != 0;
        return isFrame && (((header >> 17) & 3) != 1 || ((header >> 12) & 15) == 0);
    }

    // The first frame at a place or after it (like another, if one is given) that another frame follows, or the file's end:
    // what only looks like a frame is followed by neither.
    std::optional<juce::int64> findFrame (juce::InputStream& stream, juce::int64 place, const Frame* like = nullptr)
    {
        const auto length = stream.getTotalLength();

        for (const auto end = std::min (place + furthestGap, length); place < end; ++place)
            if (const auto frame = readFrame (stream, place); frame.has_value() && (like == nullptr || frame->isLike (*like)))
                if (place + frame->bytes == length || readFrame (stream, place + frame->bytes).has_value())
                    return place;

        return {};
    }

    // The place after what tells of a title, a picture and the like (an ID3 tag), if there is one at a place.
    juce::int64 skipTitles (juce::InputStream& stream, juce::int64 place)
    {
        std::uint8_t tag[10] {};

        if (! stream.setPosition (place) || stream.read (tag, 10) != 10 || ! startsWithAny (tag, titlesWords))
            return place;

        return place + 10 + ((tag[6] & 0x7f) << 21) + ((tag[7] & 0x7f) << 14) + ((tag[8] & 0x7f) << 7) + (tag[9] & 0x7f);
    }

    // What a file's first frame says of the others where it holds no sound but a tag: Xing's, which LAME added to.
    struct Tag
    {
        bool isTag = false, tellsSilence = false;
        juce::int64 numFrames = 0; // or 0 where it doesn't say
        int before = 0, after = 0; // samples of silence the coder put before the sound and after it, if it tells
    };

    Tag readTag (juce::InputStream& stream, juce::int64 place, const Frame& frame)
    {
        std::uint8_t bytes[180] {};
        const auto numBytes = std::min (frame.bytes, (int) sizeof (bytes));
        const auto hasChecksum = ((frame.header >> 16) & 1) == 0;
        const auto* tag = bytes + frame.data - (hasChecksum ? 2 : 0); // whose place takes no account of one

        if (! stream.setPosition (place) || stream.read (bytes, numBytes) != numBytes || ! startsWithAny (tag, tagWords))
            return {};

        Tag found { .isTag = true };
        const auto flags = tag[7]; // which numbers it has: of frames, of bytes, of places to jump to, and its quality
        const auto* lame = tag + 8 + ((flags & 1) ? 4 : 0) + ((flags & 2) ? 4 : 0) + ((flags & 4) ? 100 : 0) + ((flags & 8) ? 4 : 0);

        if ((flags & 1) != 0)
            found.numFrames = juce::ByteOrder::bigEndianInt (tag + 8);

        // Then LAME's part, or FFmpeg's in its form: who wrote it, and 21 bytes on the two silences, in twelve bits each.
        if (lame + 24 <= bytes + numBytes && startsWithAny (lame, coderWords))
        {
            found.tellsSilence = true;
            found.before = (lame[21] << 4) | (lame[22] >> 4);
            found.after = ((lame[22] & 15) << 8) | lame[23];
        }

        return found;
    }

    // How many frames there are from a file's first one, which is at a place, where all are of one bit rate, as those of most
    // files without a tag are: they stand evenly then, some a byte longer than others to keep them so, and a few of them, with
    // the last one, tell for all. A long file needn't be read whole to be opened. Nothing where one of those isn't there.
    std::optional<juce::int64> countEvenFrames (juce::InputStream& stream, juce::int64 place, const Frame& first)
    {
        constexpr int oldTitlesBytes = 128;
        std::uint8_t word[3] {};
        auto end = stream.getTotalLength();

        if (stream.setPosition (std::max ((juce::int64) 0, end - oldTitlesBytes)) && stream.read (word, 3) == 3
            && startsWithAny (word, oldTitlesWords))
            end -= oldTitlesBytes;

        const auto length = first.samples * 125.0 * first.bitRate / first.sampleRate; // of a frame, in bytes
        const auto numFrames = roundToWhole<juce::int64> ((double) (end - place) / length);
        const auto isAt = [&] (juce::int64 where, bool isLast)
        {
            const auto frame = readFrame (stream, where);
            return frame.has_value() && frame->isLike (first) && frame->bitRate == first.bitRate
                   && (isLast ? where + frame->bytes == end : readFrame (stream, where + frame->bytes).has_value());
        };

        for (const auto index : { numFrames / 4, numFrames / 2, numFrames * 3 / 4, numFrames - 1 })
        {
            const auto about = place + (juce::int64) ((double) index * length);
            const auto isLast = index == numFrames - 1;

            if (index < 0 || (! isAt (about, isLast) && ! isAt (about + 1, isLast)))
                return {};
        }

        return numFrames;
    }

    //==============================================================================
    // What JUCE's decoder reads: some bytes, and after them a file's from a place on, as far as it is let. Where the decoder
    // can't make out a frame it goes on to the next one without a word, and all that follows comes early; let read no further
    // than to the frame's end, it asks for more instead.
    class FrameStream final : public juce::InputStream
    {
    public:
        FrameStream (std::vector<std::uint8_t> bytes, juce::InputStream& stream, juce::int64 place, juce::int64 fileLength)
            : first (std::move (bytes)),
              file (stream),
              from (place - (juce::int64) first.size()),
              length (fileLength - from),
              end ((juce::int64) first.size())
        {
        }

        // Lets it be read up to a place in the file. At first its own bytes alone are.
        void letReadTo (juce::int64 place) { end = std::max (end, std::min (place - from, length)); }

        // Whether it has been asked for more than it was let give.
        bool hasRunOut() const { return ranOut; }

        juce::int64 getTotalLength() override { return length; }
        juce::int64 getPosition() override { return position; }

        bool setPosition (juce::int64 newPosition) override
        {
            position = newPosition;
            return true;
        }

        bool isExhausted() override
        {
            ranOut = ranOut || position >= end;
            return position >= end;
        }

        int read (void* destination, int maxBytes) override
        {
            const auto numFirst = (juce::int64) first.size();
            const auto numBytes = (int) juce::jlimit ((juce::int64) 0, (juce::int64) std::max (0, maxBytes), end - position);
            auto numRead = 0;

            if (position < numFirst)
            {
                numRead = (int) std::min ((juce::int64) numBytes, numFirst - position);
                std::memcpy (destination, first.data() + position, (size_t) numRead);
            }
            else if (numBytes > 0)
            {
                numRead = file.setPosition (from + position) ? std::max (0, file.read (destination, numBytes)) : 0;

                if (numRead < numBytes) // a file that has been cut short since it was opened
                    end = position + numRead;
            }

            position += numRead;
            return numRead;
        }

    private:
        const std::vector<std::uint8_t> first;
        juce::InputStream& file;
        const juce::int64 from;   // where in the file it would begin, had it no bytes of its own
        const juce::int64 length; // with all of the file
        juce::int64 end, position = 0;
        bool ranOut = false;
    };

    //==============================================================================
    class Mp3Reader final : public juce::AudioFormatReader
    {
    public:
        // Reads a stream whose first frame of sound is at a place, as its tag tells of it, if it has one.
        Mp3Reader (std::unique_ptr<juce::InputStream> stream, const juce::String& format, juce::int64 place, const Frame& first,
                   const Tag& tag)
            : juce::AudioFormatReader (stream.release(), format),
              kind (first),
              silenceBefore (tag.tellsSilence ? tag.before + decoderDelay : 0),
              furthestBack (first.samples == 1152 ? 511 : 255),
              fileLength (input->getTotalLength()),
              sound (first.numChannels, first.samples)
        {
            sampleRate = kind.sampleRate;
            numChannels = (unsigned int) kind.numChannels;
            bitsPerSample = 32;
            usesFloatingPointData = true;
            add (first, place);

            // As many frames as the tag says, if the file can hold them; else they are counted.
            auto numFrames = tag.numFrames;

            if (numFrames == 0 || numFrames > (fileLength - place) / smallestFrame)
            {
                findFrames (std::numeric_limits<int>::max());
                numFrames = (juce::int64) places.size();
            }

            lengthInSamples = std::max ((juce::int64) 0, numFrames * kind.samples - tag.before - tag.after);
        }

        // Never fails: what can't be made out of a damaged frame, or is missing at the end of a file cut short, is silent, and
        // moves nothing that comes after it.
        bool readSamples (int* const* destination, int numDestChannels, int startOffset, juce::int64 start, int numSamples) override
        {
            numSamples = silencePastEnd (destination, numDestChannels, startOffset, start, numSamples, lengthInSamples);

            while (numSamples > 0)
            {
                const auto place = start + silenceBefore;
                const auto inFrame = (int) (place % kind.samples);
                const auto part = std::min (numSamples, kind.samples - inFrame);
                decode ((size_t) (place / kind.samples));

                for (int channel = 0; channel < numDestChannels; ++channel)
                    if (destination[channel] != nullptr)
                        std::memcpy (destination[channel] + startOffset,
                                     sound.getReadPointer (std::min (channel, kind.numChannels - 1), inFrame),
                                     (size_t) part * sizeof (float));

                start += part;
                startOffset += part;
                numSamples -= part;
            }

            return true;
        }

    private:
        enum class Sound : std::uint8_t
        {
            whole,
            breaksOff, // the decoder can't make out all of it
            missing    // its data isn't all there
        };

        // Where a frame is, and what is known of its sound.
        struct Place
        {
            juce::int64 begin = 0;
            int bytes = 0;
            bool isMono = false;
            Sound sound = Sound::whole;

            juce::int64 getEnd() const { return begin + bytes; }
        };

        const Frame kind;                                 // the first frame of sound, which the others are like
        const int silenceBefore;                          // the samples the decoder gives before the sound
        const int furthestBack;                           // the bytes a frame may reach back, which it says in nine bits or in eight
        const juce::int64 fileLength;                     // in bytes
        std::vector<Place> places;                        // the frames, as far as they are found
        bool allFound = false;                            // up to the file's end
        int dataBefore = 0, dataKept = 0;                 // before the next frame, in bytes: all there is, and what a decoder has of it
        std::unique_ptr<juce::AudioFormatReader> decoder; // JUCE's, of a FrameStream, which goes on after the frame in `sound`
        juce::int64 decoded = 0;                          // the samples it has given
        juce::AudioBuffer<float> sound;                   // a frame's
        std::optional<size_t> held;                       // which one's

        // Whether a frame stands right after the one before it.
        bool follows (size_t index) const { return index > 0 && places[index - 1].getEnd() == places[index].begin; }

        // Whether a frame has a right channel, of which the decoder holds none of the sound right before: the one before it, which
        // it follows, is in mono.
        bool becomesStereo (size_t index) const { return kind.numChannels == 2 && places[index - 1].isMono && ! places[index].isMono; }

        // Whether the decoder begins anew at a frame: at the first one, after something else in the file, after a frame that it
        // can't play, or not all of, and where frames in mono end.
        bool beginsAnew (size_t index) const
        {
            return ! follows (index) || places[index - 1].sound != Sound::whole || becomesStereo (index);
        }

        // Takes in the next frame found. One is missing whose data isn't all there: the first ones of a file cut out of a longer
        // one, or after a gap, reach back to what is gone, a damaged one asks for more than there can be, and the last one may
        // be cut short. That the frame before it breaks off counts for nothing here, known or not yet, so that a place gives the
        // same whatever was read before.
        void add (const Frame& frame, juce::int64 begin)
        {
            places.push_back ({ .begin = begin, .bytes = frame.bytes, .isMono = frame.numChannels == 1 });
            const auto index = places.size() - 1;

            if (! follows (index))
                dataBefore = dataKept = 0;
            else if (places[index - 1].sound == Sound::missing || becomesStereo (index))
                dataKept = dataBefore; // as the decoder begins anew

            if (frame.reachesBack > dataKept || frame.needs > frame.reachesBack + frame.getRoom()
                || begin + frame.data + frame.needs - frame.reachesBack > fileLength)
                places.back().sound = Sound::missing;

            dataBefore = std::min (furthestBack, dataBefore + frame.getRoom());
            dataKept = frame.reachesBack + frame.getRoom();
        }

        // Finds the frames up to one of them, from the last one found on; false if the file ends before it.
        bool findFrames (size_t index)
        {
            if (index >= places.size() && ! allFound)
            {
                juce::BufferedInputStream stream (*input, 1 << 16);

                while (! allFound && places.size() <= index + framesAhead)
                {
                    auto place = std::optional (places.back().getEnd());
                    auto frame = readFrame (stream, *place);

                    if (! frame.has_value() || ! frame->isLike (kind))
                    {
                        place = findFrame (stream, skipTitles (stream, *place), &kind);
                        frame = place.has_value() ? readFrame (stream, *place) : std::nullopt;
                    }

                    if (frame.has_value())
                        add (*frame, *place);

                    allFound = ! frame.has_value();
                }
            }

            return index < places.size();
        }

        // Has a frame's sound in `sound`: silence for one after the file's last, or whose data is missing.
        void decode (size_t index)
        {
            if (held == index)
                return;

            const auto isNext = decoder != nullptr && held.has_value() && index == *held + 1;
            held = index;

            if (! findFrames (index) || places[index].sound == Sound::missing)
            {
                decoder = nullptr;
                sound.clear();
                return;
            }

            if (! isNext || beginsAnew (index))
                while (! beginAt (index)) // again, after a frame that turned out to break off
                    ;

            decodeNext (index);

            if (places[index].isMono && kind.numChannels == 2)
                sound.copyFrom (1, 0, sound, 0, 0, kind.samples);
        }

        // Has the decoder give its next frame, which is this one. False where it breaks off: after what could be made out of it
        // comes silence, and the decoder is done with.
        bool decodeNext (size_t index)
        {
            auto& stream = static_cast<FrameStream&> (*decoder->input);
            stream.letReadTo (places[index].getEnd());

            if (readDecoder() && ! stream.hasRunOut())
                return true;

            places[index].sound = Sound::breaksOff;
            decoder = nullptr;
            return false;
        }

        // The decoder's next samples, as many as a frame has.
        bool readDecoder()
        {
            const auto start = std::exchange (decoded, decoded + kind.samples);
            return decoder->readSamples (reinterpret_cast<int* const*> (sound.getArrayOfWritePointers()), kind.numChannels, 0, start,
                                         kind.samples);
        }

        // Begins a decoder whose next frame is this one. It begins at least two frames before, as a frame's sound is laid over
        // the end of the one's before it, and that one's over the one's before that; and whole rounds of its filter bank from
        // the file's start, so that the sound is, to the last bit, the same as having read from there. The frames before one
        // that it begins anew at are silent, as it began anew there having read from the start too. False where a frame on the
        // way turned out to break off.
        bool beginAt (size_t index)
        {
            const auto round = (size_t) (samplesPerRound / kind.samples);
            const auto first = (index - std::min (index, (size_t) 2)) / round * round;
            auto played = index;

            while (played > first && ! beginsAnew (played))
                --played;

            // A silent frame, and one for each before the first to be played, at whose end is the data that one may reach back to.
            const auto header = (kind.header & ~0xf200u) | (highestBitRateIndex << 12) | 0x10000u; // no padding, no checksum
            const std::uint8_t head[headBytes] { (std::uint8_t) (header >> 24), (std::uint8_t) (header >> 16), (std::uint8_t) (header >> 8),
                                                 (std::uint8_t) header };
            const auto silent = (size_t) readFrame (head).value_or (kind).bytes;
            const auto numSilent = played - first + 1;
            std::vector<std::uint8_t> bytes (numSilent * silent);

            for (size_t at = 0; at < bytes.size(); at += silent)
                std::copy_n (std::begin (head), 4, bytes.begin() + (std::ptrdiff_t) at);

            const auto before = readDataBefore (played);
            std::copy (before.begin(), before.end(), bytes.end() - (std::ptrdiff_t) before.size());

            auto stream = std::make_unique<FrameStream> (std::move (bytes), *input, places[played].begin, fileLength);
            decoder.reset (juce::MP3AudioFormat().createReaderFor (stream.release(), true));
            decoded = 0;
            jassert (decoder != nullptr); // it begins with a frame that is as it should be

            for (size_t i = 0; i < numSilent; ++i)
                readDecoder();

            for (auto frame = played; frame < index; ++frame)
                if (! decodeNext (frame))
                    return false;

            return true;
        }

        // The sound's data at the end of the frames before one, as far back as a frame may reach and nothing came between them.
        std::vector<std::uint8_t> readDataBefore (size_t index)
        {
            std::vector<std::uint8_t> data;

            while ((int) data.size() < furthestBack && follows (index))
            {
                const auto& place = places[--index];
                const auto frame = readFrame (*input, place.begin);

                if (! frame.has_value())
                    break;

                std::vector<std::uint8_t> part ((size_t) std::min (furthestBack - (int) data.size(), frame->getRoom()));
                input->setPosition (place.getEnd() - (juce::int64) part.size());
                input->read (part.data(), (int) part.size());
                data.insert (data.begin(), part.begin(), part.end());
            }

            return data;
        }

        JUCE_DECLARE_NON_COPYABLE (Mp3Reader)
    };
} // namespace

std::unique_ptr<juce::AudioFormatReader> readMp3InPlace (std::unique_ptr<juce::AudioFormatReader> reader)
{
    if (reader == nullptr || reader->input == nullptr || reader->getFormatName() != "MP3 file") // not user text: JUCE's name for it
        return reader;

    const auto left = reader->input->getPosition(); // where JUCE's reader goes on, if it is kept
    juce::BufferedInputStream stream (*reader->input, 8192);
    const auto start = skipTitles (stream, 0);
    auto place = isOtherFrame (stream, start) ? std::nullopt : findFrame (stream, start);
    auto frame = place.has_value() ? readFrame (stream, *place) : std::nullopt;
    Tag tag;

    if (frame.has_value())
    {
        tag = readTag (stream, *place, *frame);

        if (tag.isTag)
        {
            place = findFrame (stream, *place + frame->bytes, &*frame);
            frame = place.has_value() ? readFrame (stream, *place) : std::nullopt;
        }
    }

    if (! frame.has_value())
    {
        reader->input->setPosition (left);
        return reader;
    }

    if (tag.numFrames == 0)
        tag.numFrames = countEvenFrames (stream, *place, *frame).value_or (0);

    std::unique_ptr<juce::InputStream> file (std::exchange (reader->input, nullptr));
    return std::make_unique<Mp3Reader> (std::move (file), reader->getFormatName(), *place, *frame, tag);
}
} // namespace phazite
