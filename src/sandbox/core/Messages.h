// SPDX-License-Identifier: AGPL-3.0-or-later
// The control channel between Phazite and a helper, over JUCE's child-process pipe: each message is its type, the
// number of the request it asks or answers (0 for a notice), and its fields one after another, each written and read as
// one of a few kinds (MessageWriter, MessageReader). Which fields each message has, in what order, is said once, by its
// struct (Protocol.h). Nothing on it is real-time: a block goes through its instance's channel (BlockChannel.h).
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>

namespace phazite::sandbox
{
// The program's argument that names the pipe it connects to ("--PhaziteSandbox:<pipe>"); the one that hands it a file
// descriptor of Phazite's to write its errors to, in a build with a sanitizer on Linux and macOS
// ("--PhaziteSandboxErrors:<descriptor>": sandbox/client/Helper.cpp); and the messages' version, which both sides must
// have: raised whenever a byte on the wire changes.
inline constexpr const char* helperProcessID = "PhaziteSandbox";
inline constexpr const char* helperErrorsID = "PhaziteSandboxErrors";
inline constexpr std::int32_t protocolVersion = 14;

// Each message's fields are its struct's (Protocol.h).
enum class MessageType : std::int32_t
{
    // Phazite's requests, each answered by a reply with its number.
    hello = 1,       // that both sides speak this version; the helper's process ID
    heartbeat,       // whether the helper's message thread answers
    openInstance,    // a plug-in opened on a channel Phazite made, from its description and state, and what it is (PluginInfo.h)
    closeInstance,   // an instance closed
    prepareInstance, // an instance moved to a new channel, for another sample rate or block size
    getState,        // an instance's state: a VST3's as its format's preset file (Vst3State.h), another's as JUCE gives it
    setState,        // an instance given a state (answered once it took it)
    parameterText,   // how the plug-in writes a value of a parameter
    parameterValue,  // the value, from 0 to 1, that the plug-in reads a text as ("-6 dB")
    stats,           // the helper's CPU seconds and its memory in bytes
    setProgram,      // an instance set to a program (answered once it has it)
    openEditor,      // the plug-in's editor made, not shown, and its size
    closeEditor,     // the plug-in's editor closed (answered once it has gone)
    scan,            // a plug-in scan of a file (or identifier), which loads the plug-in's code in the helper
    playLive,        // a render has given the instance back, and it plays live from now on, as the helper tells the plug-in
                     // (answered once the helper has told all that the plug-in changed itself until then)

    // Phazite's notices.
    quit = 50,     // the helper ends
    setParameter,  // a value set by hand
    placeEditor,   // the editor shown in a window of Phazite's, at a place in its pixels (as the screen counts them), or hidden
    setEditorKeys, // the keys Phazite takes over the plug-in's editor, by their codes and places (scan codes)

    // The helper's notices, numbered from here to the answers (Protocol.h: isHelperNotice()).
    parameterChanged = 70, // the plug-in changed a value itself (its window, a program of its own)
    gesture,               // a control of the plug-in's window grabbed or let go
    latencyChanged,        // the plug-in's latency changed
    stateChanged,          // something besides its parameters changed in it (its program, perhaps)
    parametersChanged,     // the list of its parameters changed
    editorResized,         // the plug-in resized its editor itself
    editorKey,             // a key Phazite takes, in the editor
    programPlayed,         // the song's MIDI set its program (the song's choice, not the plug-in's), and the values that set

    // The helper's answers.
    reply = 100, // an answer: its fields are its request's Reply's
    refused      // no answer: the request didn't read whole (its sender takes it as failed at once)
};

class MessageWriter
{
public:
    MessageWriter (MessageType, std::int64_t request);

    MessageWriter& add (std::int32_t);
    MessageWriter& add (std::int64_t);
    MessageWriter& add (double);
    MessageWriter& add (bool);
    MessageWriter& add (const juce::String&);
    MessageWriter& add (const juce::MemoryBlock&);

    // The message, moved out (the writer is done with then).
    juce::MemoryBlock take();

private:
    juce::MemoryBlock bytes; // room for them, growing as they come, of which so many are written
    size_t numWritten = 0;

    void append (const void*, size_t);
};

class MessageReader
{
public:
    explicit MessageReader (const juce::MemoryBlock&);

    MessageType getType() const noexcept { return type; }
    std::int64_t getRequest() const noexcept { return request; }

    // Each field in turn, never read outside the block: one that isn't all there (a text without its end, a block or a
    // number cut short) reads as empty and marks the message failed, which decode() (Protocol.h) refuses whole, as it does
    // one with bytes left past its fields.
    std::int32_t readInt();
    std::int64_t readInt64();
    double readDouble();
    bool readBool();
    juce::String readString();
    juce::MemoryBlock readBlock();

    // A count of what follows (a list's items), each of smallestItem bytes at least: one for more than what is left could
    // hold, or less than none, fails the message and reads as 0, so that a reader never makes room for more than came.
    size_t readCount (juce::int64 smallestItem);

    bool hasFailed() const noexcept { return failed; }
    void fail() noexcept { failed = true; } // a field read whole, but past what it may hold (a list longer than its greatest)
    bool isWhole() { return ! failed && in.getNumBytesRemaining() == 0; } // read to its end, and no further

private:
    juce::MemoryInputStream in;
    MessageType type = MessageType::reply;
    std::int64_t request = 0;
    bool failed = false;

    bool has (juce::int64 numBytes); // so many bytes left; failed if not
};
} // namespace phazite::sandbox
