// SPDX-License-Identifier: AGPL-3.0-or-later
// A VST3's state as its format's own preset file (.vstpreset), which Phazite keeps and DAWproject holds, and as JUCE's host
// of VST3s takes it (sandbox/core/Vst3State.h): each read back as it was written, and turned into the other.
#include "TestHelpers.h"
#include "sandbox/core/Vst3State.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstring>

namespace
{
using phazite::sandbox::Vst3State;

Vst3State makeState (bool withController)
{
    Vst3State state;
    state.classID = "0123456789ABCDEF0123456789ABCDEF";
    state.component = juce::MemoryBlock ("processor state \0\x01\x02", 19);
    state.hasComponent = true;

    if (withController)
    {
        state.controller = juce::MemoryBlock ("controller", 10);
        state.hasController = true;
    }

    return state;
}

// The SDK's PresetFile layout, read by hand: "VST3", the version, the class ID, then where the list starts.
juce::int64 readListStart (const juce::MemoryBlock& preset)
{
    return (juce::int64) juce::ByteOrder::littleEndianInt64 (static_cast<const char*> (preset.getData()) + 40);
}
} // namespace

TEST_CASE ("A VST3's preset file is written as the SDK writes one, and read back as it was")
{
    for (const auto withController : { true, false })
    {
        const auto state = makeState (withController);
        const auto preset = phazite::sandbox::writeVst3Preset (state);

        const auto* bytes = static_cast<const char*> (preset.getData());
        CHECK (std::memcmp (bytes, "VST3", 4) == 0);
        CHECK (juce::ByteOrder::littleEndianInt (bytes + 4) == 1u);
        CHECK (juce::String::fromUTF8 (bytes + 8, 32) == state.classID);
        CHECK (std::memcmp (bytes + readListStart (preset), "List", 4) == 0);
        CHECK (phazite::sandbox::readVst3ClassID (preset) == state.classID);

        const auto read = phazite::sandbox::readVst3Preset (preset);
        REQUIRE (read.has_value());
        CHECK (read->classID == state.classID);
        CHECK (read->component == state.component);
        CHECK (read->hasController == withController);
        CHECK (read->controller == state.controller);
    }
}

TEST_CASE ("What isn't a VST3 preset file reads as none, and so does one whose chunks don't fit")
{
    CHECK_FALSE (phazite::sandbox::readVst3Preset (juce::MemoryBlock ("not a preset", 12)).has_value());
    CHECK (phazite::sandbox::readVst3ClassID (juce::MemoryBlock ("not a preset", 12)).isEmpty());

    auto preset = phazite::sandbox::writeVst3Preset (makeState (true));

    // The list said to start past the file's end.
    auto pastEnd = preset;
    const auto far = juce::ByteOrder::swapIfBigEndian ((juce::uint64) pastEnd.getSize() + 100);
    std::memcpy (static_cast<char*> (pastEnd.getData()) + 40, &far, sizeof (far));
    CHECK_FALSE (phazite::sandbox::readVst3Preset (pastEnd).has_value());

    // A chunk said to be longer than the file.
    auto tooLong = preset;
    const auto listStart = readListStart (tooLong);
    const auto huge = juce::ByteOrder::swapIfBigEndian ((juce::uint64) 1 << 40);
    std::memcpy (static_cast<char*> (tooLong.getData()) + listStart + 8 + 12, &huge, sizeof (huge));
    CHECK_FALSE (phazite::sandbox::readVst3Preset (tooLong).has_value());
}

TEST_CASE ("JUCE's wrapper of a VST3's state and the preset file hold the same streams, each turned into the other")
{
    const auto state = makeState (true);
    const auto wrapped = phazite::sandbox::writeJuceVst3State (state);

    // JUCE's binary block: its magic number, the text's size, the XML and a zero byte.
    const auto* bytes = static_cast<const char*> (wrapped.getData());
    CHECK (juce::ByteOrder::littleEndianInt (bytes) == 0x21324356u);
    CHECK ((size_t) juce::ByteOrder::littleEndianInt (bytes + 4) == wrapped.getSize() - 9);
    CHECK (bytes[wrapped.getSize() - 1] == 0);

    const auto read = phazite::sandbox::readJuceVst3State (wrapped, state.classID);
    REQUIRE (read.has_value());
    CHECK (read->component == state.component);
    CHECK (read->controller == state.controller);
    CHECK (read->hasController);

    // Through the preset file and back to JUCE's form: the same block.
    const auto again = phazite::sandbox::readVst3Preset (phazite::sandbox::writeVst3Preset (*read));
    REQUIRE (again.has_value());
    CHECK (phazite::sandbox::writeJuceVst3State (*again) == wrapped);

    CHECK_FALSE (phazite::sandbox::readJuceVst3State (juce::MemoryBlock ("VST3 but not JUCE's", 19), {}).has_value());
}

TEST_CASE ("JUCE's host of VST3s is given a state as JUCE's writer writes it, or nothing where its XML would be read past its end")
{
    // Known bug 266: JUCE's host reads its block's XML with JUCE's reader (AudioProcessor::getXmlFromBinary()), which reads
    // past a text's end at a character reference left open. The helper gives it what getVst3StateToGive() makes of a
    // state (host/core/Instance.h: setPluginState()).
    const auto state = makeState (true);
    const auto wrapped = phazite::sandbox::writeJuceVst3State (state);

    // A preset file, and JUCE's own block, each as JUCE's writer writes the block.
    CHECK (phazite::sandbox::getVst3StateToGive (phazite::sandbox::writeVst3Preset (state)) == wrapped);
    CHECK (phazite::sandbox::getVst3StateToGive (wrapped) == wrapped);

    // JUCE's block with its text cut inside a reference, and with a document type whose entity ends a text of its own
    // inside one: nothing.
    const auto juceBlock = [] (const char* text)
    {
        juce::MemoryOutputStream out;
        out.writeInt ((int) 0x21324356u);
        out.writeInt ((int) std::strlen (text));
        out.write (text, std::strlen (text));
        out.writeByte (0);
        return out.getMemoryBlock();
    };

    for (const auto* text :
         { "<VST3PluginState><IComponent>&#x41", "<!DOCTYPE d [<!ENTITY a \"<e>&#38;#x41\">]><VST3PluginState>&a;</VST3PluginState>" })
    {
        CAPTURE (text);
        CHECK_FALSE (phazite::sandbox::getVst3StateToGive (juceBlock (text)).has_value());
    }

    // Nor for what is neither: JUCE's host does nothing with it.
    CHECK_FALSE (phazite::sandbox::getVst3StateToGive (juce::MemoryBlock ("not a state", 11)).has_value());
}

TEST_CASE ("A VST3 that keeps its settings in its controller alone: JUCE's block of that part is read, kept and given whole")
{
    // JUCE's host keeps a part only where the plug-in's getState() answers kResultTrue, which the SDK's own
    // Component::getState() doesn't: such a plug-in's block holds IEditController alone. Until the review of known bug 266's
    // fix it was refused as it was read, so the plug-in opened at its defaults every time.
    juce::XmlElement xml ("VST3PluginState");
    xml.createNewChildElement ("IEditController")->addTextElement (juce::MemoryBlock ("controller", 10).toBase64Encoding());
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (xml, block); // as JUCE's host writes it

    const auto read = phazite::sandbox::readJuceVst3State (block, {});
    REQUIRE (read.has_value());
    CHECK_FALSE (read->hasComponent);
    CHECK (read->hasController);
    CHECK (read->controller == juce::MemoryBlock ("controller", 10));
    CHECK (phazite::sandbox::writeJuceVst3State (*read) == block);
    CHECK (phazite::sandbox::getVst3StateToGive (block) == block); // byte for byte what JUCE's host wrote and reads

    // A block with neither part holds nothing to give.
    juce::MemoryBlock empty;
    juce::AudioProcessor::copyXmlToBinary (juce::XmlElement ("VST3PluginState"), empty);
    CHECK_FALSE (phazite::sandbox::readJuceVst3State (empty, {}).has_value());
    CHECK_FALSE (phazite::sandbox::getVst3StateToGive (empty).has_value());
}

TEST_CASE ("A part of JUCE's block whose count of bytes is more than its base 64 holds, or no count, is refused unread")
{
    // JUCE's decoder (MemoryBlock::fromBase64Encoding()) makes a block of the count before the '.' unchecked: "-1." and
    // "4294967295." asked for more memory than there is, which threw, and "1500000000." took that much.
    const auto juceBlock = [] (const juce::String& component)
    {
        juce::XmlElement xml ("VST3PluginState");
        xml.createNewChildElement ("IComponent")->addTextElement (component);
        xml.createNewChildElement ("IEditController")->addTextElement (juce::MemoryBlock ("controller", 10).toBase64Encoding());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (xml, block);
        return block;
    };

    const juce::MemoryBlock processor ("processor", 9);
    const auto good = processor.toBase64Encoding(); // "9." and twelve characters

    for (const auto& bad : { juce::String ("-1.QUJD"), juce::String ("4294967295.QUJD"), juce::String ("1500000000.QUJD"),
                             juce::String ("4.QUJD"), juce::String ("+3.QUJD"), juce::String (".QUJD"), juce::String ("3QUJD") })
    {
        CAPTURE (bad);
        const auto read = phazite::sandbox::readJuceVst3State (juceBlock (bad), {});
        REQUIRE (read.has_value()); // its controller's part alone
        CHECK_FALSE (read->hasComponent);
        CHECK (read->component.isEmpty());
        CHECK (read->hasController);
    }

    // As many bytes as its text holds, and fewer: read.
    for (const auto& fine : { good, juce::String ("3.QUJD"), juce::String ("2.QUJD"), juce::String ("0.") })
    {
        CAPTURE (fine);
        const auto read = phazite::sandbox::readJuceVst3State (juceBlock (fine), {});
        REQUIRE (read.has_value());
        CHECK (read->hasComponent);
    }

    const auto read = phazite::sandbox::readJuceVst3State (juceBlock (good), {});
    REQUIRE (read.has_value());
    CHECK (read->component == processor);
}
