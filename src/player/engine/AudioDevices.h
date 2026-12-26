// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio devices as Phazite chooses and describes them (docs/design.md, section 20): whether an output is Bluetooth,
// the low-latency setup a first run picks, and Linux's drivers, which don't tell of their devices. Message thread only.
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <optional>

namespace phazite
{
// JUCE's name for Windows' shared mode with small buffers (IAudioClient3), which Windows 10 and later offer.
// JUCE workaround W9 (docs/juce-workarounds.md).
// not user text: JUCE's name, compared with the driver's
inline constexpr const char* lowLatencyDeviceType = "Windows Audio (Low Latency Mode)";

// About how much a Bluetooth output adds, in milliseconds, which no driver reports: what the window says of it.
inline constexpr int bluetoothDelayLeast = 150, bluetoothDelayMost = 250;

// Whether an output plays through Bluetooth, whose own delay (above) no driver reports. On Windows, the
// audio endpoint of that name is asked whether its device hangs off a Bluetooth link; elsewhere, or for a device Windows
// doesn't list by that name, isBluetoothName() decides.
bool isBluetoothOutput (const juce::String& deviceType, const juce::String& deviceName);
bool isBluetoothName (const juce::String& deviceName);

// The buffer a low-latency setup uses, of the sizes a device offers: the largest from 128 to 256 samples, or none.
std::optional<int> chooseLowLatencyBufferSize (const juce::Array<int>& available);

// For a first run (no audio setup saved yet): Windows' Low Latency Mode with chooseLowLatencyBufferSize()'s buffer, on
// the default output, where it offers one; otherwise the setup it had. Either way the setup becomes the chosen one, which
// Phazite's settings keep (internal/AudioIO.h: getSaved()), so later starts keep it. Returns whether it switched to Low
// Latency Mode.
bool chooseLowLatencySetup (juce::AudioDeviceManager&);

// Whether a driver of JUCE's, by its name, tells of the devices plugged in and pulled out. Linux's, ALSA and JACK, don't: what
// is new is known once it is looked for (EngineContext::lookForAudioDevices()). JUCE workaround W94 (docs/juce-workarounds.md).
bool tellsOfDevices (const juce::String& driver);

// In the drivers a device manager made, puts one that can look for its devices again in the place of JUCE's for ALSA, which
// looks once alone; lookAgain() has a driver do so. JUCE workaround W94 (docs/juce-workarounds.md).
void makeAlsaLookAgain (juce::OwnedArray<juce::AudioIODeviceType>& drivers);
void lookAgain (juce::AudioIODeviceType& driver);

// Sets a device manager up, as the user's choice, which is kept, or not (setAudioDeviceSetup(), which every setup that Phazite
// makes goes through here). One that names no output channel takes the default ones: JUCE would take none for all that the app
// needs, and open no output any more. One without an output, an input alone, plays nothing and is never kept: JUCE would keep
// it in place of the output chosen last. JUCE workarounds W95 and W96 (docs/juce-workarounds.md).
juce::String setUpAudioDevice (juce::AudioDeviceManager&, juce::AudioDeviceManager::AudioDeviceSetup, bool isChosen);
} // namespace phazite
