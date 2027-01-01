// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in hosted in a helper: the instance JUCE's format loaded, prepared for its channel's blocks with its main
// buses in stereo and a stereo sidechain where it has one, and the thread that plays them, which waits on the channel's
// bell, plays the block in place and rings Phazite back. A block's parameter changes play at their samples: the block
// is played in pieces between them. The plug-in's playhead is the song's place in the block. A live block that comes while
// the helper's message thread sets the plug-in (a state, a program, the switch to or from playing offline, each under the
// plug-in's callback lock) waits for it half its own length at most, spinning (a quick preset is set within that, and the
// block plays), then is answered as one the plug-in didn't play (BlockInfo::played), rather than kept until that is done: a sampler that reads its library as it is given a state may take longer than a hang, and Phazite plays such
// a block as a late one, its notes and changes going with the next; a render's block waits for the plug-in. What the
// plug-in changes itself (its parameters from its window, and the gestures around them, its latency, its state, its list
// of parameters) is kept for the message thread to tell Phazite (takeNotices()), never told from the thread that changed
// it, which may be its audio thread; but not what it says of a parameter that can't be automated as it plays a block (a
// VST3's output to the host, which JUCE's VST3 host tells as a change of the parameter: a gain-reduction meter's, which the
// user can't set, and which would make the song read as changed for as long as it moved). The audio thread is in MMCSS's Pro Audio task, as Phazite's own are
// (devices/core/AudioThreads.h), and rounds denormal numbers to zero, as a plug-in's host does. It keeps which notes it
// gave the plug-in that haven't ended, and ends each with a note-off of its own where every note is to end (all notes off
// or all sound off, as playback stops or jumps, and a reset): a plug-in needn't take those controllers (JUCE's VST3 host
// hands one on only to a plug-in that maps it to a parameter), and a note-off it always takes. A render's blocks say so,
// and the plug-in is told that it plays offline before it plays the first (JUCE's setNonRealtime(), which a VST3 has as
// its process mode), and that it plays live again as Phazite gives it back from the render (playLive()), or failing that
// once live blocks come; told on the message thread, as JUCE's VST3 host prepares a plug-in only there.
#pragma once

#include "sandbox/core/BlockChannel.h"
#include "sandbox/core/PluginInfo.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::host
{
class Instance final : private juce::Thread,
                       private juce::AudioProcessorListener,
                       private juce::AudioProcessorParameter::Listener
{
public:
    // The plug-in, prepared at the sample rate for the channel's longest block; its thread starts at once.
    Instance (std::int64_t id, std::unique_ptr<juce::AudioPluginInstance>, std::unique_ptr<sandbox::BlockChannel>, double sampleRate);
    ~Instance() override;

    std::int64_t getID() const noexcept { return id; }
    juce::AudioPluginInstance& getPlugin() noexcept { return *plugin; }
    sandbox::PluginInfo describe() const;

    // On the message thread. Its state: a VST3's as its format's own preset file (.vstpreset: sandbox/core/Vst3State.h),
    // which projects keep and other hosts and DAWproject read, rather than JUCE's wrapper of the same streams, where it gave
    // its processor's part, which that file requires (JUCE's wrapper of its controller's part alone otherwise); another
    // format's as JUCE gives it.
    void prepare (std::unique_ptr<sandbox::BlockChannel>, double sampleRate); // a new channel, for another rate or size
    juce::MemoryBlock getState();
    void playLive(); // a render has given it back: told now that it plays live again
    juce::String getParameterText (int index, float value) const;
    float getParameterValue (int index, const juce::String& text) const; // as the plug-in reads text ("-6 dB"), from 0 to 1

    // On the message thread: a state, a program and a value set by hand, each with its number (sandbox/core/Protocol.h:
    // SetState). What the state set of the parameters that Phazite's engine moves is told whatever the plug-in tells; and
    // a value set by hand of one of those isn't given to the plug-in, but what the plug-in told of it before is older, and
    // goes untold.
    void setState (const juce::MemoryBlock&, std::int64_t number, const std::vector<std::int32_t>& moved);
    void setProgram (int index, std::int64_t number);
    void setParameter (int index, float value, std::int64_t number, bool isMoved);

    // What the plug-in changed itself since the last call, as notices to Phazite (sandbox/core/Protocol.h), each as its
    // bytes (on the message thread); and the plug-in told whether it plays offline, where the blocks it was handed since say
    // otherwise.
    using Send = std::function<void (const juce::MemoryBlock&)>;
    void takeNotices (const Send&);

private:
    class PlayHead;

    const std::int64_t id;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<sandbox::BlockChannel> channel;
    std::unique_ptr<PlayHead> playHead;
    double rate = 44100.0;
    int numPluginChannels = 0, sidechainChannel = -1; // where the sidechain bus's channels are in the plug-in's buffer
    bool monoIn = false, monoOut = false;             // its main buses, where it would take neither in stereo
    juce::AudioBuffer<float> extra;                   // channels the plug-in has beyond the channel's: made once, as prepared
    juce::MidiBuffer midi;                            // a piece's MIDI, its room made once
    juce::Array<juce::AudioProcessorParameter*> parameters;
    std::vector<bool> automatable; // each parameter's, as the plug-in said as it opened: read on the audio thread, never written

    // The audio thread's: the notes given to the plug-in that haven't ended, on each MIDI channel; and whether they all end
    // as the block starts, for its reset.
    std::array<std::bitset<128>, 16> notesOn;
    bool endsNotes = false;

    // What the plug-in changed, for takeNotices(): each parameter's last value, whether a state or a program that Phazite
    // gave set it (told there and then, as the message thread gives it: isBeingGiven()), and whether it changed; its gestures
    // in the order they came, and whether its latency or its parameters changed. And the number of the state, the program or
    // the value set by hand it was given last (message thread).
    std::unique_ptr<std::atomic<float>[]> changedValues;
    std::unique_ptr<std::atomic<bool>[]> changedAsGiven, changed;
    std::atomic<bool> givingSettings { false };
    bool isBeingGiven() const noexcept; // whether this thread is giving it a state or a program
    std::int64_t lastGiven = 0;
    void noteChange (int index, float value, bool isGiven) noexcept;
    juce::CriticalSection gestureLock;
    std::vector<std::pair<int, bool>> gestures;
    std::atomic<bool> latencyChanged { false }, parametersChanged { false };

    // What it said of its settings, for takeNotices(): that they changed, and that its program may have (with what else it
    // said: a program change by MIDI or in its window, or a VST3's restart); each by itself, or as it was given a state or a
    // program. Bits of one number, so that a look takes them all at once and one said meanwhile waits for the next.
    static constexpr int settingsChanged = 1, settingsChangedAsGiven = 2, programMayHaveChanged = 4, programMayHaveChangedAsGiven = 8;
    std::atomic<int> saidOfSettings { 0 };
    int toldProgram = 0; // the program Phazite was last told it is on, or set it to (message thread)

    // The program a program change in the MIDI Phazite handed it asked for last, the latest winning (the audio thread's to
    // leave; -1 for none), which the message thread sets at its next tick, as the song's own choice, as Phazite's
    // setProgram() is: JUCE's VST3 host hands a VST3 a MIDI program change only as a legacy MIDI event, which few read, and a
    // VST3's programs are a parameter of its own. While the message thread sets it, what the plug-in tells of its
    // parameters there and then is the program's doing, not a change of its own (settingProgramPlayed). JUCE workaround W60
    // (docs/juce-workarounds.md).
    // It is left with a number of its own above the program's 7 bits (askForProgram()), which the message thread leaves in
    // programSetFor once it has set it, for a render's block that waits for that.
    std::atomic<int> programPlayed { -1 };
    std::atomic<bool> settingProgramPlayed { false };
    std::atomic<int> programSetFor { 0 };
    int programTicket = 0; // the audio thread's: the number the program asked for last was left with
    // What the plug-in told of its parameters there and then (message thread), which Phazite is told with the program, as
    // the song's own values.
    std::vector<std::pair<int, float>> programValues;
    static constexpr int maximumProgramTicket = 1 << 20;
    void setProgramPlayed (int index, const Send&);
    int findProgramChange() const noexcept;   // the program the block's last program change asks for, or -1
    int askForProgram (int program) noexcept; // left for the message thread; gives the number it was left with

    // Whether the blocks Phazite hands it now are a render's (the audio thread's to say), and whether the plug-in has been
    // told that it plays offline (the message thread's to tell it: setOffline()).
    std::atomic<bool> offlineWanted { false }, offline { false };

    // A VST3's class ID, as its own preset file writes it, which its state's preset file is written with; none for
    // another format.
    juce::String vst3ClassID;

    void start (std::unique_ptr<sandbox::BlockChannel>, double sampleRate);
    void stop();
    void setOffline (bool); // message thread, no block playing
    void tellOffline();     // message thread: setOffline() where offlineWanted says otherwise than it was told
    void run() override;
    bool takeLockWithin (const juce::CriticalSection&, int numSamples) const noexcept; // entered, within half a block
    void play (bool rendering) noexcept;                                               // the block, a render's or not as run() found it
    void playPiece (int start, int numSamples, bool rendering) noexcept;
    void endNotes (int midiChannel, int sample) noexcept; // a note-off into the piece's MIDI for each of a channel's notes

    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override;
    void parameterValueChanged (int index, float value) override;
    void parameterGestureChanged (int index, bool starting) override;
};

// Gives a plug-in a state as Phazite keeps it: a VST3's preset file as the same streams in JUCE's wrapper (which sets its
// parameters' values again too, as a preset file set through JUCE's VST3 client doesn't), and JUCE's wrapper written again as
// JUCE writes it, or nothing for a VST3 where neither is there (sandbox::getVst3StateToGive()); a state of any other format
// as it is. On the message thread, not while a block plays. JUCE workaround W4 (docs/juce-workarounds.md), and JUCE
// workaround W71 (docs/juce-workarounds.md).
void setPluginState (juce::AudioPluginInstance&, const juce::MemoryBlock&);

// What setPluginState() gives a plug-in of a state, read without touching the plug-in (any thread, no lock held): none
// where nothing is given.
std::optional<juce::MemoryBlock> getStateToGive (const juce::AudioPluginInstance&, const juce::MemoryBlock&);
} // namespace phazite::host
