// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioDevices.h"

#include <array>
#include <memory>

// Last, so that their macros can't change the headers above.
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h> // before the others, which use its types

 #include <cfgmgr32.h>
 #include <mmdeviceapi.h>
 #include <propidl.h>
#endif

namespace phazite
{
#if JUCE_WINDOWS
namespace
{
    // Releases a COM object as it goes.
    template <typename Object>
    struct Held
    {
        Object* object = nullptr;

        Held() = default;
        Held (const Held&) = delete;
        Held& operator= (const Held&) = delete;

        ~Held()
        {
            if (object != nullptr)
                object->Release();
        }

        Object* operator->() const noexcept { return object; }
    };

    // Windows' PKEY_Device_FriendlyName, defined here as JUCE's own audio code does, rather than taken from a library.
    const PROPERTYKEY friendlyNameKey { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };

    juce::String getFriendlyName (IMMDevice& endpoint)
    {
        Held<IPropertyStore> properties;

        if (FAILED (endpoint.OpenPropertyStore (STGM_READ, &properties.object)))
            return {};

        PROPVARIANT value;
        PropVariantInit (&value);
        juce::String name;

        if (SUCCEEDED (properties->GetValue (friendlyNameKey, &value)) && value.vt == VT_LPWSTR)
            name = juce::String (value.pwszVal);

        PropVariantClear (&value);
        return name;
    }

    // Whether an endpoint's device hangs off a Bluetooth link. Its device node is SWD\MMDEVAPI\<the endpoint's ID>, whose
    // parent is a Bluetooth audio profile's (BTHENUM for A2DP, BTHHFENUM for hands-free, BTHLE... for LE Audio) rather
    // than a sound card's (HDAUDIO, USB).
    bool hangsOffBluetooth (IMMDevice& endpoint)
    {
        LPWSTR id = nullptr;

        if (FAILED (endpoint.GetId (&id)))
            return false;

        const auto path = "SWD\\MMDEVAPI\\" + juce::String (id); // not user text: a device's path in Windows' tree
        CoTaskMemFree (id);

        DEVINST node = 0, parent = 0;
        WCHAR parentID[MAX_DEVICE_ID_LEN] {};

        if (CM_Locate_DevNodeW (&node, const_cast<DEVINSTID_W> (path.toWideCharPointer()), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS
            || CM_Get_Parent (&parent, node, 0) != CR_SUCCESS || CM_Get_Device_IDW (parent, parentID, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS)
            return false;

        return juce::String (parentID).startsWithIgnoreCase ("BTH");
    }

    // Whether the active output endpoint of this name is Bluetooth; nothing if Windows lists none by that name (JUCE numbers
    // devices that share a name, for one).
    std::optional<bool> isBluetoothEndpoint (const juce::String& name)
    {
        const auto initialised = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
        std::optional<bool> found;

        {
            Held<IMMDeviceEnumerator> enumerator;
            Held<IMMDeviceCollection> endpoints;
            UINT count = 0;

            if (SUCCEEDED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&enumerator.object)))
                && SUCCEEDED (enumerator->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &endpoints.object))
                && SUCCEEDED (endpoints->GetCount (&count)))
            {
                for (UINT i = 0; i < count && ! found.has_value(); ++i)
                {
                    Held<IMMDevice> endpoint;

                    if (SUCCEEDED (endpoints->Item (i, &endpoint.object)) && getFriendlyName (*endpoint.object) == name)
                        found = hangsOffBluetooth (*endpoint.object);
                }
            }
        }

        if (SUCCEEDED (initialised))
            CoUninitialize();

        return found;
    }
} // namespace
#endif

bool isBluetoothOutput (const juce::String& deviceType, const juce::String& deviceName)
{
#if JUCE_WINDOWS
    // Windows Audio, in any of its modes, and DirectSound name devices as Windows does; ASIO drivers name themselves.
    if (deviceType.startsWith ("Windows Audio") || deviceType == "DirectSound")
        if (const auto bluetooth = isBluetoothEndpoint (deviceName))
            return *bluetooth;
#else
    juce::ignoreUnused (deviceType);
#endif

    return isBluetoothName (deviceName);
}

bool isBluetoothName (const juce::String& deviceName)
{
    // Windows' hands-free endpoints and Linux's BlueZ devices say so, as some devices' own names do.
    for (const auto* word : { "bluetooth", "bluez", "hands-free", "a2dp" })
        if (deviceName.containsIgnoreCase (word))
            return true;

    return false;
}

std::optional<int> chooseLowLatencyBufferSize (const juce::Array<int>& available)
{
    std::optional<int> chosen;

    for (const auto size : available)
        if (size >= 128 && size <= 256 && (! chosen.has_value() || size > *chosen))
            chosen = size;

    return chosen;
}

bool chooseLowLatencySetup (juce::AudioDeviceManager& devices)
{
    if (devices.getCurrentAudioDevice() == nullptr)
        return false; // nothing opened: a later start tries again

    const auto previousType = devices.getCurrentAudioDeviceType();
    const auto previous = devices.getAudioDeviceSetup();
    auto offered = false;

    for (const auto* type : devices.getAvailableDeviceTypes())
        offered = offered || type->getTypeName() == lowLatencyDeviceType;

    if (offered && previousType != lowLatencyDeviceType)
    {
        // The same output and inputs in Low Latency Mode, if it offers a buffer small enough.
        devices.setCurrentAudioDeviceType (lowLatencyDeviceType, true);

        if (auto* device = devices.getCurrentAudioDevice())
        {
            if (const auto size = chooseLowLatencyBufferSize (device->getAvailableBufferSizes()))
            {
                auto setup = previous;
                setup.bufferSize = *size;

                if (setUpAudioDevice (devices, setup, true).isEmpty() && devices.getCurrentAudioDevice() != nullptr)
                    return true;
            }
        }

        devices.setCurrentAudioDeviceType (previousType, true);
    }

    // As it was, as the chosen setup.
    setUpAudioDevice (devices, previous, true);
    return false;
}

namespace
{
    // JUCE's names for Linux's drivers.
    constexpr const char *alsaName = "ALSA", *jackName = "JACK"; // not user text: compared with the drivers'

#if JUCE_LINUX || JUCE_BSD
    // JUCE's driver, which looks for its devices once, and made anew to look again. The devices it makes don't lean on it: one
    // that is open plays on.
    //
    // ALSA's default output and input, where nothing names them (no sound server's settings), JUCE lists only if it can open
    // them as it looks, which it can't while Phazite itself has the sound card to itself. Found once, they stay listed, and are
    // looked for again as one is to be opened: JUCE's device manager has let go of the device before by then.
    class AlsaDriver final : public juce::AudioIODeviceType
    {
    public:
        AlsaDriver()
            : juce::AudioIODeviceType (alsaName)
        {
        }

        void scanForDevices() override
        {
            alsa->scanForDevices();

            for (const auto isInput : { false, true })
                defaultFound[isInput] = defaultFound[isInput] || lists (getDefaultName (isInput), isInput);
        }

        void lookAgain()
        {
            alsa.reset(); // before the next is made: each sets where ALSA writes its errors, and as it goes sets it back
            alsa.reset (createAudioIODeviceType_ALSA());
            scanForDevices();
        }

        juce::StringArray getDeviceNames (bool inputs) const override
        {
            auto names = alsa->getDeviceNames (inputs);

            if (missesDefault (inputs))
                names.insert (0, getDefaultName (inputs)); // where JUCE lists it

            return names;
        }

        int getDefaultDeviceIndex (bool forInput) const override
        {
            return missesDefault (forInput) ? 0 : alsa->getDefaultDeviceIndex (forInput);
        }

        int getIndexOfDevice (juce::AudioIODevice* device, bool asInput) const override
        {
            const auto index = alsa->getIndexOfDevice (device, asInput);

            if (! missesDefault (asInput))
                return index;

            // JUCE's knows the default by its name alone now: a device's is its output's, or its input's if it has no output.
            const auto isDefault = index < 0 && device != nullptr && device->getName() == getDefaultName (asInput);
            return index >= 0 || isDefault ? index + 1 : index;
        }

        bool hasSeparateInputsAndOutputs() const override { return alsa->hasSeparateInputsAndOutputs(); }

        juce::AudioIODevice* createDevice (const juce::String& output, const juce::String& input) override
        {
            const auto isThere = [&] { return (output.isEmpty() || lists (output, false)) && (input.isEmpty() || lists (input, true)); };

            if (! isThere())
                lookAgain();

            // JUCE's would open the one of the two that is there by itself.
            return isThere() ? alsa->createDevice (output, input) : nullptr;
        }

    private:
        std::unique_ptr<juce::AudioIODeviceType> alsa { createAudioIODeviceType_ALSA() };
        std::array<bool, 2> defaultFound {}; // the output, the input

        static const char* getDefaultName (bool isInput) noexcept
        {
            return isInput ? "Default ALSA Input" : "Default ALSA Output"; // not user text: JUCE's names for them
        }

        bool lists (const juce::String& name, bool isInput) const { return alsa->getDeviceNames (isInput).contains (name); }
        bool missesDefault (bool isInput) const { return defaultFound[isInput] && ! lists (getDefaultName (isInput), isInput); }
    };
#endif
} // namespace

bool tellsOfDevices (const juce::String& driver)
{
    return driver != alsaName && driver != jackName;
}

void makeAlsaLookAgain (juce::OwnedArray<juce::AudioIODeviceType>& drivers)
{
#if JUCE_LINUX || JUCE_BSD
    for (int i = 0; i < drivers.size(); ++i)
        if (drivers[i]->getTypeName() == alsaName)
            drivers.set (i, new AlsaDriver());
#else
    juce::ignoreUnused (drivers);
#endif
}

void lookAgain (juce::AudioIODeviceType& driver)
{
#if JUCE_LINUX || JUCE_BSD
    if (auto* alsa = dynamic_cast<AlsaDriver*> (&driver))
        return alsa->lookAgain();
#endif

    driver.scanForDevices();
}

juce::String setUpAudioDevice (juce::AudioDeviceManager& devices, juce::AudioDeviceManager::AudioDeviceSetup setup, bool isChosen)
{
    setup.useDefaultOutputChannels = setup.useDefaultOutputChannels || setup.outputChannels.isZero();
    return devices.setAudioDeviceSetup (setup, isChosen && setup.outputDeviceName.isNotEmpty());
}
} // namespace phazite
