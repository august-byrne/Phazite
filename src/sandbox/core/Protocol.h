// SPDX-License-Identifier: AGPL-3.0-or-later
// Every message of the control channel (Messages.h) as a struct: its fields as named members, and one function, fields(),
// that names each of them once, in the order they go on the wire, which writing a message (encode()) and reading it
// (decode()) both go through, so that the two sides can't differ in a field's order or kind. A request names its answer
// (its Reply), which sending it and reading its answer are typed by (Helper::send(), Answer: sandbox/client/Helper.h); a
// notice has none. A message is read whole or not at all: one whose fields run out early, or that goes on past them, is
// refused (a notice dropped, an answer taken for none), never read as zeros.
//
// A field is one of: a number of 32 or 64 bits, a double, a bool, a text, a block of bytes (its size, then its bytes; Bytes
// for one that may be large), a channel's limits (BlockChannel.h), a pair of fields, a list (its count, then its items: a
// count never taken for more items than the bytes left could hold, nor than the greatest count fields() gives it with
// upTo()), and what PluginInfo.h writes and reads of a plug-in (PluginInfo, its parameters). A part that is there only
// sometimes is said in fields() by what comes before it. What a field holds is checked where it is taken (PluginInfo.h's
// keep...() functions): reading it only makes sure that it was all there.
#pragma once

#include "BlockChannel.h"
#include "Messages.h"
#include "PluginInfo.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace phazite::sandbox
{
// A block of bytes that may be large (a plug-in's state, tens of megabytes): a message being written points at the block
// its sender keeps (borrowed: it must outlive the message's encode()), and one read holds a block of its own. Written as a
// block is.
class Bytes
{
public:
    Bytes() = default;

    Bytes (const juce::MemoryBlock& borrowed) noexcept // NOLINT(google-explicit-constructor): a message is made of either
        : view (&borrowed)
    {
    }

    Bytes (juce::MemoryBlock&& own) noexcept // NOLINT(google-explicit-constructor)
        : owned (std::move (own))
    {
    }

    const juce::MemoryBlock& get() const noexcept { return view != nullptr ? *view : owned; }

    // Its bytes as a block of their own: moved out of one read (or made with one), copied from one borrowed.
    juce::MemoryBlock take() { return view != nullptr ? *view : std::move (owned); }

private:
    juce::MemoryBlock owned;
    const juce::MemoryBlock* view = nullptr;
};

// The greatest count a list of a message's may have, said where fields() names the list: f (upTo<100> (self.items)). One
// read with more is refused; a sender keeps to it.
template <size_t Most, typename List>
struct UpTo
{
    List& list;
};

template <size_t Most, typename List>
UpTo<Most, List> upTo (List& list) noexcept
{
    return { list };
}

// The most plug-ins a scan's answer names, of the many a shell file may hold (several thousand: Waves' WaveShell holds
// hundreds); it says how many it found besides.
inline constexpr int maxScannedPlugins = 8192;

namespace messages
{
    // The answer of a request that answers nothing but that it was done.
    struct Done
    {
        static constexpr MessageType type = MessageType::reply;

        template <typename Self, typename Fields>
        static void fields (Self&, Fields&)
        {
        }
    };

    //==============================================================================
    // Phazite's requests.
    struct Hello
    {
        static constexpr MessageType type = MessageType::hello;
        std::int32_t version = 0; // protocolVersion

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.version);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            std::int32_t version = 0;

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.version);
            }
        };
    };

    struct Heartbeat
    {
        static constexpr MessageType type = MessageType::heartbeat;
        using Reply = Done;

        template <typename Self, typename Fields>
        static void fields (Self&, Fields&)
        {
        }
    };

    struct OpenInstance
    {
        static constexpr MessageType type = MessageType::openInstance;
        std::int64_t instance = 0;
        juce::String channel; // the name of the channel Phazite made for its blocks
        BlockChannel::Limits limits;
        double sampleRate = 0.0;
        juce::String description; // the plug-in's, as JUCE's XML for it
        Bytes state;              // its state (empty for its own defaults)

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.channel, self.limits, self.sampleRate, self.description, self.state);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            bool ok = false;
            juce::String why; // why not
            PluginInfo info;  // what it is, once it opened

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.ok, self.why);

                if (self.ok)
                    f (self.info);
            }
        };
    };

    struct CloseInstance
    {
        static constexpr MessageType type = MessageType::closeInstance;
        using Reply = Done;
        std::int64_t instance = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance);
        }
    };

    struct PrepareInstance
    {
        static constexpr MessageType type = MessageType::prepareInstance;
        std::int64_t instance = 0;
        juce::String channel;
        BlockChannel::Limits limits;
        double sampleRate = 0.0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.channel, self.limits, self.sampleRate);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            bool ok = false; // it plays the new channel from now on

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.ok);
            }
        };
    };

    struct GetState
    {
        static constexpr MessageType type = MessageType::getState;
        std::int64_t instance = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            Bytes state; // a VST3's as its format's preset file (Vst3State.h), another's as JUCE gives it

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.state);
            }
        };
    };

    // A state, which sets the plug-in's values; its number, of the one count of the states, the programs (SetProgram) and the
    // values set by hand (SetParameter) given to an instance; and the parameters that Phazite's engine moves, whose values the
    // state set are told back whatever the plug-in tells (ParameterChanged): JUCE's VST3 host tells none that is where
    // automation has it already.
    struct SetState
    {
        static constexpr MessageType type = MessageType::setState;
        using Reply = Done;
        std::int64_t instance = 0;
        Bytes state;
        std::int64_t number = 0;
        std::vector<std::int32_t> moved {};

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.state, self.number, self.moved);
        }
    };

    struct ParameterText
    {
        static constexpr MessageType type = MessageType::parameterText;
        std::int64_t instance = 0;
        std::int32_t parameter = 0;
        double value = 0.0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.parameter, self.value);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            juce::String text;

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.text);
            }
        };
    };

    struct ParameterValue
    {
        static constexpr MessageType type = MessageType::parameterValue;
        std::int64_t instance = 0;
        std::int32_t parameter = 0;
        juce::String text;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.parameter, self.text);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            double value = 0.0;

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.value);
            }
        };
    };

    struct Stats
    {
        static constexpr MessageType type = MessageType::stats;

        template <typename Self, typename Fields>
        static void fields (Self&, Fields&)
        {
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            double cpuSeconds = 0.0;
            std::int64_t memoryBytes = 0;

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.cpuSeconds, self.memoryBytes);
            }
        };
    };

    struct SetProgram
    {
        static constexpr MessageType type = MessageType::setProgram;
        using Reply = Done;
        std::int64_t instance = 0;
        std::int32_t program = 0;
        std::int64_t number = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.program, self.number);
        }
    };

    struct OpenEditor
    {
        static constexpr MessageType type = MessageType::openEditor;
        std::int64_t instance = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            bool ok = false;
            std::int32_t width = 0, height = 0; // once it was made
            bool isResizable = false;

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.ok);

                if (self.ok)
                    f (self.width, self.height, self.isResizable);
            }
        };
    };

    struct CloseEditor
    {
        static constexpr MessageType type = MessageType::closeEditor;
        using Reply = Done;
        std::int64_t instance = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance);
        }
    };

    struct Scan
    {
        static constexpr MessageType type = MessageType::scan;
        juce::String format; // its name
        juce::String file;   // or identifier

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.format, self.file);
        }

        struct Reply
        {
            static constexpr MessageType type = MessageType::reply;
            std::int32_t found = 0;                 // how many plug-ins the file holds
            std::vector<juce::String> descriptions; // the first maxScannedPlugins of them, each as JUCE's XML for it

            template <typename Self, typename Fields>
            static void fields (Self& self, Fields& f)
            {
                f (self.found, upTo<maxScannedPlugins> (self.descriptions));
            }
        };
    };

    struct PlayLive
    {
        static constexpr MessageType type = MessageType::playLive;
        using Reply = Done;
        std::int64_t instance = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance);
        }
    };

    //==============================================================================
    // The helper's answer to a request that didn't read whole, under its number, in place of its reply.
    struct Refused
    {
        static constexpr MessageType type = MessageType::refused;

        template <typename Self, typename Fields>
        static void fields (Self&, Fields&)
        {
        }
    };

    //==============================================================================
    // Phazite's notices.
    struct Quit
    {
        static constexpr MessageType type = MessageType::quit;

        template <typename Self, typename Fields>
        static void fields (Self&, Fields&)
        {
        }
    };

    // A value set by hand, with its number (SetState): what the plug-in told of the parameter before it is older, and goes. Of
    // a parameter that Phazite's engine moves, the plug-in isn't given it: its values come with the blocks.
    struct SetParameter
    {
        static constexpr MessageType type = MessageType::setParameter;
        std::int64_t instance = 0;
        std::int32_t parameter = 0;
        double value = 0.0;
        std::int64_t number = 0;
        bool isMoved = false;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.parameter, self.value, self.number, self.isMoved);
        }
    };

    struct PlaceEditor
    {
        static constexpr MessageType type = MessageType::placeEditor;
        std::int64_t instance = 0;
        std::int64_t window = 0; // a window of Phazite's, by its native handle; 0 to hide it
        std::int32_t x = 0, y = 0, width = 0, height = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.window, self.x, self.y, self.width, self.height);
        }
    };

    // A key that has a place (Windows) is matched by its place alone, else by its code.
    struct SetEditorKeys
    {
        static constexpr MessageType type = MessageType::setEditorKeys;
        std::int64_t instance = 0;
        bool getsEveryKey = false;
        std::vector<std::pair<std::int32_t, std::int32_t>> keys;   // each key's code and modifiers
        std::vector<std::pair<std::int32_t, std::int32_t>> places; // each place's scan code and modifiers (-1: it takes none)

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.getsEveryKey, self.keys, self.places);
        }
    };

    //==============================================================================
    // The helper's notices, each for an instance. What says a value or a program says the number of the state, the program or
    // the value set by hand that the helper had been given last as it told it (after; 0 for none); and a value and a change of
    // its settings, whether the plug-in made it itself or (isGiven) a state or a program that Phazite gave it did.
    struct ParameterChanged
    {
        static constexpr MessageType type = MessageType::parameterChanged;
        std::int64_t instance = 0;
        std::int32_t parameter = 0;
        double value = 0.0;
        std::int64_t after = 0;
        bool isGiven = false;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.parameter, self.value, self.after, self.isGiven);
        }
    };

    struct Gesture
    {
        static constexpr MessageType type = MessageType::gesture;
        std::int64_t instance = 0;
        std::int32_t parameter = 0;
        bool starting = false;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.parameter, self.starting);
        }
    };

    struct LatencyChanged
    {
        static constexpr MessageType type = MessageType::latencyChanged;
        std::int64_t instance = 0;
        std::int32_t samples = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.samples);
        }
    };

    struct StateChanged
    {
        static constexpr MessageType type = MessageType::stateChanged;
        std::int64_t instance = 0;
        std::int32_t program = 0;
        std::int64_t after = 0;
        bool isGiven = false;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.program, self.after, self.isGiven);
        }
    };

    struct ParametersChanged
    {
        static constexpr MessageType type = MessageType::parametersChanged;
        std::int64_t instance = 0;
        std::vector<ParameterInfo> parameters;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.parameters);
        }
    };

    struct EditorResized
    {
        static constexpr MessageType type = MessageType::editorResized;
        std::int64_t instance = 0;
        std::int32_t width = 0, height = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.width, self.height);
        }
    };

    struct EditorKey
    {
        static constexpr MessageType type = MessageType::editorKey;
        std::int64_t instance = 0;
        bool isDown = false;
        std::int32_t keyCode = 0, modifiers = 0; // JUCE's code and raw modifier flags
        std::int32_t scanCode = 0;               // its place (0 for none)

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.isDown, self.keyCode, self.modifiers, self.scanCode);
        }
    };

    struct ProgramPlayed
    {
        static constexpr MessageType type = MessageType::programPlayed;
        std::int64_t instance = 0;
        std::int32_t program = 0;
        std::vector<std::pair<std::int32_t, double>> values; // each parameter's value it set (index, value)
        std::int64_t after = 0;

        template <typename Self, typename Fields>
        static void fields (Self& self, Fields& f)
        {
            f (self.instance, self.program, self.values, self.after);
        }
    };
} // namespace messages

//==============================================================================
// Every message there is but the replies (each request's Reply), each MessageType's once: a test checks that, and the fuzz
// cases walk them all.
template <typename... Message>
struct MessageList
{
    template <typename Visit>
    static void forEach (Visit&& visit)
    {
        (visit (std::type_identity<Message> {}), ...);
    }
};

using AllMessages =
    MessageList<messages::Hello, messages::Heartbeat, messages::OpenInstance, messages::CloseInstance, messages::PrepareInstance,
                messages::GetState, messages::SetState, messages::ParameterText, messages::ParameterValue, messages::Stats,
                messages::SetProgram, messages::OpenEditor, messages::CloseEditor, messages::Scan, messages::PlayLive, messages::Refused,
                messages::Quit, messages::SetParameter, messages::PlaceEditor, messages::SetEditorKeys, messages::ParameterChanged,
                messages::Gesture, messages::LatencyChanged, messages::StateChanged, messages::ParametersChanged, messages::EditorResized,
                messages::EditorKey, messages::ProgramPlayed>;

// A request is a message with an answer.
template <typename Message>
inline constexpr bool isRequest = requires { typename Message::Reply; };

// What the helper tells unasked, each for an instance of its: as Phazite reads it (readHelperNotice()), none if it isn't
// one of these or didn't read whole.
using HelperNotice = std::variant<messages::ParameterChanged, messages::Gesture, messages::LatencyChanged, messages::StateChanged,
                                  messages::ParametersChanged, messages::EditorResized, messages::EditorKey, messages::ProgramPlayed>;

// Whether a type is one of the helper's notices: those numbered from parameterChanged up to the answers (Messages.h).
constexpr bool isHelperNotice (MessageType type) noexcept
{
    return type >= MessageType::parameterChanged && type < MessageType::reply;
}

namespace wire
{
    template <typename Message, typename Variant>
    inline constexpr bool isAlternative = false;

    template <typename Message, typename... Alternative>
    inline constexpr bool isAlternative<Message, std::variant<Alternative...>> = (std::is_same_v<Message, Alternative> || ...);

    template <typename... Message>
    constexpr bool areNoticesAlternatives (MessageList<Message...>) noexcept
    {
        return ((isHelperNotice (Message::type) == isAlternative<Message, HelperNotice>) && ...);
    }
} // namespace wire

// Every one of the helper's notices is one Phazite reads, and no other: a notice added to AllMessages alone would compile
// and be dropped as it comes.
static_assert (wire::areNoticesAlternatives (AllMessages {}),
               "HelperNotice holds each of the helper's notices in AllMessages, and no other");

//==============================================================================
namespace wire
{
    template <typename T>
    inline constexpr bool isPair = false;

    template <typename A, typename B>
    inline constexpr bool isPair<std::pair<A, B>> = true;

    template <typename T>
    inline constexpr bool isList = false;

    template <typename T>
    inline constexpr bool isList<std::vector<T>> = true;

    template <typename T>
    inline constexpr bool isNumber =
        std::is_same_v<T, std::int32_t> || std::is_same_v<T, std::int64_t> || std::is_same_v<T, double> || std::is_same_v<T, bool>;

    template <typename T>
    inline constexpr bool isPrimitive = isNumber<T> || std::is_same_v<T, juce::String> || std::is_same_v<T, juce::MemoryBlock>;

    template <typename T>
    inline constexpr bool isPluginInfo = std::is_same_v<T, PluginInfo> || std::is_same_v<T, std::vector<ParameterInfo>>;

    template <typename T>
    inline constexpr bool isUpTo = false;

    template <size_t Most, typename List>
    inline constexpr bool isUpTo<UpTo<Most, List>> = true;

    template <typename T>
    inline constexpr size_t mostOf = 0;

    template <size_t Most, typename List>
    inline constexpr size_t mostOf<UpTo<Most, List>> = Most;

    struct Ignore
    {
        template <typename... T>
        void operator() (T&&...)
        {
        }
    };

    template <typename T>
    concept Record = requires (T& self, Ignore& f) { T::fields (self, f); };

    template <typename T>
    inline constexpr bool alwaysFalse = false;

    // The fewest bytes an item of a list takes, which a list's count is held to.
    template <typename T>
    constexpr juce::int64 getSmallestSize()
    {
        if constexpr (std::is_same_v<T, std::int32_t>)
            return 4;
        else if constexpr (std::is_same_v<T, std::int64_t> || std::is_same_v<T, double>)
            return 8;
        else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, juce::String>)
            return 1; // a text: its end alone
        else if constexpr (isPair<T>)
            return getSmallestSize<typename T::first_type>() + getSmallestSize<typename T::second_type>();
        else
            static_assert (alwaysFalse<T>, "a list's items are numbers, texts or pairs of them");
    }

    class FieldWriter
    {
    public:
        explicit FieldWriter (MessageWriter& writer) noexcept
            : out (writer)
        {
        }

        template <typename... T>
        void operator() (const T&... fields)
        {
            (write (fields), ...);
        }

    private:
        MessageWriter& out;

        template <typename T>
        void write (const T& field)
        {
            if constexpr (isPrimitive<T>)
            {
                out.add (field);
            }
            else if constexpr (std::is_same_v<T, Bytes>)
            {
                out.add (field.get());
            }
            else if constexpr (isPluginInfo<T>)
            {
                sandbox::write (out, field);
            }
            else if constexpr (isUpTo<T>)
            {
                jassert (field.list.size() <= mostOf<T>); // its sender keeps to it, or its message is refused
                write (field.list);
            }
            else if constexpr (isPair<T>)
            {
                write (field.first);
                write (field.second);
            }
            else if constexpr (isList<T>)
            {
                out.add ((std::int32_t) field.size());

                for (const auto& item : field)
                    write (item);
            }
            else if constexpr (Record<T>)
            {
                T::fields (field, *this);
            }
            else
            {
                static_assert (alwaysFalse<T>, "not a kind of field");
            }
        }
    };

    class FieldReader
    {
    public:
        explicit FieldReader (MessageReader& reader) noexcept
            : in (reader)
        {
        }

        template <typename... T>
        void operator() (T&&... fields) // a field, or what upTo() makes of one
        {
            (read (fields), ...);
        }

    private:
        MessageReader& in;

        // Room made only for what the bytes left could hold (MessageReader::readCount()), and no more than most items.
        template <typename Item>
        void readList (std::vector<Item>& items, size_t most)
        {
            const auto count = in.readCount (getSmallestSize<Item>());

            if (count > most)
                return in.fail();

            items.resize (count);

            for (auto& item : items)
                read (item);
        }

        template <typename T>
        void read (T& field)
        {
            if constexpr (std::is_same_v<T, std::int32_t>)
            {
                field = in.readInt();
            }
            else if constexpr (std::is_same_v<T, std::int64_t>)
            {
                field = in.readInt64();
            }
            else if constexpr (std::is_same_v<T, double>)
            {
                field = in.readDouble();
            }
            else if constexpr (std::is_same_v<T, bool>)
            {
                field = in.readBool();
            }
            else if constexpr (std::is_same_v<T, juce::String>)
            {
                field = in.readString();
            }
            else if constexpr (std::is_same_v<T, juce::MemoryBlock>)
            {
                field = in.readBlock();
            }
            else if constexpr (std::is_same_v<T, Bytes>)
            {
                field = Bytes (in.readBlock());
            }
            else if constexpr (std::is_same_v<T, PluginInfo>)
            {
                field = readPluginInfo (in);
            }
            else if constexpr (std::is_same_v<T, std::vector<ParameterInfo>>)
            {
                field = readParameters (in);
            }
            else if constexpr (isPair<T>)
            {
                read (field.first);
                read (field.second);
            }
            else if constexpr (isUpTo<T>)
            {
                readList (field.list, mostOf<T>);
            }
            else if constexpr (isList<T>)
            {
                readList (field, std::numeric_limits<size_t>::max());
            }
            else if constexpr (Record<T>)
            {
                T::fields (field, *this);
            }
            else
            {
                static_assert (alwaysFalse<T>, "not a kind of field");
            }
        }
    };
} // namespace wire

// A message as its bytes, with the number of the request it asks or answers (0 for a notice).
template <typename Message>
juce::MemoryBlock encode (const Message& message, std::int64_t request = 0)
{
    MessageWriter out (Message::type, request);
    wire::FieldWriter writer (out);
    Message::fields (message, writer);
    return out.take();
}

// A message read from what is left of one whose type and request were read; none if it is of another type, its fields
// ran out, or bytes are left past them.
template <typename Message>
std::optional<Message> decode (MessageReader& in)
{
    if (in.hasFailed() || in.getType() != Message::type)
        return {};

    Message message;
    wire::FieldReader reader (in);
    Message::fields (message, reader);

    if (! in.isWhole())
        return {};

    return message;
}

template <typename Message>
std::optional<Message> decode (const juce::MemoryBlock& bytes)
{
    MessageReader in (bytes);
    return decode<Message> (in);
}

namespace wire
{
    template <typename... Notice>
    std::optional<std::variant<Notice...>> decodeOneOf (MessageReader& in, std::type_identity<std::variant<Notice...>>)
    {
        std::optional<std::variant<Notice...>> decoded;

        const auto tryAs = [&in, &decoded] (auto as)
        {
            using Message = typename decltype (as)::type;

            if (in.getType() == Message::type)
                if (auto message = decode<Message> (in))
                    decoded.emplace (std::move (*message));
        };

        (tryAs (std::type_identity<Notice> {}), ...);
        return decoded;
    }
} // namespace wire

inline std::optional<HelperNotice> readHelperNotice (MessageReader& in)
{
    return wire::decodeOneOf (in, std::type_identity<HelperNotice> {});
}

inline std::optional<HelperNotice> readHelperNotice (const juce::MemoryBlock& bytes)
{
    MessageReader in (bytes);
    return readHelperNotice (in);
}

// The instance a helper's notice is for.
inline std::int64_t getNoticeInstance (const HelperNotice& notice)
{
    return std::visit ([] (const auto& told) { return told.instance; }, notice);
}
} // namespace phazite::sandbox
