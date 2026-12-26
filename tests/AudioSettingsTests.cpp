// SPDX-License-Identifier: AGPL-3.0-or-later
// The Settings' Audio group (src/ui/shell/SettingsPanel.h): what it says of delay, about the output, the song's delay
// compensation, low latency and Bluetooth (docs/design.md, section 20); and its rows, which open the device through the
// engine context (player/engine/EngineContext.h), on the tests' own device (TestAudioDevice.h), never the computer's.
#include "AppScreen.h"
#include "TestAudioDevice.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/project/ProjectContext.h"
#include "player/mixer/PlayedLevels.h"
#include "player/playback/internal/PlaybackHost.h"
#include "ui/components/DisplayTicker.h"
#include "ui/shell/SettingsPanel.h"

#include <PhaziteText/player-transport.h>
#include <tuple>

namespace
{
phazite::EngineContext::AudioOutput getWiredOutput()
{
    phazite::EngineContext::AudioOutput output;
    output.isOpen = true;
    output.type = "Windows Audio";
    output.name = "Speakers (Realtek(R) Audio)";
    output.sampleRate = 48000.0;
    output.bufferSamples = 480;
    output.bufferSeconds = 0.01;
    output.latencySeconds = 0.0213;
    return output;
}

// The Low Latency command's name, as the registry has it.
const juce::String lowLatencyName { ::phazite::text::player::transport::commands::transport::lowLatency::name };

juce::String describe (const phazite::EngineContext::AudioOutput& output, const phazite::DelayCompensation& compensation = {},
                       bool lowLatency = false, bool hasAsioDrivers = false)
{
    return phazite::ui::describeDelay (output, compensation, lowLatency, hasAsioDrivers, lowLatencyName).lines.joinIntoString ("\n");
}
} // namespace

TEST_CASE ("The audio settings say how long a note takes to sound, and why")
{
    const auto output = getWiredOutput();
    auto text = describe (output);
    CHECK (text.startsWith ("A note you play sounds 21.3 ms to 31.3 ms later.\n"));
    CHECK (text.contains ("The buffer: 480 samples, 10.0 ms"));
    CHECK (text.contains ("The output: 21.3 ms"));
    CHECK (text.contains ("Delay compensation: none"));
    CHECK (phazite::ui::describeDelay (output, {}, false, false, lowLatencyName).warning.isEmpty());

    // A limiter on the master holds everything back, what is played too...
    const phazite::DelayCompensation compensation { 0.0021, { { "Limiter on Master", 0.0021 } } };
    text = describe (output, compensation);
    CHECK (text.startsWith ("A note you play sounds 23.4 ms to 33.4 ms later."));
    CHECK (text.contains ("Delay compensation: 2.1 ms, for Limiter on Master (2.1 ms)."));

    // ...unless low latency is on.
    text = describe (output, compensation, true);
    CHECK (text.startsWith ("A note you play sounds 21.3 ms to 31.3 ms later."));
    CHECK (text.contains ("Delay compensation: off, as Low Latency is on"));
}

TEST_CASE ("The audio settings name up to three devices that look ahead, and say how many more there are")
{
    const auto output = getWiredOutput();
    phazite::DelayCompensation compensation {
        0.005,
        { { "Limiter on Master", 0.005 }, { "Compressor on Bass", 0.003 }, { "Equalizer on Keys", 0.002 } }
    };
    CHECK (describe (output, compensation)
               .contains ("Delay compensation: 5.0 ms, for Limiter on Master (5.0 ms), Compressor on Bass (3.0 ms) and Equalizer "
                          "on Keys (2.0 ms). "));

    // A fourth, and a fifth: the sentence names the first three, and says the list goes on.
    compensation.devices.push_back ({ "Delay on Lead", 0.001 });
    CHECK (describe (output, compensation)
               .contains ("Delay compensation: 5.0 ms, for Limiter on Master (5.0 ms), Compressor on Bass (3.0 ms), Equalizer on "
                          "Keys (2.0 ms) and 1 more. "));
    compensation.devices.push_back ({ "Reverb on Lead", 0.001 });
    CHECK (describe (output, compensation)
               .contains ("Delay compensation: 5.0 ms, for Limiter on Master (5.0 ms), Compressor on Bass (3.0 ms), Equalizer on "
                          "Keys (2.0 ms) and 2 more. "));
}

TEST_CASE ("The audio settings suggest ASIO drivers, warn of Bluetooth, and say when no output is open")
{
    auto output = getWiredOutput();
    CHECK (describe (output, {}, false, true).contains ("choose ASIO above"));
    CHECK_FALSE (describe (output, {}, false, false).contains ("choose ASIO above")); // none installed

    output.type = "ASIO";
    CHECK_FALSE (describe (output, {}, false, true).contains ("choose ASIO above")); // chosen already

    output.isBluetooth = true;
    const auto bluetooth = phazite::ui::describeDelay (output, {}, false, false, lowLatencyName);
    CHECK (bluetooth.lines[0].endsWith ("later, and Bluetooth adds more."));
    CHECK (bluetooth.warning.contains ("150 to 250 ms"));

    CHECK (describe ({}) == juce::String ("No audio output is open, so nothing can be heard: choose one above."));
}

namespace
{
using phazite::test::TestAudioDeviceType;

// The tests' device open on the engine context's device manager, as the app's would be, and closed again after.
struct OpenDevice
{
    OpenDevice() { REQUIRE (TestAudioDeviceType::open (devices(), 48000.0, 480) != nullptr); }

    ~OpenDevice()
    {
        phazite::test::TestAudioDevice::refusedSampleRate = 0.0;
        TestAudioDeviceType::close (devices());
    }

    static juce::AudioDeviceManager& devices() { return phazite::test::getEngineContext().getAudioDeviceManager(); }
};

// The setup that the device manager keeps as the user's choice, which the settings save.
juce::String getKeptSetup()
{
    const auto state = OpenDevice::devices().createStateXml();
    REQUIRE (state != nullptr);
    return state->toString();
}

// The settings over the whole window's services and commands (AppScreen.h), as the main window shows them, as large as its
// card holds them in a window of 1280 by 800 (SettingsModalTests.cpp).
struct SettingsScreen
{
    phazite::test::AppScreen screen;
    phazite::ui::SettingsPanel panel { screen.services.engineContext, screen.commands,          screen.keyboard,
                                       screen.session.getContext(),   screen.services.settings, {} };
    phazite::test::TestWindow window { panel, 1022, 570 };

    phazite::ui::SettingRow& row (const juce::String& title)
    {
        auto* found = panel.findRow (title);
        INFO ("no row " << title);
        REQUIRE (found != nullptr);
        return *found;
    }

    template <typename Control>
    Control& control (const juce::String& title)
    {
        auto* found = dynamic_cast<Control*> (row (title).getControl());
        INFO ("the row " << title << " has no control of that kind");
        REQUIRE (found != nullptr);
        return *found;
    }

    // Picks an item of a row's list, as a click on it does.
    void pick (const juce::String& title, const juce::String& item)
    {
        auto& box = control<juce::ComboBox> (title);

        for (int i = 0; i < box.getNumItems(); ++i)
        {
            if (box.getItemText (i) == item)
            {
                box.setSelectedItemIndex (i, juce::sendNotificationSync);
                phazite::test::dispatchPendingMessages();
                return;
            }
        }

        FAIL ("the row " << title << " lists no " << item);
    }
};
} // namespace

TEST_CASE ("The engine context opens the audio device as the settings choose it, and opens what played again where it can't")
{
    const OpenDevice open;
    auto& engine = phazite::test::getEngineContext();

    auto choices = engine.getAudioChoices();
    CHECK (choices.drivers.contains (phazite::test::TestAudioDevice::typeName));
    CHECK (choices.driver == phazite::test::TestAudioDevice::typeName);
    CHECK (choices.outputs == juce::StringArray ("Test"));
    CHECK (choices.output == "Test");
    CHECK_FALSE (choices.inputsApart); // its device is an output and an input at once, as an ASIO driver's
    CHECK (choices.isOpen);
    CHECK (choices.sampleRates == juce::Array<double> { 44100.0, 48000.0 });
    CHECK (choices.sampleRate == doctest::Approx (48000.0));
    CHECK (choices.bufferSizes == juce::Array<int> { 128, 256, 480, 512 });
    CHECK (choices.bufferSize == 480);
    CHECK (choices.outputPairs == juce::StringArray ("Out 1 + 2"));
    CHECK (choices.inputPairs == juce::StringArray ("In 1 + 2"));
    CHECK (choices.outputPairsOn == juce::Array<bool> { true });
    CHECK (choices.inputPairsOn == juce::Array<bool> { false });
    CHECK_FALSE (choices.hasControlPanel);

    // Each choice opens the device so.
    CHECK (engine.chooseSampleRate (44100.0).isEmpty());
    CHECK (engine.getAudioOutput().sampleRate == doctest::Approx (44100.0));
    CHECK (engine.chooseBufferSize (256).isEmpty());
    CHECK (engine.getAudioOutput().bufferSamples == 256);
    CHECK (engine.setChannelPairOn (true, 0, true).isEmpty());
    CHECK (engine.getAudioChoices().inputPairsOn == juce::Array<bool> { true });
    CHECK (engine.setChannelPairOn (true, 0, false).isEmpty());
    CHECK (engine.getAudioChoices().inputPairsOn == juce::Array<bool> { false });
    CHECK (engine.chooseAudioOutput ("Test").isEmpty());
    CHECK (engine.chooseAudioDriver (phazite::test::TestAudioDevice::typeName).isEmpty()); // the one in use: nothing changes

    // The last output pair stays on: something must play.
    CHECK (engine.setChannelPairOn (false, 0, false).isNotEmpty());
    CHECK (engine.getAudioChoices().outputPairsOn == juce::Array<bool> { true });

    // A rate the driver refuses: why, and the device open again as it played.
    phazite::test::TestAudioDevice::refusedSampleRate = 48000.0;
    CHECK (engine.chooseSampleRate (48000.0) == juce::String ("The driver refused 48000 Hz."));
    CHECK (engine.getAudioOutput().isOpen);
    CHECK (engine.getAudioOutput().sampleRate == doctest::Approx (44100.0));
    CHECK (engine.getAudioOutput().bufferSamples == 256);
}

TEST_CASE ("The settings' Audio rows show the device and set it through the engine context, saying why where it doesn't open")
{
    const OpenDevice open;
    SettingsScreen s;
    auto& engine = s.screen.services.engineContext;

    CHECK (s.control<juce::ComboBox> ("Driver").getText() == phazite::test::TestAudioDevice::typeName);
    CHECK (s.control<juce::ComboBox> ("Output Device").getText() == "Test");
    CHECK_FALSE (s.row ("Input Device").isVisible()); // the output names the device
    CHECK (s.row ("Output Channels").isVisible());
    CHECK (s.row ("Input Channels").isVisible());
    CHECK (s.control<juce::ComboBox> ("Sample Rate").getText() == "48000 Hz");
    CHECK (s.control<juce::ComboBox> ("Buffer Size").getText() == "480 samples (10.0 ms)");
    CHECK (s.row ("Test Sound").isVisible());
    CHECK_FALSE (s.row ("Driver Control Panel").isVisible()); // the device has none
    CHECK (s.panel.getDelayText().startsWith ("A note you play sounds"));
    CHECK (s.panel.getWarning().isEmpty());

    // Each row sets the device.
    s.pick ("Sample Rate", "44100 Hz");
    CHECK (engine.getAudioOutput().sampleRate == doctest::Approx (44100.0));
    CHECK (s.control<juce::ComboBox> ("Sample Rate").getText() == "44100 Hz");
    s.pick ("Buffer Size", "256 samples (5.8 ms)");
    CHECK (engine.getAudioOutput().bufferSamples == 256);
    CHECK (s.panel.getDelayText().contains ("The buffer: 256 samples"));

    auto* inputPair = dynamic_cast<juce::ToggleButton*> (s.row ("Input Channels").getControl()->getChildComponent (0));
    REQUIRE (inputPair != nullptr);
    CHECK (inputPair->getTitle() == "In 1 + 2");
    inputPair->setToggleState (true, juce::sendNotificationSync);
    CHECK (engine.getAudioChoices().inputPairsOn == juce::Array<bool> { true });

    // A rate the driver refuses: its row says why, in the warning colour, and the list shows what plays.
    phazite::test::TestAudioDevice::refusedSampleRate = 48000.0;
    s.pick ("Sample Rate", "48000 Hz");
    CHECK (s.row ("Sample Rate").getNote() == "The driver refused 48000 Hz.");
    CHECK (s.control<juce::ComboBox> ("Sample Rate").getText() == "44100 Hz");
    CHECK (engine.getAudioOutput().sampleRate == doctest::Approx (44100.0));

    // A choice that opens takes the note away.
    s.pick ("Buffer Size", "512 samples (11.6 ms)");
    CHECK (s.row ("Sample Rate").getNote().isEmpty());
    CHECK (engine.getAudioOutput().bufferSamples == 512);

    // The rows and the groups' titles one under another, the delay's apart from the device's.
    phazite::test::checkChildrenApart (*s.panel.getList().getViewedComponent());
}

TEST_CASE ("The settings read again what tells them it changed, and at the displays' ticks look only at what tells no one")
{
    const OpenDevice open;
    SettingsScreen s;
    s.screen.session.openAtStartup(); // told: everything read again
    phazite::test::dispatchPendingMessages();
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto aSecond = [&ticker]
    {
        for (int i = 0; i < phazite::ui::DisplayTicker::ticksPerSecond; ++i)
            ticker.tickOnce(); // the timer's ticks, which serve each display at its rate
    };

    aSecond();
    const auto reads = s.panel.countReads();
    const auto looks = s.panel.getLooks();

    // At rest, a second of ticks reads no row again, and looks at what tells no one a few times only: the track live MIDI
    // plays and the engine's delay, and the devices' delays once. (No computer keyboard's row here, whose command is the main
    // window's: no layout read; MainWindowTests.cpp looks at its row.)
    aSecond();
    CHECK (s.panel.countReads() == reads);
    const auto now = s.panel.getLooks();
    CHECK (now.layouts == looks.layouts);

    for (const auto& [what, before, after, most] :
         { std::tuple { "live tracks", looks.liveTracks, now.liveTracks, 5 }, std::tuple { "delays", looks.delays, now.delays, 5 },
           std::tuple { "devices' delays", looks.deviceDelays, now.deviceDelays, 2 } })
    {
        INFO (what);
        CHECK (after > before);
        CHECK (after - before <= most);
    }

    // Low Latency tells no one where the buffer is as small as it goes: the delay says so within a second, and again as it
    // goes off.
    REQUIRE_FALSE (s.panel.getDelayText().contains ("Low Latency is on"));
    REQUIRE (s.screen.registry.invoke ("transport.lowLatency"));
    aSecond();
    CHECK (s.panel.getDelayText().contains ("Delay compensation: off, as Low Latency is on"));
    REQUIRE (s.screen.registry.invoke ("transport.lowLatency"));
    aSecond();
    CHECK_FALSE (s.panel.getDelayText().contains ("Low Latency is on"));
}

TEST_CASE ("A device that doesn't open, chosen while none is open, leaves the device chosen last as the one kept")
{
    // Going back to "no device" as a choice would be saved, and Phazite would start without sound from then on.
    auto& engine = phazite::test::getEngineContext();
    juce::String kept;

    {
        const OpenDevice open;
        REQUIRE (engine.chooseBufferSize (256).isEmpty()); // a choice, which the manager keeps
        kept = getKeptSetup();
    }

    REQUIRE_FALSE (engine.getAudioOutput().isOpen);
    CHECK (engine.chooseAudioOutput ("No such device").isNotEmpty());
    CHECK_FALSE (engine.getAudioOutput().isOpen);
    CHECK (getKeptSetup() == kept);

    // An input alone, a microphone while the chosen interface is off, plays nothing: JUCE says nothing, and would keep it.
    CHECK (engine.chooseAudioInput ("Test").isNotEmpty());
    CHECK_FALSE (engine.getAudioOutput().isOpen);
    CHECK (getKeptSetup() == kept);
    TestAudioDeviceType::close (OpenDevice::devices());
}

namespace
{
// A driver that lists one output, which doesn't open, or none, as JACK does without its server.
class VainDriver final : public juce::AudioIODeviceType
{
public:
    static constexpr const char* name = "Phazite Vain Driver";

    explicit VainDriver (bool listsOutput)
        : juce::AudioIODeviceType (name),
          outputs (listsOutput ? juce::StringArray ("Dead") : juce::StringArray())
    {
    }

    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool wantInputs) const override { return wantInputs ? juce::StringArray() : outputs; }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice*, bool) const override { return -1; }
    bool hasSeparateInputsAndOutputs() const override { return true; }
    juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override { return nullptr; }

private:
    const juce::StringArray outputs;
};
} // namespace

TEST_CASE ("A driver chosen in vain leaves what plays, and the device chosen last as the one kept")
{
    // JUCE takes a driver without a device for the user's choice: kept so, it would start Phazite without sound from then on.
    auto& engine = phazite::test::getEngineContext();
    auto& devices = OpenDevice::devices();
    const auto choose = [&engine] { return engine.chooseAudioDriver (VainDriver::name); };
    const juce::String why ("No device of Phazite Vain Driver opened.");

    for (const auto listsOutput : { false, true })
    {
        CAPTURE (listsOutput);
        auto driver = std::make_unique<VainDriver> (listsOutput);
        const juce::ScopeGuard gone { [&devices, added = driver.get()] { devices.removeAudioDeviceType (added); } };
        devices.addAudioDeviceType (std::move (driver));
        const OpenDevice open;
        REQUIRE (engine.chooseBufferSize (256).isEmpty()); // a choice, which the manager keeps
        const auto kept = getKeptSetup();

        // While a device plays: it plays again after, or on, not even closed for a driver that lists none.
        phazite::test::TestAudioDevice::findIn (devices)->setInputLatency (7); // which tells it from one made anew
        CHECK (choose() == why);
        CHECK (engine.getAudioOutput().isOpen);
        CHECK (engine.getAudioOutput().bufferSamples == 256);
        CHECK (engine.getAudioChoices().driver == phazite::test::TestAudioDevice::typeName);
        CHECK (devices.getCurrentAudioDevice()->getInputLatencyInSamples() == (listsOutput ? 0 : 7));
        CHECK (getKeptSetup() == kept);

        // While none is open, as where none opened at the start: there is nothing to go back to.
        REQUIRE (devices.setAudioDeviceSetup ({}, false).isEmpty());
        REQUIRE_FALSE (engine.getAudioOutput().isOpen);
        CHECK (choose() == why);
        CHECK_FALSE (engine.getAudioOutput().isOpen);
        CHECK (getKeptSetup() == kept);
    }
}

TEST_CASE ("Without a device open, the settings say so, and offer only the driver and the device")
{
    TestAudioDeviceType::close (OpenDevice::devices());
    SettingsScreen s;
    CHECK (s.panel.getDelayText().startsWith ("No audio output is open"));
    CHECK (s.panel.getWarning().isEmpty());

    for (const auto* title : { "Sample Rate", "Buffer Size", "Output Channels", "Input Channels", "Test Sound" })
    {
        INFO (title);
        CHECK_FALSE (s.row (title).isVisible());
    }

    CHECK (s.row ("Delay").isVisible());
    phazite::test::checkChildrenApart (*s.panel.getList().getViewedComponent());
}

TEST_CASE ("A device that asks for no more blocks is no output, until it asks again or is chosen anew")
{
    // As JUCE's ALSA leaves a device that was unplugged or whose sound server went: open and playing, by its own account.
    const OpenDevice open;
    SettingsScreen s;
    auto& engine = s.screen.services.engineContext;
    auto& host = getPlaybackHost (engine);
    auto& output = s.control<juce::ComboBox> ("Output Device");
    auto& status = s.screen.shell.getStatusBar();

    const auto findDevice = [] { return phazite::test::TestAudioDevice::findIn (OpenDevice::devices()); };
    const auto playBlock = [&findDevice]
    {
        juce::AudioBuffer<float> block (2, 480);
        block.clear();
        findDevice()->process (block);
    };
    const auto lookFor = [&host] (int looks)
    {
        for (int i = 0; i < looks; ++i)
            host.lookWhetherDeviceAsks();

        phazite::test::dispatchPendingMessages();
    };
    constexpr auto twoSeconds = phazite::PlaybackHost::looksUntilSilent;

    // One that hasn't asked for any since it started may take its time.
    lookFor (2 * twoSeconds);
    CHECK (engine.getAudioOutput().isOpen);

    // One that did, and then no more: every place that shows the output says that there is none.
    playBlock();
    lookFor (1);
    CHECK (engine.getAudioOutput().isOpen);
    lookFor (twoSeconds);
    REQUIRE (findDevice()->isOpen());
    CHECK_FALSE (engine.getAudioOutput().isOpen);
    CHECK_FALSE (engine.getAudioChoices().isOpen);
    CHECK (output.getText() == "None");
    CHECK_FALSE (s.row ("Sample Rate").isVisible());
    CHECK (s.panel.getDelayText().startsWith ("No audio output is open"));
    CHECK (status.getAudioText() == "No audio output");
    CHECK (s.screen.shell.getHintBar().getAlert().startsWith ("No audio output"));

    // It asks again (its server has something to play through again): it plays as before.
    playBlock();
    lookFor (1);
    CHECK (engine.getAudioOutput().isOpen);
    CHECK (output.getText() == "Test");
    CHECK (s.row ("Sample Rate").isVisible());
    CHECK (status.getAudioText() != "No audio output");
    CHECK (s.screen.shell.getHintBar().getAlert().isEmpty());

    // Silent once more, and chosen in the list, where none is: it opens anew.
    lookFor (twoSeconds);
    REQUIRE (output.getText() == "None");
    s.pick ("Output Device", "Test");
    CHECK (s.row ("Output Device").getNote().isEmpty());
    CHECK (engine.getAudioOutput().isOpen);
    CHECK (output.getText() == "Test");
}

TEST_CASE ("A device that nothing is connected to is no output, until something is")
{
    // JUCE's JACK device, disconnected in a patchbay, starts again with none of its channels open and asks for no block.
    const OpenDevice open;
    SettingsScreen s;
    auto& engine = s.screen.services.engineContext;
    auto& host = getPlaybackHost (engine);
    auto* const device = phazite::test::TestAudioDevice::findIn (OpenDevice::devices());
    REQUIRE (device != nullptr);
    const auto lookForTwoSeconds = [&host]
    {
        for (int i = 0; i < phazite::PlaybackHost::looksUntilSilent; ++i)
            host.lookWhetherDeviceAsks();

        phazite::test::dispatchPendingMessages();
    };

    device->reconnect (0);
    REQUIRE (device->isPlaying());
    lookForTwoSeconds();
    CHECK_FALSE (engine.getAudioOutput().isOpen);
    CHECK (s.screen.shell.getStatusBar().getAudioText() == "No audio output");

    // Connected again, it starts again, and may take its time to ask for its first block.
    device->reconnect (2);
    lookForTwoSeconds();
    CHECK (engine.getAudioOutput().isOpen);
    CHECK (s.screen.shell.getStatusBar().getAudioText() != "No audio output");

    // Its outputs chosen by hand, and nothing connected to them any more: an input chosen then opens the device with outputs to
    // play through. JUCE took its setup, without a channel by now, for no output wanted, from then on.
    auto byHand = OpenDevice::devices().getAudioDeviceSetup();
    byHand.useDefaultOutputChannels = false;
    REQUIRE (OpenDevice::devices().setAudioDeviceSetup (byHand, true).isEmpty());
    device->reconnect (0);
    lookForTwoSeconds();
    REQUIRE_FALSE (engine.getAudioOutput().isOpen);
    CHECK (engine.chooseAudioInput ("Test").isEmpty());
    CHECK (engine.getAudioOutput().isOpen);
    CHECK (engine.getAudioChoices().outputPairsOn == juce::Array<bool> { true });
}

TEST_CASE ("A device that closed by itself, as JACK's does when its server goes, is no output, and opens again once chosen")
{
    const OpenDevice open;
    auto* device = phazite::test::TestAudioDevice::findIn (OpenDevice::devices());
    REQUIRE (device != nullptr);
    device->close(); // the device manager holds it still, and takes the same setup for no change

    SettingsScreen s;
    auto& engine = s.screen.services.engineContext;
    REQUIRE_FALSE (engine.getAudioOutput().isOpen);
    CHECK (s.control<juce::ComboBox> ("Output Device").getText() == "None");
    s.pick ("Output Device", "Test");
    CHECK (s.row ("Output Device").getNote().isEmpty());
    CHECK (engine.getAudioOutput().isOpen);
    CHECK (s.control<juce::ComboBox> ("Output Device").getText() == "Test");
}
