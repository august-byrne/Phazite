// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ReverbSound.h"
#include "internal/DeviceFiles.h"
#include "internal/Parameters.h"
#include "model/arrangement/internal/Import.h"
#include "model/base/MainThread.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h" // setDeviceSound()

#include <juce_core/juce_core.h>

#include <PhaziteText/model-devices.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <map>
#include <tuple>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::devices;

namespace
{
    using devices::Reverb;

    juce::File getImpulseFile (const Song& song, DeviceID id)
    {
        const auto* device = findDevice (song, id);
        return device != nullptr ? findProjectFile (song, getDeviceSound (*device, schema::samplerSampleFile)) : juce::File();
    }

    // A file as what is read is kept by: its path, its size and when it was last written.
    struct FileKey
    {
        juce::String path;
        juce::int64 size = 0, written = 0;

        bool operator< (const FileKey& other) const
        {
            return std::tie (path, size, written) < std::tie (other.path, other.size, other.written);
        }
        bool operator== (const FileKey& other) const
        {
            return std::tie (path, size, written) == std::tie (other.path, other.size, other.written);
        }
    };

    FileKey makeKey (const juce::File& file)
    {
        return { file.getFullPathName(), file.getSize(), file.getLastModificationTime().toMilliseconds() };
    }

    // What was read, kept while anything holds it; and the sound a drop read, held as its copy's until the first ask for it
    // (the engine's, as it loads the reverb's sound), so that it isn't read again. Message thread.
    struct Kept
    {
        std::map<FileKey, std::weak_ptr<const devices::impulse::Sound>> read;
        std::shared_ptr<const devices::impulse::Sound> dropped;
    };

    Kept& getKept()
    {
        static Kept kept;
        return kept;
    }

    void forgetUnheld (Kept& kept)
    {
        for (auto each = kept.read.begin(); each != kept.read.end();)
            each = each->second.expired() ? kept.read.erase (each) : std::next (each);
    }

    std::atomic<int> decodedAll { 0 }, decodedOnMessageThread { 0 };
} // namespace

bool isReverb (const Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);
    return device != nullptr && device->form == DeviceValue::Form::own && device->type == Reverb::typeID;
}

juce::String getImpulseName (const Song& song, DeviceID id)
{
    if (! isReverb (song, id))
        return {};

    const auto file = getImpulseFile (song, id);
    return file != juce::File() ? file.getFileNameWithoutExtension() : juce::String();
}

bool setImpulseFile (Song& song, DeviceID id, const juce::File& file)
{
    if (! isReverb (song, id) || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    return setImpulseFile (song, id, file, readImpulseSound (file));
}

bool setImpulseFile (Song& song, DeviceID id, const juce::File& file, std::shared_ptr<const devices::impulse::Sound> sound)
{
    if (sound == nullptr || ! isReverb (song, id) || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    const auto copy = copyIntoProject (song, file);

    // The sound as the project's copy's, which the engine asks for next: the copy is the file as it was read.
    if (copy != file)
        keepImpulseSound (copy, sound);

    const UndoStep step (song, words::steps::putOnReverb (copy.getFileNameWithoutExtension()));
    setDeviceSound (song, id, schema::samplerSampleFile, getProjectPath (song, copy));

    const Song::ManyValuesSetByHand many (song); // no automation writes them
    const auto& decayInfo = Reverb::info.parameters[Reverb::decay];
    const auto seconds = std::min ((double) sound->audio.getNumSamples() / sound->sampleRate, devices::impulse::longestSeconds);
    const auto decay = std::max (getValueSetByHand (song, { id, "decay" }),
                                 std::min (decayInfo.maximum, (float) (seconds / (1.0 - devices::impulse::decayFadeShare))));
    setValueSetByHand (song, { id, "mode" }, (float) Reverb::impulse);
    setValueSetByHand (song, { id, "source" }, (float) devices::impulse::Source::sound);
    setValueSetByHand (song, { id, "decay" }, decay);
    return true;
}

std::shared_ptr<const devices::impulse::Sound> decodeImpulseSound (const juce::File& file)
{
    decodedAll.fetch_add (1);

    if (isMainThread())
        decodedOnMessageThread.fetch_add (1);

    const auto reader = makeAudioReader (file);

    if (reader == nullptr || reader->lengthInSamples <= 0)
        return {};

    auto sound = std::make_shared<devices::impulse::Sound>();
    const auto length = (int) std::min (reader->lengthInSamples, (juce::int64) (longestImpulseReadSeconds * reader->sampleRate));
    sound->audio.setSize (juce::jlimit (1, 2, (int) reader->numChannels), length);
    sound->sampleRate = reader->sampleRate;

    if (! reader->read (&sound->audio, 0, length, 0, true, true))
        return {};

    clearWhatIsNotSound (sound->audio);
    return sound;
}

void keepImpulseSound (const juce::File& copy, std::shared_ptr<const devices::impulse::Sound> sound)
{
    auto& kept = getKept();
    forgetUnheld (kept);
    kept.read[makeKey (copy)] = sound;
    kept.dropped = std::move (sound);
}

ImpulseDecodes countImpulseDecodes() noexcept
{
    return { .all = decodedAll.load(), .onMessageThread = decodedOnMessageThread.load() };
}

std::shared_ptr<const devices::impulse::Sound> readImpulseSound (const juce::File& file)
{
    auto& kept = getKept();
    const auto start = startFileRead();
    const auto key = makeKey (file);

    // As the sampler's sounds (SamplerSound.cpp: readSampleSound()), the file as it is read here is what the record of files
    // knows of it from now on.
    takeFileIdentity (file, makeFoundIdentity (file, key.size, key.written, start));

    if (const auto found = kept.read.find (key); found != kept.read.end())
    {
        if (auto sound = found->second.lock())
        {
            if (kept.dropped == sound)
                kept.dropped = nullptr; // asked for: those who asked hold it now

            return sound;
        }
    }

    auto sound = decodeImpulseSound (file);

    if (sound == nullptr)
        return {};

    // Forget what nothing holds any more.
    forgetUnheld (kept);
    kept.read[key] = sound;
    return sound;
}

std::shared_ptr<const devices::impulse::Sound> getImpulseSound (const Song& song, DeviceID id)
{
    if (! isReverb (song, id))
        return {};

    const auto file = getImpulseFile (song, id);
    return file.existsAsFile() ? readImpulseSound (file) : nullptr;
}

void loadReverbSound (Reverb& reverb, const Song& song, const DeviceValue& sounds)
{
    const auto file = findProjectFile (song, getDeviceSound (sounds, schema::samplerSampleFile));
    reverb.setSound (file.existsAsFile() ? readImpulseSound (file) : nullptr);
}
} // namespace phazite
