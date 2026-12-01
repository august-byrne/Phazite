// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Messages.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace phazite::sandbox
{
// Each field as JUCE's streams write it (OutputStream: numbers little-endian, a double by its bits, a bool as one byte, a
// text as UTF-8 with its end), which MessageReader reads with JUCE's MemoryInputStream; written straight into the block
// take() hands over, so that a plug-in's state is copied once into a message, and not again out of a stream.
MessageWriter::MessageWriter (MessageType type, std::int64_t request)
{
    add ((std::int32_t) type);
    add (request);
}

void MessageWriter::append (const void* data, size_t numBytes)
{
    if (numBytes == 0)
        return;

    // Grown by half again at least, so that many small fields make few moves; to the size asked for exactly when that is
    // more, so that a block alone (a state) is made room for once.
    if (const auto needed = numWritten + numBytes; needed > bytes.getSize())
        bytes.setSize (std::max (needed, bytes.getSize() + bytes.getSize() / 2), false);

    std::memcpy (static_cast<char*> (bytes.getData()) + numWritten, data, numBytes);
    numWritten += numBytes;
}

MessageWriter& MessageWriter::add (std::int32_t value)
{
    const auto bits = juce::ByteOrder::swapIfBigEndian ((juce::uint32) value);
    append (&bits, sizeof (bits));
    return *this;
}

MessageWriter& MessageWriter::add (std::int64_t value)
{
    const auto bits = juce::ByteOrder::swapIfBigEndian ((juce::uint64) value);
    append (&bits, sizeof (bits));
    return *this;
}

MessageWriter& MessageWriter::add (double value)
{
    std::int64_t bits = 0;
    static_assert (sizeof (bits) == sizeof (value));
    std::memcpy (&bits, &value, sizeof (bits));
    return add (bits);
}

MessageWriter& MessageWriter::add (bool value)
{
    const char byte = value ? 1 : 0;
    append (&byte, 1);
    return *this;
}

MessageWriter& MessageWriter::add (const juce::String& value)
{
    const auto text = value.toUTF8();
    append (text.getAddress(), text.sizeInBytes()); // with its end
    return *this;
}

MessageWriter& MessageWriter::add (const juce::MemoryBlock& value)
{
    add ((std::int64_t) value.getSize());
    append (value.getData(), value.getSize());
    return *this;
}

juce::MemoryBlock MessageWriter::take()
{
    bytes.setSize (numWritten, false);
    numWritten = 0;
    return std::move (bytes);
}

//==============================================================================
MessageReader::MessageReader (const juce::MemoryBlock& message)
    : in (message, false)
{
    type = (MessageType) readInt();
    request = readInt64();
}

bool MessageReader::has (juce::int64 numBytes)
{
    if (in.getNumBytesRemaining() >= numBytes)
        return true;

    failed = true;
    return false;
}

std::int32_t MessageReader::readInt()
{
    return has (4) ? in.readInt() : 0;
}

std::int64_t MessageReader::readInt64()
{
    return has (8) ? in.readInt64() : 0;
}

double MessageReader::readDouble()
{
    return has (8) ? in.readDouble() : 0.0;
}

bool MessageReader::readBool()
{
    return has (1) && in.readBool();
}

juce::String MessageReader::readString()
{
    // Its UTF-8 up to its end, a zero byte, which must be there: as JUCE's OutputStream::writeString() writes it.
    const auto* start = static_cast<const char*> (in.getData()) + in.getPosition();
    const auto left = (size_t) in.getNumBytesRemaining();
    const auto* end = left > 0 ? static_cast<const char*> (std::memchr (start, 0, left)) : nullptr;

    if (end == nullptr)
    {
        failed = true;
        return {};
    }

    in.skipNextBytes ((juce::int64) (end - start) + 1);
    return juce::String (juce::CharPointer_UTF8 (start), juce::CharPointer_UTF8 (end));
}

juce::MemoryBlock MessageReader::readBlock()
{
    const auto size = readInt64();

    if (size < 0 || ! has (size))
    {
        failed = true;
        return {};
    }

    juce::MemoryBlock block (static_cast<const char*> (in.getData()) + in.getPosition(), (size_t) size);
    in.skipNextBytes (size);
    return block;
}

size_t MessageReader::readCount (juce::int64 smallestItem)
{
    const auto count = readInt();

    if (count < 0 || (juce::int64) count > in.getNumBytesRemaining() / smallestItem)
    {
        failed = true;
        return 0;
    }

    return (size_t) count;
}
} // namespace phazite::sandbox
