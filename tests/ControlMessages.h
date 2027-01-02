// SPDX-License-Identifier: AGPL-3.0-or-later
// For tests of the control channel between Phazite and a helper (src/sandbox/core/Protocol.h): an example of every message
// and every answer, as each side writes it, some with what a plug-in that tells nonsense would send (texts of any length,
// values that are no number, sizes past any editor's), and a check that a message read holds no more than its bytes could;
// and a name for a block channel no other has.
#pragma once

#include "TestHelpers.h"
#include "sandbox/core/Protocol.h"

#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace phazite::test
{
// A name for a block channel that no other has (a test's, or one a crashed run left behind): short, for the operating
// systems' limits.
inline std::string makeChannelName()
{
    return "t" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()).substring (0, 14).toStdString();
}

// Every message there is (sandbox::AllMessages) and every request's answer, each as its bytes, more than one of some.
inline std::vector<juce::MemoryBlock> makeControlMessageExamples()
{
    using namespace sandbox;
    PluginInfo info;
    info.name = "Plug-in";
    info.latencySamples = 64;
    info.tailSeconds = 1.5;
    info.numInputChannels = info.numOutputChannels = 2;
    info.programs = { "Init", "Bright" };
    info.program = 1;
    info.hasEditor = true;

    for (int i = 0; i < 3; ++i)
        info.parameters.push_back ({ juce::String (i), "Parameter " + juce::String (i), "dB", 0.5f, 0.25f, 0, false, true });

    // What isn't a number in every numeric field, a number past a float's range, and texts of any length (known bug 181): a
    // plug-in that tells nonsense, as it opens and as it changes.
    constexpr auto notANumber = std::numeric_limits<double>::quiet_NaN(), infinite = std::numeric_limits<double>::infinity();
    const auto endless = juce::String::repeatedString ("x", 20000);
    auto wild = info;
    wild.name = endless;
    wild.tailSeconds = notANumber;
    wild.parameters[0] = { endless, endless, endless, (float) notANumber, (float) infinite, std::numeric_limits<int>::max(), false, true };
    wild.parameters[1].defaultValue = (float) -infinite;
    wild.parameters[2].value = (float) notANumber;
    wild.programs = { endless };
    wild.program = std::numeric_limits<int>::max();

    BlockChannel::Limits limits;
    limits.maxSamples = 512;
    const auto state = juce::MemoryBlock ("state bytes", 11);
    const auto description = juce::String ("<PLUGIN name=\"Plug-in\" format=\"VST3\" file=\"C:/Plug-ins/Plug-in.vst3\" uniqueId=\"7\"/>");
    constexpr auto most = std::numeric_limits<std::int32_t>::max(), least = std::numeric_limits<std::int32_t>::min();

    std::vector<juce::MemoryBlock> examples {
        encode (messages::Hello { protocolVersion }, 1),
        encode (messages::Hello::Reply { protocolVersion }, 1),
        encode (messages::Heartbeat {}, 2),
        encode (messages::Done {}, 2),
        encode (messages::OpenInstance { 3, "c0123456789abc", limits, 48000.0, description, state }, 3),
        encode (messages::OpenInstance { 3, "c0123456789abc", limits, 48000.0, description, {} }, 3),
        encode (messages::OpenInstance::Reply { true, {}, info }, 3),
        encode (messages::OpenInstance::Reply { true, endless, wild }, 3),
        encode (messages::OpenInstance::Reply { false, "The plug-in didn't load.", {} }, 3),
        encode (messages::CloseInstance { 3 }, 4),
        encode (messages::PrepareInstance { 3, "c0123456789abd", limits, 96000.0 }, 5),
        encode (messages::PrepareInstance::Reply { true }, 5),
        encode (messages::GetState { 3 }, 6),
        encode (messages::GetState::Reply { state }, 6),
        encode (messages::GetState::Reply { {} }, 6),
        encode (messages::SetState { 3, state, 1, { 0, 2 } }, 7),
        encode (messages::SetState { 3, {}, 2, {} }, 7),
        encode (messages::ParameterText { 3, 1, 0.5 }, 8),
        encode (messages::ParameterText::Reply { "-6 dB" }, 8),
        encode (messages::ParameterText::Reply { endless }, 8),
        encode (messages::ParameterValue { 3, 1, "-6 dB" }, 9),
        encode (messages::Stats {}, 10),
        encode (messages::Stats::Reply { 1.5, 1 << 24 }, 10),
        encode (messages::SetProgram { 3, 1, 5 }, 11),
        encode (messages::OpenEditor { 3 }, 12),
        encode (messages::OpenEditor::Reply { true, 640, 480, true }, 12),
        encode (messages::OpenEditor::Reply { true, most, least, false }, 12),
        encode (messages::OpenEditor::Reply { false, 0, 0, false }, 12),
        encode (messages::CloseEditor { 3 }, 13),
        encode (messages::Scan { "VST3", "C:/Plug-ins/Plug-in.vst3" }, 14),
        encode (messages::Scan::Reply { 2, { description, description } }, 14),
        encode (messages::Scan::Reply { 9000, { description } }, 14), // a shell file's, past what an answer names
        encode (messages::PlayLive { 3 }, 15),
        encode (messages::Refused {}, 16),
        encode (messages::Quit {}),
        encode (messages::SetParameter { 3, 1, 0.25, 3, false }),
        encode (messages::SetParameter { 3, 1, 0.25, 4, true }),
        encode (messages::PlaceEditor { 3, 0x10203, 10, 20, 640, 480 }),
        encode (messages::SetEditorKeys { 3, false, { { 'a', 0 }, { ' ', 1 } }, { { 30, 0 }, { 57, -1 } } }),
        encode (messages::SetEditorKeys { 3, true, {}, {} }),
        encode (messages::Gesture { 3, 1, true }),
        encode (messages::LatencyChanged { 3, most }),
        encode (messages::StateChanged { 3, 1, 4, true }),
        encode (messages::StateChanged { 3, least, 5, false }),
        encode (messages::ParametersChanged { 3, info.parameters }),
        encode (messages::ParametersChanged { 3, wild.parameters }),
        encode (messages::EditorResized { 3, most, least }),
        encode (messages::EditorKey { 3, true, 'a', -1, 30 }),
        encode (messages::ProgramPlayed { 3, 1, { { 0, 0.5 }, { 2, notANumber }, { -1, infinite } }, 4 }),
    };

    for (const auto value : { notANumber, infinite, -infinite, 1.0e300, -1.0e300, 0.5 })
    {
        examples.push_back (encode (messages::ParameterChanged { 3, 1, value, 4, false })); // as the helper tells one of the plug-in's own
        examples.push_back (encode (messages::ParameterValue::Reply { value }, 9));         // as an answer to a text typed is read
    }

    return examples;
}

// A message's bytes read as each message, and each answer, that they read whole as, each handed to visit; how many.
template <typename Visit>
int forEachReading (const juce::MemoryBlock& bytes, Visit&& visit)
{
    auto readings = 0;

    const auto readAs = [&bytes, &visit, &readings] (auto as)
    {
        if (auto message = sandbox::decode<typename decltype (as)::type> (bytes))
        {
            ++readings;
            visit (*message);
        }
    };

    sandbox::AllMessages::forEach (
        [&readAs] (auto as)
        {
            using Message = typename decltype (as)::type;
            readAs (as);

            if constexpr (sandbox::isRequest<Message>)
                readAs (std::type_identity<typename Message::Reply> {});
        });

    return readings;
}

// Whether every list, text and block a message read holds is no longer than the bytes it came in: empty if so, else what
// isn't.
class WithinBytes
{
public:
    explicit WithinBytes (size_t numBytes) noexcept
        : limit (numBytes)
    {
    }

    template <typename... T>
    void operator() (const T&... fields)
    {
        (check (fields), ...);
    }

    std::string problem;

private:
    size_t limit;

    void fail (const char* what)
    {
        if (problem.empty())
            problem = what;
    }

    template <typename T>
    void check (const T& field)
    {
        if constexpr (std::is_arithmetic_v<T>)
        {
        }
        else if constexpr (std::is_same_v<T, juce::String>)
        {
            if ((size_t) field.length() > limit) // in characters: bytes that are no UTF-8 read as more bytes than they were
                fail ("a text longer than its message");
        }
        else if constexpr (std::is_same_v<T, juce::MemoryBlock>)
        {
            if (field.getSize() > limit)
                fail ("a block larger than its message");
        }
        else if constexpr (std::is_same_v<T, sandbox::Bytes>)
        {
            check (field.get());
        }
        else if constexpr (sandbox::wire::isUpTo<T>)
        {
            if (field.list.size() > sandbox::wire::mostOf<T>)
                fail ("a list longer than its greatest count");

            check (field.list);
        }
        else if constexpr (std::is_same_v<T, sandbox::PluginInfo>)
        {
            check (field.name);
            check (field.parameters);
            check (field.programs);
        }
        else if constexpr (std::is_same_v<T, sandbox::ParameterInfo>)
        {
            check (field.id);
            check (field.name);
            check (field.label);
        }
        else if constexpr (sandbox::wire::isPair<T>)
        {
            check (field.first);
            check (field.second);
        }
        else if constexpr (sandbox::wire::isList<T>)
        {
            if (field.size() > limit)
                fail ("more items than its message has bytes");

            for (const auto& item : field)
                check (item);
        }
        else
        {
            T::fields (field, *this);
        }
    }
};
} // namespace phazite::test
