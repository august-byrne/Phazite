// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in instance in a helper, as Phazite holds it: the channel Phazite made for its blocks, the helper's instance
// on it, opened from the plug-in's description and state and closed as it goes, what it is (PluginInfo.h), and what
// Phazite asks of it besides blocks: its state, its program, a value set by hand, how it writes a value, another
// channel for another sample rate, its editor. What the plug-in changes itself comes as the helper's notices for it,
// which the helper's owner hands it by its ID (handleNotice()), and it to its listener, on the pipe's thread.
#pragma once

#include "Helper.h"
#include "sandbox/core/BlockChannel.h"
#include "sandbox/core/PluginInfo.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::sandbox
{
class RemoteInstance final
{
public:
    // A parameter's value as the helper told it: one the plug-in set itself, or (isGiven) one that a state or a program
    // Phazite gave it set; and the count of what the helper had been given by then (countGiven()).
    struct ToldValue
    {
        int index = 0;
        float value = 0.0f;
        std::int64_t after = 0;
        bool isGiven = false;
    };

    struct Listener
    {
        virtual ~Listener() = default;

        virtual void parameterChanged (const ToldValue&) = 0;
        virtual void gestureChanged (int index, bool starting) = 0;
        virtual void latencyChanged (int samples) = 0;

        // Something of its settings changed that its values don't say: by itself, or (isGiven) as it took a state or a program
        // that Phazite gave it; and the count of what the helper had been given by then (countGiven()).
        virtual void stateChanged (std::int64_t after, bool isGiven) = 0;
        virtual void parametersChanged (const std::vector<ParameterInfo>&) = 0;
        virtual void editorResized (int width, int height) = 0;
        virtual void editorKey (bool isDown, int keyCode, int modifiers, int scanCode) = 0;

        // A program the song's MIDI set, and with it what else that changes of the plug-in; then each parameter's value that it
        // set: the song's, no change of the plug-in's own.
        virtual void programPlayed() {}
        virtual void parameterSetByProgram (const ToldValue&) {}

        // Its program changed otherwise than by the song's MIDI (in its own window, or with a state of its own), as the
        // helper told its settings changed with another program than the last it told or was set to: before stateChanged().
        // A program the song's MIDI set comes as the song's (parameterSetByProgram()), never as this.
        virtual void programChanged() {}
    };

    // Opened in the helper, from the plug-in's description (JUCE's XML for it) and state (empty for its own defaults), at
    // the sample rate for the channel's limits; nullptr, with why, if it wasn't: in words, and, where asked, of which kind
    // (its channel wasn't made, its helper didn't answer in time or went, or its helper refused it, which it says why).
    enum class Unopened
    {
        channelNotMade,
        tookTooLong,
        helperGone,
        refused
    };

    static std::unique_ptr<RemoteInstance> open (Helper&, const juce::String& descriptionXml, const juce::MemoryBlock& state,
                                                 double sampleRate, const BlockChannel::Limits&, juce::String& error,
                                                 int timeoutMilliseconds, Unopened* why = nullptr);
    ~RemoteInstance();

    std::int64_t getID() const noexcept { return id; }
    const PluginInfo& getInfo() const noexcept { return info; } // as it opened
    Helper& getHelper() noexcept { return helper; }

    // Its latency now: as it opened, then as the helper last told (any thread).
    int getLatencySamples() const noexcept { return latency.load (std::memory_order_relaxed); }

    // The channel its blocks go through; another after prepare(), which only the engine's preparing calls, while no block
    // plays.
    BlockChannel& getChannel() noexcept { return *channel; }
    bool prepare (double sampleRate, const BlockChannel::Limits&, int timeoutMilliseconds);

    // The same asked for without waiting (nullptr if the channel couldn't be made); then, once its reply is done (or never
    // to be: the helper went, or the asker gives up), the new channel taken in, if the helper opened it: false if it didn't,
    // and the old one stays. Only the engine's preparing calls them, while no block plays as the channel changes.
    struct Preparing
    {
        Answer<messages::PrepareInstance> reply;
        std::unique_ptr<BlockChannel> channel;
        double sampleRate = 0.0;
    };

    std::unique_ptr<Preparing> askToPrepare (double sampleRate, const BlockChannel::Limits&);
    bool finishPreparing (Preparing&);
    double getSampleRate() const noexcept { return channelRate; } // its channel's: as it opened, or was last prepared

    // Its state, as the plug-in keeps its settings (a VST3's as its format's preset file, which other hosts read:
    // sandbox/core/Vst3State.h), within the time, for the tests; none if it didn't come. Given one, or a program (below),
    // within the time, or without waiting (askToSetState(), askToSetProgram()), the answer done once the plug-in has taken
    // it, which holds off the helper's hang while it is kept (Helper::send()): the helper takes what it is asked in turn, so
    // that what is asked after has its answer after. What a state given without waiting sets of the parameters moved (by
    // their places), those that Phazite's engine moves, the helper tells whatever the plug-in tells.
    std::optional<juce::MemoryBlock> getState (int timeoutMilliseconds);
    bool setState (const juce::MemoryBlock&, int timeoutMilliseconds);
    Answer<messages::SetState> askToSetState (const juce::MemoryBlock&, const std::vector<int>& moved = {});

    // Its state asked for without waiting (Helper::send()), and read from the answer once it is done: none if none came.
    Answer<messages::GetState> askState();
    static std::optional<juce::MemoryBlock> readState (const Answer<messages::GetState>&);

    // Its program (one of getInfo().programs): as it opened, then as it was last set or the helper last told (any thread):
    // what the helper told of it before it had the one set last is older, and isn't taken.
    int getProgram() const noexcept { return program.load (std::memory_order_relaxed); }
    bool setProgram (int index, int timeoutMilliseconds);
    Answer<messages::SetProgram> askToSetProgram (int index);

    // Its editor, a window of the helper's (getInfo().hasEditor): asked to be made without waiting (known bug 166), then read
    // from the answer once it is done, with its size (each side as keepEditorSide() keeps it) and whether it can be resized,
    // or none; shown in a window of Phazite's (by its native handle) at a place in its pixels, or hidden with no window (no
    // waiting); and closed, without waiting, or asked to close with its answer to come once the helper has closed it (what a
    // window that holds the helper's waits for, a little at a time, before it goes). And the keys Phazite takes over it, by
    // their codes and modifiers (JUCE's), and by their places (scan codes) and modifiers, which the helper matches a key by
    // where it can tell its place, whatever its own layout; it hands them back as the listener's editorKey(), with the
    // place's scan code where it has one (0 for none), unless the plug-in gets
    // every key.
    struct EditorSize
    {
        int width = 0, height = 0;
        bool isResizable = false;
    };

    Answer<messages::OpenEditor> askToOpenEditor();
    static std::optional<EditorSize> readEditor (const Answer<messages::OpenEditor>&);
    void placeEditor (std::int64_t window, int x, int y, int width, int height);
    void closeEditor();
    Answer<messages::CloseEditor> askToCloseEditor();
    void setEditorKeys (bool getsEveryKey, const std::vector<std::pair<int, int>>& keys, const std::vector<std::pair<int, int>>& places);

    // Told that a render has given it back: it plays live from now on. Phazite waits for nothing; the answer comes once the
    // helper has told all that the plug-in changed itself until then.
    Answer<messages::PlayLive> askToPlayLive();

    // A value set by hand, from 0 to 1 (Phazite doesn't wait for it), which the plug-in isn't given of a parameter that
    // Phazite's engine moves (isMoved), whose values go with the blocks; and how many states, programs and values set by hand
    // it was given so far: what the helper told before it had one of them has a lower count (ToldValue). Message thread.
    void setParameter (int index, float value, bool isMoved = false);
    std::int64_t countGiven() const noexcept { return numGiven; }

    // How the plug-in writes a value of a parameter (a text of maxTextLength characters at most), and the value it reads text
    // as ("-6 dB"), from 0 to 1 (none for what is no number): each asked without waiting (known bug 166), and read from its
    // answer once it is done (none if none came); or, for the tests, within the time.
    Answer<messages::ParameterText> askParameterText (int index, float value);
    Answer<messages::ParameterValue> askParameterValue (int index, const juce::String& text);
    static std::optional<juce::String> readParameterText (const Answer<messages::ParameterText>&);
    static std::optional<float> readParameterValue (const Answer<messages::ParameterValue>&);
    std::optional<juce::String> getParameterText (int index, float value, int timeoutMilliseconds);
    std::optional<float> getParameterValue (int index, const juce::String& text, int timeoutMilliseconds);

    // Its listener (nullptr for none), set before it can tell anything.
    void setListener (Listener* newListener) noexcept { listener = newListener; }

    // One of the helper's notices for it (getNoticeInstance()): on the pipe's thread. Each field checked as it comes
    // (PluginInfo.h; known bug 181): a value that is no number is no change, and a size, a key's modifiers, a latency or a
    // program (one of its programs: keepProgram()) is kept within what it can be.
    void handleNotice (const HelperNotice&);

    RemoteInstance (const RemoteInstance&) = delete;
    RemoteInstance& operator= (const RemoteInstance&) = delete;

private:
    RemoteInstance (Helper&, std::int64_t id, std::unique_ptr<BlockChannel>);

    Helper& helper;
    const std::int64_t id;
    std::unique_ptr<BlockChannel> channel;
    double channelRate = 0.0;
    PluginInfo info;
    std::atomic<int> latency { 0 }, program { 0 };
    std::int64_t numGiven = 0; // countGiven()

    // The program changed under the lock, with the number of the one set last (0 for none): set on the thread that asks,
    // taken in as the helper told it, on the pipe's (whether it is another now).
    juce::CriticalSection programLock;
    std::int64_t programNumber = 0;
    bool takeProgram (int told, std::int64_t after);
    std::atomic<Listener*> listener { nullptr };
};
} // namespace phazite::sandbox
