// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio devices as Phazite chooses and describes them (src/player/engine/AudioDevices.h): the buffer a low-latency setup
// takes, which outputs are Bluetooth, and Linux's drivers, which are asked again for their devices.
#include "PlainFolder.h"
#include "TestHelpers.h"
#include "player/engine/AudioDevices.h"

#include <cstdlib>
#include <memory>

#if JUCE_LINUX
namespace
{
// ALSA with a configuration of the test's own, never the computer's, and Phazite's driver for it.
class OwnAlsa
{
public:
    OwnAlsa()
    {
        configure ({});
        setenv ("ALSA_CONFIG_PATH", file.getFullPathName().toRawUTF8(), 1);
        drivers.add (juce::AudioIODeviceType::createAudioIODeviceType_ALSA());
        REQUIRE (drivers[0] != nullptr);
        phazite::makeAlsaLookAgain (drivers);
        REQUIRE (drivers.size() == 1);
    }

    ~OwnAlsa() { unsetenv ("ALSA_CONFIG_PATH"); }

    OwnAlsa (const OwnAlsa&) = delete;
    OwnAlsa& operator= (const OwnAlsa&) = delete;

    void configure (const juce::String& text) const { REQUIRE (file.replaceWithText (text)); }
    juce::AudioIODeviceType& getDriver() const { return *drivers[0]; }

private:
    const phazite::test::PlainFolder folder;
    const juce::File file { folder.folder.getChildFile ("alsa.conf") };
    juce::OwnedArray<juce::AudioIODeviceType> drivers;
};

const juce::String speakers ("pcm.speakers { type null hint { show on description \"Speakers\" } }\n");
} // namespace
#endif

TEST_CASE ("A low-latency setup takes the largest buffer from 128 to 256 samples that a device offers")
{
    CHECK (phazite::chooseLowLatencyBufferSize ({ 64, 128, 192, 256, 384, 480 }) == 256);
    CHECK (phazite::chooseLowLatencyBufferSize ({ 96, 144, 192, 240, 288 }) == 240);
    CHECK (phazite::chooseLowLatencyBufferSize ({ 64, 128 }) == 128);
    CHECK_FALSE (phazite::chooseLowLatencyBufferSize ({ 480, 960 }).has_value()); // Windows' shared mode at 48 kHz
    CHECK_FALSE (phazite::chooseLowLatencyBufferSize ({ 32, 64 }).has_value());
    CHECK_FALSE (phazite::chooseLowLatencyBufferSize ({}).has_value());
}

TEST_CASE ("Bluetooth outputs are told by their device, or else by their name")
{
    CHECK (phazite::isBluetoothName ("Headset (Wireless Headphones Hands-Free AG Audio)"));
    CHECK (phazite::isBluetoothName ("bluez_output.00_00_00_00_00_00.a2dp-sink"));
    CHECK (phazite::isBluetoothName ("Bluetooth Speaker"));
    CHECK_FALSE (phazite::isBluetoothName ("Speakers (Realtek(R) Audio)"));
    CHECK_FALSE (phazite::isBluetoothName ("Focusrite USB ASIO"));

    // A device that Windows doesn't list by that name goes by the name, as ASIO drivers always do.
    CHECK_FALSE (phazite::isBluetoothOutput ("Windows Audio", "No Such Output 1234"));
    CHECK (phazite::isBluetoothOutput ("Windows Audio", "No Such Bluetooth Output"));
    CHECK_FALSE (phazite::isBluetoothOutput ("ASIO", "Realtek ASIO"));
}

TEST_CASE ("Linux's drivers don't tell of their devices, and ALSA's are looked for again once it is told to")
{
    CHECK_FALSE (phazite::tellsOfDevices ("ALSA"));
    CHECK_FALSE (phazite::tellsOfDevices ("JACK"));
    CHECK (phazite::tellsOfDevices ("Windows Audio"));
    CHECK (phazite::tellsOfDevices ("ASIO"));

#if JUCE_LINUX
    // One device, and another plugged in later.
    const OwnAlsa own;
    auto& alsa = own.getDriver();
    CHECK (alsa.getTypeName() == "ALSA");

    own.configure (speakers);
    alsa.scanForDevices();
    CHECK (alsa.getDeviceNames (false).joinIntoString (", ") == "Speakers");
    const std::unique_ptr<juce::AudioIODevice> device (alsa.createDevice ("Speakers", {}));
    REQUIRE (device != nullptr);

    own.configure (speakers + "pcm.interface { type null hint { show on description \"USB Interface\" } }\n");
    alsa.scanForDevices();
    CHECK (alsa.getDeviceNames (false).size() == 1); // JUCE's manager asks twice as Phazite starts, which looks once
    phazite::lookAgain (alsa);
    const auto outputs = alsa.getDeviceNames (false);
    CHECK (outputs.size() == 2);
    CHECK (outputs.contains ("USB Interface"));
    CHECK (outputs[alsa.getIndexOfDevice (device.get(), false)] == "Speakers"); // one made before is still found
#endif
}

#if JUCE_LINUX
TEST_CASE ("ALSA's default output stays listed while it can't be opened, and is looked for again as it is to be")
{
    // Where no sound server is ALSA's default, JUCE lists it only if it opens as it looks. A sound card that plays one program
    // at a time doesn't while Phazite plays on it, and the audio settings, which look as they open, lost the output Phazite
    // had just played on.
    const OwnAlsa own;
    auto& alsa = own.getDriver();
    const juce::String opens ("pcm.default { type null }\n"), isTaken ("pcm.default { type hw card 31 }\n"); // a card there isn't
    const auto getNames = [&alsa] (bool inputs) { return alsa.getDeviceNames (inputs).joinIntoString (", "); };

    own.configure (opens + speakers);
    alsa.scanForDevices();
    REQUIRE (getNames (false) == "Default ALSA Output, Speakers");
    REQUIRE (getNames (true) == "Default ALSA Input, Speakers");
    const std::unique_ptr<juce::AudioIODevice> first (alsa.createDevice ("Default ALSA Output", {})),
        second (alsa.createDevice ("Speakers", {}));
    REQUIRE (first != nullptr);
    REQUIRE (second != nullptr);

    own.configure (isTaken + speakers);
    phazite::lookAgain (alsa);
    CHECK (getNames (false) == "Default ALSA Output, Speakers");
    CHECK (getNames (true) == "Default ALSA Input, Speakers");
    CHECK (alsa.getDefaultDeviceIndex (false) == 0);
    CHECK (alsa.getIndexOfDevice (first.get(), false) == 0);
    CHECK (alsa.getIndexOfDevice (second.get(), false) == 1);
    CHECK (alsa.getIndexOfDevice (nullptr, false) == -1);

    // Another program's still: none, and not the other half alone, which JUCE would open.
    CHECK (std::unique_ptr<juce::AudioIODevice> (alsa.createDevice ("Default ALSA Output", {})) == nullptr);
    CHECK (std::unique_ptr<juce::AudioIODevice> (alsa.createDevice ("Speakers", "Default ALSA Input")) == nullptr);

    // Free again, as it is once JUCE's device manager has let go of the device before.
    own.configure (opens + speakers);
    const std::unique_ptr<juce::AudioIODevice> again (alsa.createDevice ("Default ALSA Output", {}));
    REQUIRE (again != nullptr);
    CHECK (again->getName() == "Default ALSA Output");
}
#endif
