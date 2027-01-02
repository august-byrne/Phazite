// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestPlugins.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>

// Whether this is a Linux build with AddressSanitizer or ThreadSanitizer (crashNow()).
#if defined(__has_feature)
 #if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
  #define PHAZITE_TEST_ENDS_ITSELF 1
 #endif
#endif
#if ! defined(PHAZITE_TEST_ENDS_ITSELF) && (defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__))
 #define PHAZITE_TEST_ENDS_ITSELF 1
#endif
#if ! defined(PHAZITE_TEST_ENDS_ITSELF) || JUCE_WINDOWS
 #undef PHAZITE_TEST_ENDS_ITSELF
 #define PHAZITE_TEST_ENDS_ITSELF 0
#endif

namespace phazite::test
{
namespace
{
    using Kind = TestPlugins::Kind;

    // As a plug-in that crashes does: an access to memory that isn't there. In a Linux build with a sanitizer the helper
    // ends itself instead, as abruptly: a sanitizer reports that access, the helper's reports reach the test's output
    // (src/sandbox/client/Helper.cpp), and CI takes any report there for a fault (tools/ci-sanitizer-reports.sh).
    void crashNow()
    {
#if PHAZITE_TEST_ENDS_ITSELF
        std::abort();
#else
        volatile int* nowhere = nullptr;
        *nowhere = 1;
#endif
    }

    // A parameter as a plug-in format hosts one (a VST3's): with the plug-in's own ID for it.
    class StandInParameter final : public juce::HostedAudioProcessorParameter
    {
    public:
        StandInParameter (juce::String ownID, juce::String parameterName, float defaultValue, juce::String parameterLabel = {})
            : id (std::move (ownID)),
              name (std::move (parameterName)),
              label (std::move (parameterLabel)),
              initial (defaultValue),
              value (defaultValue)
        {
        }

        juce::String getParameterID() const override { return id; }
        float getValue() const override { return value.load(); }

        void setValue (float newValue) override
        {
            value = newValue;

            if (whenSet != nullptr)
                whenSet (newValue);
        }

        std::function<void (float)> whenSet;                // what a stand-in does as it is set
        std::function<void()> beforeText;                   // and before it writes or reads a value's text
        std::function<juce::String (float)> textOf;         // its own text for a value, in place of a percentage
        std::function<float (const juce::String&)> valueOf; // and its own reading of one
        float getDefaultValue() const override { return initial; }
        juce::String getName (int maximumLength) const override { return name.substring (0, maximumLength); }
        juce::String getLabel() const override { return label; }
        bool isAutomatable() const override { return automatable; }
        bool automatable = true; // as it is added: false for one the user can't set (a meter)

        // As it is added: a switch, on or off, as a plug-in says of one (a VST3's of one step, which JUCE's host tells as
        // two).
        bool isDiscrete() const override { return isSwitch; }
        int getNumSteps() const override { return isSwitch ? 2 : juce::AudioProcessorParameter::getNumSteps(); }
        bool isBoolean() const override { return isSwitch; }
        bool isSwitch = false;

        juce::String getText (float v, int) const override
        {
            if (beforeText != nullptr)
                beforeText();

            return textOf != nullptr ? textOf (v) : juce::String (juce::roundToInt (v * 100.0f)) + " %";
        }

        float getValueForText (const juce::String& text) const override
        {
            if (beforeText != nullptr)
                beforeText();

            return valueOf != nullptr ? valueOf (text) : text.getFloatValue() / 100.0f;
        }

    private:
        const juce::String id, name, label;
        const float initial;
        std::atomic<float> value;
    };

    // What every stand-in has: its description, a generic editor, one program, and its parameters' values as its state,
    // in their order.
    class StandIn : public juce::AudioPluginInstance
    {
    public:
        StandIn (Kind k, const BusesProperties& buses)
            : juce::AudioPluginInstance (buses),
              kind (k)
        {
        }

        void fillInPluginDescription (juce::PluginDescription& description) const override
        {
            description = TestPlugins::getDescription (kind);
        }

        const juce::String getName() const override { return TestPlugins::getDescription (kind).name; }

        void prepareToPlay (double, int) override {}
        void releaseResources() override {}

        using juce::AudioProcessor::processBlock;

        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override
        {
            return kind == Kind::synth || kind == Kind::synthWithInput || kind == Kind::midiLog || kind == Kind::telling;
        }

        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
        bool hasEditor() const override { return true; }

        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& data) override
        {
            juce::MemoryOutputStream out (data, false);

            for (auto* parameter : getParameters())
                out.writeFloat (parameter->getValue());
        }

        void setStateInformation (const void* data, int size) override
        {
            juce::MemoryInputStream in (data, (size_t) size, false);

            for (auto* parameter : getParameters())
                if (in.getNumBytesRemaining() >= 4)
                    parameter->setValue (in.readFloat());
        }

    protected:
        StandInParameter* add (const juce::String& ownID, const juce::String& name, float defaultValue, const juce::String& label = {})
        {
            auto parameter = std::make_unique<StandInParameter> (ownID, name, defaultValue, label);
            auto* added = parameter.get();
            addHostedParameter (std::move (parameter));
            return added;
        }

        static BusesProperties stereoEffect()
        {
            return BusesProperties()
                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true);
        }

    private:
        const Kind kind;
    };

    // The effect's editor: 300 by 200, and 360 by 240 while its Tone is above 0.9, as a plug-in resizes its own.
    class EffectEditor final : public juce::AudioProcessorEditor,
                               private juce::Timer
    {
    public:
        EffectEditor (juce::AudioProcessor& plugin, const StandInParameter& toneParameter)
            : juce::AudioProcessorEditor (plugin),
              tone (toneParameter)
        {
            setSize (300, 200);
            startTimerHz (30);
        }

    private:
        const StandInParameter& tone;

        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::darkgrey); }

        void timerCallback() override
        {
            const auto large = tone.getValue() > 0.9f;
            setSize (large ? 360 : 300, large ? 240 : 200);
        }
    };

    class TestEffect final : public StandIn,
                             private juce::AsyncUpdater
    {
    public:
        // In one of its versions (TestPlugins::getVersion()): 1, Gain and Tone; 2, Tone, Gain and a new Drive, which
        // does nothing; 3, Tone alone.
        explicit TestEffect (int version)
            : StandIn (Kind::effect, stereoEffect())
        {
            if (version <= 1)
            {
                gain = add ("1", "Gain", 1.0f);
                tone = add ("0", "Tone", 0.5f);
                return;
            }

            tone = add ("0", "Tone", 0.5f);

            if (version == 2)
            {
                gain = add ("1", "Gain", 1.0f);
                add ("2", "Drive", 0.0f);
            }
        }

        ~TestEffect() override { cancelPendingUpdate(); }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            if (gain != nullptr)
                buffer.applyGain (gain->getValue());
        }

        juce::AudioProcessorEditor* createEditor() override { return new EffectEditor (*this, *tone); }

        // Its programs, Full and Half, set its Gain, and tell the host so, as a plug-in's programs do.
        int getNumPrograms() override { return 2; }
        int getCurrentProgram() override { return program; }
        const juce::String getProgramName (int index) override { return index == 0 ? "Full" : index == 1 ? "Half" : ""; }

        void setCurrentProgram (int index) override
        {
            // As a plug-in whose programs load samples: waiting while the program gate is shut, its setting file there meanwhile.
            if (TestPlugins::getProgramGate().existsAsFile())
            {
                TestPlugins::getProgramSetting().create();

                while (TestPlugins::getProgramGate().existsAsFile())
                    juce::Thread::sleep (2);

                TestPlugins::getProgramSetting().deleteFile();
            }

            program = juce::jlimit (0, 1, index);

            if (gain != nullptr)
                gain->setValueNotifyingHost (program == 0 ? 1.0f : 0.5f);

            updateHostDisplay (ChangeDetails().withProgramChanged (true));
        }

        // Its state, in every version: its Gain (1 in one without it), then its Tone. A third value of 1 after them makes it
        // set them as its own window would, telling the host (TestPlugin::setGain()): a message later, before whatever is
        // asked of it next, as what a plug-in tells while it takes a state is the state's doing (host/core/Instance.h). One of
        // 2 makes it take them as a VST3 takes a state through JUCE's host, which tells each value that differs from the one
        // it had (one that automation moved it to, say), and so with every state it gives from then on, the fourth value with
        // it. And a fourth of 1 makes it tell what JUCE's VST3 host tells of every restartComponent() a VST3 makes (another
        // program and new parameter info), as many do while they sit there, and of 2 that its settings changed, as a VST3's
        // setDirty() comes, whether they did or not.
        void getStateInformation (juce::MemoryBlock& data) override
        {
            juce::MemoryOutputStream out (data, false);
            out.writeFloat (gain != nullptr ? gain->getValue() : 1.0f);
            out.writeFloat (tone->getValue());

            if (tellsAsVst3)
            {
                out.writeFloat (2.0f);

                if (toldWithState > 0.0f)
                    out.writeFloat (toldWithState);
            }
        }

        void setStateInformation (const void* data, int size) override
        {
            if (size < 8)
                return;

            juce::MemoryInputStream in (data, (size_t) size, false);
            const auto gainValue = in.readFloat();
            const auto toneValue = in.readFloat();
            const auto how = in.getNumBytesRemaining() >= 4 ? in.readFloat() : 0.0f;
            const auto tells = in.getNumBytesRemaining() >= 4 ? in.readFloat() : 0.0f;

            if (how > 0.5f && how < 1.5f)
            {
                turned = { gainValue, toneValue, tells };
                triggerAsyncUpdate();
                return;
            }

            tellsAsVst3 = how > 1.5f;
            toldWithState = tells;
            const auto set = [this] (StandInParameter& parameter, float value)
            {
                if (tellsAsVst3 && ! juce::exactlyEqual (parameter.getValue(), value))
                    parameter.setValueNotifyingHost (value);
                else
                    parameter.setValue (value);
            };

            if (gain != nullptr)
                set (*gain, gainValue);

            set (*tone, toneValue);
            tellOfSettings (tells);
        }

    private:
        StandInParameter* gain = nullptr; // none in version 3
        StandInParameter* tone = nullptr;
        int program = 0;
        bool tellsAsVst3 = false; // setStateInformation()
        float toldWithState = 0.0f;

        // What its own window sets next, and what it tells with it.
        struct Turned
        {
            float gain = 1.0f, tone = 0.5f, tells = 0.0f;
        };

        Turned turned;

        void handleAsyncUpdate() override
        {
            if (gain != nullptr)
                gain->setValueNotifyingHost (turned.gain);

            tone->setValueNotifyingHost (turned.tone);
            tellOfSettings (turned.tells);
        }

        void tellOfSettings (float tells)
        {
            if (tells > 1.5f)
                updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
            else if (tells > 0.5f)
                updateHostDisplay (ChangeDetails().withProgramChanged (true).withParameterInfoChanged (true));
        }
    };

    // With a file there meanwhile, for a test to see it (TestPlugins::getHangKeeping()).
    void sleepSeen (int milliseconds)
    {
        TestPlugins::getHangKeeping().create();
        juce::Thread::sleep (milliseconds);
        TestPlugins::getHangKeeping().deleteFile();
    }

    // The same while a gate is shut.
    void waitSeen (const juce::File& gate)
    {
        TestPlugins::getHangKeeping().create();

        while (gate.existsAsFile())
            juce::Thread::sleep (1);

        TestPlugins::getHangKeeping().deleteFile();
    }

    class TestSynth final : public StandIn
    {
    public:
        // Without an input, or (Kind::synthWithInput) with one, which it plays nothing of.
        explicit TestSynth (Kind which)
            : StandIn (which, which == Kind::synthWithInput
                                  ? stereoEffect()
                                  : BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
        {
            level = add ("10", "Level", 0.25f);
        }

        // Its Level, then, where a second value of 1 follows it, a wait while the state gate is shut, its setting file there
        // meanwhile (TestPlugins::getStateGate()): as a sampler reads its library as it is given a state; where one of 2
        // follows, half a millisecond, spun for, as a quick preset takes; where one of 3 follows, so many milliseconds as the
        // value after it, slept for, as a large preset takes.
        void setStateInformation (const void* data, int size) override
        {
            StandIn::setStateInformation (data, size);
            juce::MemoryInputStream in (data, (size_t) size, false);
            in.skipNextBytes (4);
            const auto then = in.getNumBytesRemaining() >= 4 ? in.readFloat() : 0.0f;

            if (then > 2.5f)
            {
                juce::Thread::sleep (in.getNumBytesRemaining() >= 4 ? juce::roundToInt (in.readFloat()) : 0);
                return;
            }

            if (then > 1.5f)
            {
                for (const auto until = juce::Time::getMillisecondCounterHiRes() + 0.5; juce::Time::getMillisecondCounterHiRes() < until;)
                    continue;

                return;
            }

            if (then < 0.5f)
                return;

            TestPlugins::getStateSetting().create();

            while (TestPlugins::getStateGate().existsAsFile())
                juce::Thread::sleep (2);

            TestPlugins::getStateSetting().deleteFile();
        }

        void prepareToPlay (double sampleRate, int) override { rate = sampleRate; }

        void reset() override
        {
            stop (-1);
            pressure = 1.0f;
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();
            auto done = 0;

            for (const auto metadata : midi)
            {
                playNotes (buffer, done, metadata.samplePosition);
                done = metadata.samplePosition;
                const auto message = metadata.getMessage();
                const auto note = message.getNoteNumber();
                const auto turnsLevel = note >= 124 && note != 126;

                // Note 127: its own Level to 0.75, in a gesture held while the note is, as a control of its window turns it. Note
                // 125, which its helper can tell of only once its message thread is free again. And note 124, in a block that it
                // keeps while the block gate is shut first, and the gesture over at once.
                if (message.isNoteOn() && turnsLevel)
                {
                    if (note == 124)
                        waitSeen (TestPlugins::getBlockGate());

                    level->beginChangeGesture();
                    level->setValueNotifyingHost (0.75f);

                    if (note == 124)
                        level->endChangeGesture();
                    else if (note == 125)
                        juce::MessageManager::callAsync ([] { sleepSeen (100); });
                }
                else if (message.isNoteOff() && turnsLevel && note != 124)
                    level->endChangeGesture();
                else if (message.isNoteOn() && message.getNoteNumber() == 126) // and its settings changed, as it says
                    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
                else if (message.isNoteOn())
                    start (message.getNoteNumber());
                else if (message.isNoteOff()) // and no controller: all notes off ends none of its notes
                    stop (message.getNoteNumber());
                else if (message.isChannelPressure()) // the keys' pressure scales its notes: the channel's, and a note's
                    pressure = 1.0f - 0.5f * (float) message.getChannelPressureValue() / 127.0f;
                else if (message.isAftertouch())
                    for (auto& voice : voices)
                        if (voice.note == message.getNoteNumber())
                            voice.pressure = 1.0f - 0.5f * (float) message.getAfterTouchValue() / 127.0f;
            }

            playNotes (buffer, done, buffer.getNumSamples());
        }

    private:
        struct Voice
        {
            int note = -1;
            double phase = 0.0;
            float pressure = 1.0f; // what its aftertouch leaves of its level
        };

        StandInParameter* level = nullptr;
        std::array<Voice, 16> voices {};
        double rate = 44100.0;
        float pressure = 1.0f; // what the channel's pressure leaves of its level

        void start (int note)
        {
            for (auto& voice : voices)
                if (voice.note < 0)
                {
                    voice = { note, 0.0, 1.0f };
                    return;
                }
        }

        void stop (int note)
        {
            for (auto& voice : voices)
                if (note < 0 || voice.note == note)
                    voice.note = -1;
        }

        void playNotes (juce::AudioBuffer<float>& buffer, int from, int to)
        {
            for (auto& voice : voices)
            {
                if (voice.note < 0)
                    continue;

                const auto step = juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz (voice.note) / rate;

                for (int i = from; i < to; ++i)
                {
                    const auto sample = level->getValue() * pressure * voice.pressure * (float) std::sin (voice.phase);
                    voice.phase += step;

                    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                        buffer.addSample (channel, i, sample);
                }
            }
        }
    };

    class TestCrash final : public StandIn
    {
    public:
        explicit TestCrash (Kind which)
            : StandIn (which, stereoEffect())
        {
            crash = add ("20", "Crash", 0.0f);
            notNumbers = add ("21", "NaN", 0.0f);

            // What isn't a number, and texts of any length, as a plug-in may tell them (known bug 181): its Wild, whose default
            // is NaN, whose name and label run on, whose text for any value is a hundred thousand characters long, and which
            // reads any text as NaN; and its Nonsense, which, set by Phazite, sets the Wild to NaN (from a half up) or
            // to an infinity (below), then its Told to the value it was set to, telling the host of both, in that order.
            const auto endless = juce::String::repeatedString ("x", 100000);
            wild = add ("23", juce::String::repeatedString ("Wild ", 2000), std::numeric_limits<float>::quiet_NaN(),
                        juce::String::repeatedString ("dB", 5000));
            wild->textOf = [endless] (float) { return endless; };
            wild->valueOf = [] (const juce::String&) { return std::numeric_limits<float>::quiet_NaN(); };
            told = add ("24", "Told", 0.0f);

            // Two whose IDs run on past what Phazite keeps of one, and are the same in what it keeps.
            const auto longID = juce::String::repeatedString ("9", 200);
            add (longID + "1", "Twin", 0.0f);
            add (longID + "2", "Twin Too", 0.0f);

            add ("22", "Nonsense", 0.0f)->whenSet = [this] (float value)
            {
                if (value <= 0.0f)
                    return;

                wild->setValueNotifyingHost (value >= 0.5f ? std::numeric_limits<float>::quiet_NaN()
                                                           : std::numeric_limits<float>::infinity());
                told->setValueNotifyingHost (value);
            };
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            if (crash->getValue() > 0.5f)
                crashNow();

            if (notNumbers->getValue() > 0.5f)
                for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                    juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), std::numeric_limits<float>::quiet_NaN(),
                                                       buffer.getNumSamples());
        }

    private:
        StandInParameter* crash = nullptr;
        StandInParameter* notNumbers = nullptr;
        StandInParameter* wild = nullptr;
        StandInParameter* told = nullptr;
    };

    class TestHang final : public StandIn
    {
    public:
        TestHang()
            : StandIn (Kind::hang, stereoEffect())
        {
            hang = add ("30", "Hang", 0.0f);

            // Turned on, it stops the thread that set it for ever: the helper's message thread, set by hand.
            add ("31", "Stall", 0.0f)->whenSet = [] (float value)
            {
                while (value > 0.5f)
                    juce::Thread::sleep (1);
            };
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override
        {
            // Keeping the block, it leaves a file while it does (TestPlugins::getHangKeeping()), for a test to see it has begun.
            if (hang->getValue() <= 0.5f)
                return;

            TestPlugins::getHangKeeping().create();

            while (hang->getValue() > 0.5f)
                juce::Thread::sleep (1);

            TestPlugins::getHangKeeping().deleteFile();
        }

    private:
        StandInParameter* hang = nullptr;
    };

    class TestLatency final : public StandIn,
                              private juce::AsyncUpdater
    {
    public:
        TestLatency()
            : StandIn (Kind::latency, stereoEffect())
        {
            longer = add ("40", "Latency", 0.0f);
            meter = add ("41", "Meter", 0.0f);
            meter->automatable = false;
            setLatencySamples (64);
        }

        ~TestLatency() override { cancelPendingUpdate(); }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            const auto latency = longer->getValue() > 0.5f ? 128 : 64;

            // Said on the message thread, as a VST3's is (JUCE's host passes a plug-in's restartComponent() on there): what a
            // host reads there, the thread that plays never writes (CI's linux-tsan saw it written here, 2026-11-15).
            if (said.exchange (latency) != latency)
                triggerAsyncUpdate();

            // A delay of latency samples, through a ring of 128 for each side.
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                for (int channel = 0; channel < std::min (2, buffer.getNumChannels()); ++channel)
                {
                    auto& ring = rings[(size_t) channel];
                    ring[(size_t) at] = buffer.getSample (channel, i);
                    buffer.setSample (channel, i, ring[(size_t) ((at - latency + 128) % 128)]);
                }

                at = (at + 1) % 128;
            }

            // The peak of what it plays, told as it plays, as a plug-in tells a meter it has as a parameter.
            meter->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, buffer.getMagnitude (0, buffer.getNumSamples())));
        }

    private:
        void handleAsyncUpdate() override { setLatencySamples (said.load()); }

        StandInParameter* longer = nullptr;
        StandInParameter* meter = nullptr;
        std::atomic<int> said { 64 };
        std::array<std::array<float, 128>, 2> rings {};
        int at = 0;
    };

    class TestSidechain final : public StandIn
    {
    public:
        TestSidechain()
            : StandIn (Kind::sidechain, stereoEffect().withInput ("Sidechain", juce::AudioChannelSet::stereo(), false))
        {
        }

        bool isBusesLayoutSupported (const BusesLayout& layout) const override
        {
            return layout.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
                   && layout.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
                   && (layout.inputBuses.size() < 2 || layout.inputBuses[1] == juce::AudioChannelSet::stereo()
                       || layout.inputBuses[1].isDisabled());
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            // What came into its sidechain, in place of its sound (silence without one).
            auto sidechain = getBusBuffer (buffer, true, 1);

            for (int channel = 0; channel < 2; ++channel)
            {
                if (channel < sidechain.getNumChannels())
                    buffer.copyFrom (channel, 0, sidechain, channel, 0, buffer.getNumSamples());
                else
                    buffer.clear (channel, 0, buffer.getNumSamples());
            }
        }
    };

    class TestPlayhead final : public StandIn
    {
    public:
        TestPlayhead()
            : StandIn (Kind::playhead, stereoEffect())
        {
            add ("50", "Watch", 0.5f);
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override
        {
            // Its sound passes as it came; where the song is, as its playhead says, is kept for its state.
            const auto* head = getPlayHead();
            const auto position = head != nullptr ? head->getPosition() : juce::Optional<juce::AudioPlayHead::PositionInfo>();

            if (! position.hasValue())
                return;

            const auto signature = position->getTimeSignature();
            ppq = position->getPpqPosition().orFallback (-1.0);
            sample = position->getTimeInSamples().orFallback (-1);
            bpm = position->getBpm().orFallback (-1.0);
            numerator = signature.hasValue() ? signature->numerator : 0;
            denominator = signature.hasValue() ? signature->denominator : 0;
            playing = position->getIsPlaying();
            barStart = position->getPpqPositionOfLastBarStart().orFallback (-1.0);
            barCount = position->getBarCount().orFallback (-1);
            playedOffline = isNonRealtime();
        }

        void getStateInformation (juce::MemoryBlock& data) override
        {
            juce::MemoryOutputStream out (data, false);
            out.writeDouble (ppq.load());
            out.writeInt64 (sample.load());
            out.writeDouble (bpm.load());
            out.writeInt (numerator.load());
            out.writeInt (denominator.load());
            out.writeBool (playing.load());
            out.writeDouble (barStart.load());
            out.writeInt64 (barCount.load());
            out.writeBool (playedOffline.load());
            out.writeBool (isNonRealtime());
        }

        void setStateInformation (const void*, int) override {}

    private:
        std::atomic<double> ppq { -1.0 }, bpm { -1.0 }, barStart { -1.0 };
        std::atomic<juce::int64> sample { -1 }, barCount { -1 };
        std::atomic<int> numerator { 0 }, denominator { 0 };
        std::atomic<bool> playing { false }, playedOffline { false };
    };

    // An effect in mono, in and out, as some plug-ins take no other layout: its sound at half.
    // Plays nothing, and keeps the MIDI it is given since it was last reset as its state: each message's bytes, three at
    // most, in order, as many as fit. Written as it plays, read as its state is taken, once what it was given has played.
    class TestMidiLog final : public StandIn
    {
    public:
        TestMidiLog()
            : StandIn (Kind::midiLog, BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
        {
            // Its Pick, set, picks its program as a control of its own window would (below a half the first, from a half the
            // second), telling the host.
            add ("70", "Pick", 0.0f)->whenSet = [this] (float value) { setCurrentProgram (value >= 0.5f ? 1 : 0); };
        }

        void reset() override { count.store (0, std::memory_order_release); }

        // Its programs, One and Two, which change nothing it plays, and tell the host so, as a plug-in's programs do.
        int getNumPrograms() override { return 2; }
        int getCurrentProgram() override { return program.load(); }
        const juce::String getProgramName (int index) override { return index == 0 ? "One" : index == 1 ? "Two" : ""; }

        void setCurrentProgram (int index) override
        {
            program = juce::jlimit (0, 1, index);
            updateHostDisplay (ChangeDetails().withProgramChanged (true));
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();
            auto kept = count.load (std::memory_order_relaxed);

            for (const auto metadata : midi)
            {
                if (const auto message = metadata.getMessage(); message.isNoteOn() && message.getNoteNumber() == 127)
                    setCurrentProgram (1);

                if (kept >= (int) log.size())
                    break;

                auto& entry = log[(size_t) kept++];
                entry.fill (0);

                for (int i = 0; i < std::min (3, metadata.numBytes); ++i)
                    entry[(size_t) i] = metadata.data[i];
            }

            count.store (kept, std::memory_order_release);
        }

        void getStateInformation (juce::MemoryBlock& data) override
        {
            // With the lock its blocks are played under, as a plug-in guards what its state reads: after a reset, a block
            // wrote the first entries again while this read them (ThreadSanitizer, CI, 2026-11-17).
            const juce::ScopedLock lock (getCallbackLock());
            juce::MemoryOutputStream out (data, false);
            const auto kept = count.load (std::memory_order_acquire);
            out.writeInt (kept);

            for (int i = 0; i < kept; ++i)
                out.write (log[(size_t) i].data(), 3);
        }

        void setStateInformation (const void*, int) override {}

    private:
        std::array<std::array<juce::uint8, 3>, 4096> log {};
        std::atomic<int> count { 0 };
        std::atomic<int> program { 0 };
    };

    // Plays nothing, and tells that its settings changed as its Level is set, as a plug-in does that keeps more than its controls.
    class TestTelling final : public StandIn
    {
    public:
        TestTelling()
            : StandIn (Kind::telling, BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
        {
            level = add ("90", "Level", 0.25f);
            level->whenSet = [this] (float) { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); };
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();

            for (const auto metadata : midi)
                if (const auto message = metadata.getMessage(); message.isNoteOn() && message.getNoteNumber() == 127)
                    level->setValueNotifyingHost (0.75f);
        }

    private:
        StandInParameter* level = nullptr;
    };

    class TestMono final : public StandIn
    {
    public:
        TestMono()
            : StandIn (Kind::mono, BusesProperties()
                                       .withInput ("Input", juce::AudioChannelSet::mono(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::mono(), true))
        {
            // A switch with texts of its own for its two values, which does nothing.
            polarity = add ("80", "Polarity", 0.0f);
            polarity->isSwitch = true;
            polarity->textOf = [] (float value) { return value >= 0.5f ? "Inverted" : "Normal"; };
            polarity->valueOf = [] (const juce::String& text) { return text.trim().equalsIgnoreCase ("Inverted") ? 1.0f : 0.0f; };
        }

        bool isBusesLayoutSupported (const BusesLayout& layout) const override
        {
            return layout.getMainInputChannelSet() == juce::AudioChannelSet::mono()
                   && layout.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
        }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override { buffer.applyGain (0.5f); }

        // Given a state, it takes its Polarity as its own window would set it, telling the host where it changes.
        void setStateInformation (const void* data, int size) override
        {
            juce::MemoryInputStream in (data, (size_t) size, false);

            if (in.getNumBytesRemaining() < 4)
                return;

            if (const auto value = in.readFloat(); ! juce::exactlyEqual (value, polarity->getValue()))
                polarity->setValueNotifyingHost (value);
        }

    private:
        StandInParameter* polarity = nullptr;
    };

    // While the slow gate is shut (TestPlugins::getSlowGate()), as a plug-in that takes long to load, to give its state or to
    // close does; its file that says it is held there meanwhile (TestPlugins::getSlowHeld()).
    void waitAtSlowGate (Kind which, bool closing = false)
    {
        const auto held = TestPlugins::getSlowHeld (which);

        while (TestPlugins::getSlowGate (closing).existsAsFile())
        {
            if (! held.existsAsFile())
                held.create();

            juce::Thread::sleep (2);
        }
    }

    class TestSlow final : public StandIn
    {
    public:
        explicit TestSlow (Kind which)
            : StandIn (which, stereoEffect()),
              slowKind (which)
        {
            level = add ("60", "Level", 1.0f);
            level->beforeText = [which] { waitAtSlowGate (which); }; // as a plug-in slow to write or read a value's text
            TestPlugins::getSlowWaiting (which).create();
            waitAtSlowGate (which);
        }

        ~TestSlow() override { waitAtSlowGate (slowKind, true); }

        using StandIn::processBlock;
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override { buffer.applyGain (level->getValue()); }

        void prepareToPlay (double, int) override { prepared = true; }

        // As a plug-in slow to make its editor.
        juce::AudioProcessorEditor* createEditor() override
        {
            waitAtSlowGate (slowKind);
            return StandIn::createEditor();
        }

        void getStateInformation (juce::MemoryBlock& data) override
        {
            waitAtSlowGate (slowKind);
            StandIn::getStateInformation (data);

            // As a plug-in with samples in its state: 20 MB more, while the bulk file is there (TestPlugins::getSlowBulk()).
            if (TestPlugins::getSlowBulk().existsAsFile())
                data.setSize (data.getSize() + 20 * 1024 * 1024, true);
        }

        // A Level below 0 in the state it opens from crashes it, as a plug-in that crashes as it loads does (set later, it
        // is only kept).
        void setStateInformation (const void* data, int size) override
        {
            StandIn::setStateInformation (data, size);

            if (! prepared && level->getValue() < 0.0f)
                crashNow();

            // A second value of 1 after its Level makes it take the Level as its own window would set it, telling the host.
            juce::MemoryInputStream in (data, (size_t) size, false);
            in.skipNextBytes (4);

            if (in.getNumBytesRemaining() >= 4 && in.readFloat() > 0.5f)
                level->setValueNotifyingHost (level->getValue());
        }

    private:
        const Kind slowKind;
        StandInParameter* level = nullptr;
        bool prepared = false;
    };

    // Each kind's name, its "file" in the format, and its number.
    struct Described
    {
        const char* name;
        const char* file;
        int uniqueId;
        bool isInstrument;
    };

    Described describe (Kind kind)
    {
        switch (kind)
        {
            case Kind::effect:
                return { "Test Effect", "PhaziteTestEffect", 0x7e57e5, false };
            case Kind::synth:
                return { "Test Synth", "PhaziteTestSynth", 0x7e5751, true };
            case Kind::crash:
                return { "Test Crash", "PhaziteTestCrash", 0x7e57c1, false };
            case Kind::crashToo:
                return { "Test Crash Too", "PhaziteTestCrashToo", 0x7e57c3, false };
            case Kind::hang:
                return { "Test Hang", "PhaziteTestHang", 0x7e57a1, false };
            case Kind::latency:
                return { "Test Latency", "PhaziteTestLatency", 0x7e5711, false };
            case Kind::sidechain:
                return { "Test Sidechain", "PhaziteTestSidechain", 0x7e5751 + 1, false };
            case Kind::crashLoading:
                return { "Test Crash Loading", "PhaziteTestCrashLoading", 0x7e57c2, false };
            case Kind::playhead:
                return { "Test Playhead", "PhaziteTestPlayhead", 0x7e57b1, false };
            case Kind::synthWithInput:
                return { "Test Synth With Input", "PhaziteTestSynthWithInput", 0x7e5753, true };
            case Kind::mono:
                return { "Test Mono", "PhaziteTestMono", 0x7e5701, false };
            case Kind::midiLog:
                return { "Test MIDI Log", "PhaziteTestMidiLog", 0x7e5741, true };
            case Kind::telling:
                return { "Test Telling", "PhaziteTestTelling", 0x7e57d1, true };
            case Kind::slow:
                return { "Test Slow", "PhaziteTestSlow", 0x7e5761, false };
            case Kind::slowToo:
                return { "Test Slow Too", "PhaziteTestSlowToo", 0x7e5762, false };
            case Kind::slowSibling:
                return { "Test Slow Sibling", "PhaziteTestSlow", 0x7e5763, false };
        }

        return { "Test Effect", "PhaziteTestEffect", 0x7e57e5, false };
    }

    class TestFormat final : public juce::AudioPluginFormat
    {
    public:
        juce::String getName() const override { return TestPlugins::formatName; }

        void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>& results, const juce::String& file) override
        {
            // Files that hang and crash as they are scanned (TestPlugins::hangsScanned, crashesScanned).
            while (file == TestPlugins::hangsScanned)
                juce::Thread::sleep (1);

            if (file == TestPlugins::crashesScanned)
                crashNow();

            if (file == TestPlugins::shellScanned || file == TestPlugins::hugeShellScanned)
            {
                const auto size = file == TestPlugins::shellScanned ? TestPlugins::shellSize : TestPlugins::hugeShellSize;

                for (int i = 1; i <= size; ++i)
                {
                    auto* description = results.add (new juce::PluginDescription (TestPlugins::getDescription (Kind::effect)));
                    description->name = "Test Shell " + juce::String (i);
                    description->fileOrIdentifier = file;
                    description->uniqueId = i;
                }
            }

            for (const auto kind : TestPlugins::kinds)
                if (file == describe (kind).file)
                    results.add (new juce::PluginDescription (TestPlugins::getDescription (kind)));
        }

        bool fileMightContainThisPluginType (const juce::String& file) override { return file.startsWith ("PhaziteTest"); }
        juce::String getNameOfPluginFromIdentifier (const juce::String& file) override { return file; }
        bool pluginNeedsRescanning (const juce::PluginDescription&) override { return false; }
        bool doesPluginStillExist (const juce::PluginDescription&) override { return true; }
        bool canScanForPlugins() const override { return false; }
        bool isTrivialToScan() const override { return true; }

        juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override
        {
            juce::StringArray files;

            for (const auto kind : TestPlugins::kinds)
                files.add (describe (kind).file);

            return files;
        }

        juce::FileSearchPath getDefaultLocationsToSearch() override { return {}; }
        bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }

    protected:
        void createPluginInstance (const juce::PluginDescription& description, double, int, PluginCreationCallback callback) override
        {
            // In the version installed, if a test installed another than the one scanned.
            const auto installed = TestPlugins::getInstalledVersion().loadFileAsString().getIntValue();
            const auto version = installed > 0 ? installed : TestPlugins::getVersion (description);

            // By its file and its number: a file may hold several (the slow one and its sibling).
            for (const auto kind : TestPlugins::kinds)
                if (description.fileOrIdentifier == describe (kind).file && description.uniqueId == describe (kind).uniqueId)
                    return callback (TestPlugins::create (kind, version), {});

            callback (nullptr, "No such test plug-in.");
        }
    };
} // namespace

juce::PluginDescription TestPlugins::getDescription (Kind kind)
{
    const auto described = describe (kind);
    juce::PluginDescription description;
    description.name = described.name;
    description.descriptiveName = description.name;
    description.pluginFormatName = formatName;
    description.category = described.isInstrument ? "Synth" : "Effect";
    description.manufacturerName = "Phazite Tests";
    description.version = "1.0";
    description.fileOrIdentifier = described.file;
    description.uniqueId = described.uniqueId;
    description.isInstrument = described.isInstrument;
    description.numInputChannels = described.isInstrument && kind != Kind::synthWithInput ? 0 : 2;
    description.numOutputChannels = 2;
    return description;
}

int TestPlugins::getVersion (const juce::PluginDescription& description)
{
    return std::max (1, description.version.getIntValue());
}

std::unique_ptr<juce::AudioPluginInstance> TestPlugins::create (Kind kind, int version)
{
    switch (kind)
    {
        case Kind::effect:
            return std::make_unique<TestEffect> (version);
        case Kind::synth:
        case Kind::synthWithInput:
            return std::make_unique<TestSynth> (kind);
        case Kind::crash:
        case Kind::crashToo:
            return std::make_unique<TestCrash> (kind);
        case Kind::hang:
            return std::make_unique<TestHang>();
        case Kind::latency:
            return std::make_unique<TestLatency>();
        case Kind::sidechain:
            return std::make_unique<TestSidechain>();
        case Kind::crashLoading:
            crashNow(); // as a plug-in that crashes as it loads does
            return nullptr;
        case Kind::playhead:
            return std::make_unique<TestPlayhead>();
        case Kind::mono:
            return std::make_unique<TestMono>();
        case Kind::midiLog:
            return std::make_unique<TestMidiLog>();
        case Kind::telling:
            return std::make_unique<TestTelling>();
        case Kind::slow:
        case Kind::slowToo:
        case Kind::slowSibling:
            return std::make_unique<TestSlow> (kind);
    }

    return nullptr;
}

juce::File TestPlugins::getSlowBulk()
{
    return getSlowGate().getSiblingFile ("PhaziteTestSlowBulk");
}

juce::File TestPlugins::getSlowGate (bool closing)
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile (closing ? "PhaziteTestSlowClosingGate" : "PhaziteTestSlowGate");
}

juce::File TestPlugins::getHangKeeping()
{
    return getSlowGate().getSiblingFile ("PhaziteTestHangKeeping");
}

juce::File TestPlugins::getBlockGate()
{
    return getSlowGate().getSiblingFile ("PhaziteTestBlockGate");
}

juce::File TestPlugins::getStateGate()
{
    return getSlowGate().getSiblingFile ("PhaziteTestStateGate");
}

juce::File TestPlugins::getStateSetting()
{
    return getSlowGate().getSiblingFile ("PhaziteTestStateSetting");
}

juce::File TestPlugins::getProgramGate()
{
    return getSlowGate().getSiblingFile ("PhaziteTestProgramGate");
}

juce::File TestPlugins::getProgramSetting()
{
    return getSlowGate().getSiblingFile ("PhaziteTestProgramSetting");
}

juce::File TestPlugins::getInstalledVersion()
{
    return getSlowGate().getSiblingFile ("PhaziteTestInstalledVersion");
}

juce::File TestPlugins::getSlowWaiting (Kind kind)
{
    return getSlowGate().getSiblingFile (juce::String ("PhaziteTestSlowWaiting-") + juce::String (describe (kind).uniqueId));
}

juce::File TestPlugins::getSlowHeld (Kind kind)
{
    return getSlowGate().getSiblingFile (juce::String ("PhaziteTestSlowHeld-") + juce::String (describe (kind).uniqueId));
}

std::vector<juce::MidiMessage> TestPlugins::readMidiLog (const juce::MemoryBlock& state)
{
    juce::MemoryInputStream in (state, false);
    std::vector<juce::MidiMessage> messages;

    for (auto count = in.getNumBytesRemaining() >= 4 ? in.readInt() : 0; count > 0 && in.getNumBytesRemaining() >= 3; --count)
    {
        juce::uint8 bytes[3] {};
        in.read (bytes, 3);
        messages.emplace_back (bytes, juce::MidiMessage::getMessageLengthFromFirstByte (bytes[0]), 0.0);
    }

    return messages;
}

TestPlugins::Playhead TestPlugins::Playhead::read (const juce::MemoryBlock& state)
{
    juce::MemoryInputStream in (state, false);
    Playhead heard;

    if (state.getSize() < 49)
        return heard;

    heard.ppq = in.readDouble();
    heard.sample = in.readInt64();
    heard.bpm = in.readDouble();
    heard.numerator = in.readInt();
    heard.denominator = in.readInt();
    heard.playing = in.readBool();
    heard.barStart = in.readDouble();
    heard.barCount = in.readInt64();
    heard.playedOffline = in.readBool();
    heard.offline = in.readBool();
    return heard;
}

std::unique_ptr<juce::AudioPluginFormat> TestPlugins::createFormat()
{
    return std::make_unique<TestFormat>();
}
} // namespace phazite::test
