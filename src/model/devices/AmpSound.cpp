// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/AmpSound.h"
#include "internal/DeviceFiles.h"
#include "internal/Parameters.h"
#include "internal/ReverbSound.h" // a cabinet's response is read, and kept, as the Reverb's is
#include "model/arrangement/internal/Import.h"
#include "model/base/Json.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h" // setDeviceSound()

#include <PhaziteText/model-devices.h>

#include <iterator>
#include <map>
#include <tuple>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::devices;

namespace
{
    using devices::Amp;

    juce::File getAmpFile (const Song& song, DeviceID id, const juce::Identifier& property)
    {
        const auto* device = findDevice (song, id);
        return device != nullptr && isAmp (song, id) ? findProjectFile (song, getDeviceSound (*device, property)) : juce::File();
    }

    juce::String getAmpFileName (const Song& song, DeviceID id, const juce::Identifier& property)
    {
        const auto file = getAmpFile (song, id, property);
        return file != juce::File() ? file.getFileNameWithoutExtension() : juce::String();
    }

    // The captures read, by each file's path, its size and when it was last written, kept while anything holds them; and the one
    // a drop read, held as its copy's until the first ask for it (the engine's, as it loads the amp's), so that it isn't
    // read again. Message thread.
    using CaptureKey = std::tuple<juce::String, juce::int64, juce::int64>;

    struct KeptCaptures
    {
        std::map<CaptureKey, std::weak_ptr<const devices::amp::Capture>> read;
        std::shared_ptr<const devices::amp::Capture> dropped;
    };

    KeptCaptures& getKeptCaptures()
    {
        static KeptCaptures kept;
        return kept;
    }

    CaptureKey makeCaptureKey (const juce::File& file)
    {
        return { file.getFullPathName(), file.getSize(), file.getLastModificationTime().toMilliseconds() };
    }

    void forgetUnheldCaptures()
    {
        auto& read = getKeptCaptures().read;

        for (auto each = read.begin(); each != read.end();)
            each = each->second.expired() ? read.erase (each) : std::next (each);
    }
} // namespace

bool isAmp (const Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);
    return device != nullptr && device->form == DeviceValue::Form::own && device->type == Amp::typeID;
}

juce::String getCaptureName (const Song& song, DeviceID id)
{
    return getAmpFileName (song, id, schema::ampCaptureFile);
}

juce::String getCabinetName (const Song& song, DeviceID id)
{
    return getAmpFileName (song, id, schema::ampCabinetFile);
}

bool setCaptureFile (Song& song, DeviceID id, const juce::File& file)
{
    if (! isAmp (song, id) || ! file.existsAsFile() || getFileKind (file) != FileKind::capture)
        return false;

    return setCaptureFile (song, id, file, readCaptureFile (file));
}

bool setCaptureFile (Song& song, DeviceID id, const juce::File& file, std::shared_ptr<const devices::amp::Capture> capture)
{
    if (capture == nullptr || ! isAmp (song, id) || ! file.existsAsFile() || getFileKind (file) != FileKind::capture)
        return false;

    const auto copy = copyIntoProject (song, file);

    // The capture as the project's copy's, which the engine asks for next: the copy is the file as it was read.
    if (copy != file)
    {
        forgetUnheldCaptures();
        auto& kept = getKeptCaptures();
        kept.read[makeCaptureKey (copy)] = capture;
        kept.dropped = std::move (capture);
    }

    const UndoStep step (song, words::steps::putOnAmp (copy.getFileNameWithoutExtension()));
    setDeviceSound (song, id, schema::ampCaptureFile, getProjectPath (song, copy));
    return true;
}

bool setCabinetFile (Song& song, DeviceID id, const juce::File& file)
{
    if (! isAmp (song, id) || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    return setCabinetFile (song, id, file, readImpulseSound (file));
}

bool setCabinetFile (Song& song, DeviceID id, const juce::File& file, std::shared_ptr<const devices::impulse::Sound> sound)
{
    if (sound == nullptr || ! isAmp (song, id) || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    const auto copy = copyIntoProject (song, file);

    if (copy != file)
        keepImpulseSound (copy, std::move (sound));

    const UndoStep step (song, words::steps::putOnAmp (copy.getFileNameWithoutExtension()));
    setDeviceSound (song, id, schema::ampCabinetFile, getProjectPath (song, copy));

    const Song::ManyValuesSetByHand many (song); // no automation writes it
    setValueSetByHand (song, { id, "cabinet" }, 1.0f);
    return true;
}

void removeCapture (Song& song, DeviceID id)
{
    if (getCaptureName (song, id).isEmpty())
        return;

    const UndoStep step (song, words::steps::takeCaptureOff);
    setDeviceSound (song, id, schema::ampCaptureFile, {});
}

void removeCabinet (Song& song, DeviceID id)
{
    if (getCabinetName (song, id).isEmpty())
        return;

    const UndoStep step (song, words::steps::takeCabinetOff);
    setDeviceSound (song, id, schema::ampCabinetFile, {});
}

devices::amp::ReadCapture decodeCapture (const juce::MemoryBlock& bytes)
{
    const auto* text = static_cast<const char*> (bytes.getData());
    const auto size = (juce::int64) bytes.getSize();

    // Text alone, whole: a byte that is no character, or one of none among them, is no JSON.
    if (size <= 0 || size > largestCaptureBytes || ! juce::CharPointer_UTF8::isValidString (text, (int) size))
        return {};

    return devices::amp::readCapture (parseJson (juce::String::fromUTF8 (text, (int) size)));
}

devices::amp::ReadCapture decodeCapture (const juce::File& file)
{
    juce::MemoryBlock bytes;

    if (! file.existsAsFile() || file.getSize() > largestCaptureBytes || ! file.loadFileAsData (bytes))
        return {};

    return decodeCapture (bytes);
}

std::shared_ptr<const devices::amp::Capture> readCaptureFile (const juce::File& file)
{
    auto& kept = getKeptCaptures();
    const auto start = startFileRead();
    const auto key = makeCaptureKey (file);

    // As the Reverb's sounds (ReverbSound.cpp: readImpulseSound()), the file as it is read here is what the record of files
    // knows of it from now on.
    takeFileIdentity (file, makeFoundIdentity (file, std::get<1> (key), std::get<2> (key), start));

    if (const auto found = kept.read.find (key); found != kept.read.end())
    {
        if (auto capture = found->second.lock())
        {
            if (kept.dropped == capture)
                kept.dropped = nullptr; // asked for: those who asked hold it now

            return capture;
        }
    }

    auto read = decodeCapture (file);

    if (read.capture == nullptr)
        return {};

    forgetUnheldCaptures();
    kept.read[key] = read.capture;
    return read.capture;
}

std::shared_ptr<const devices::amp::Capture> getCapture (const Song& song, DeviceID id)
{
    const auto file = getAmpFile (song, id, schema::ampCaptureFile);
    return file.existsAsFile() ? readCaptureFile (file) : nullptr;
}

void loadAmpSounds (Amp& amp, const Song& song, const DeviceValue& device)
{
    const auto capture = findProjectFile (song, getDeviceSound (device, schema::ampCaptureFile));
    const auto cabinet = findProjectFile (song, getDeviceSound (device, schema::ampCabinetFile));
    amp.setCapture (capture.existsAsFile() ? readCaptureFile (capture) : nullptr);
    amp.setCabinet (cabinet.existsAsFile() ? readImpulseSound (cabinet) : nullptr);
}
} // namespace phazite
