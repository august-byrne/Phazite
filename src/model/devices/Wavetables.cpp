// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Wavetables.h"
#include "devices/wavetable/FactoryWavetables.h"
#include "internal/DeviceFiles.h"
#include "model/arrangement/internal/Import.h"
#include "model/base/Utf8.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h"
#include "model/playback/internal/PlaybackSession.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace phazite
{
namespace
{
    using devices::Synth;

    juce::String getStepName (const juce::String& table, int osc)
    {
        return "Put " + table + " on Osc " + juce::String (osc + 1);
    }

    // A synth's sounds in the song (none while nothing was ever set: its defaults), if the device is one and the
    // oscillator is one of its oscillators.
    std::optional<DeviceValue> findOscillatorSounds (const Song& song, DeviceID id, int osc)
    {
        const auto* device = findDevice (song, id);

        if (device == nullptr || device->form != DeviceValue::Form::own || device->type != Synth::typeID
            || ! juce::isPositiveAndBelow (osc, Synth::numOscillators))
            return {};

        return *device;
    }

    // A synth's sound by its property, from its value or from a SOUNDS element (what the synth's loader takes).
    juce::String readSoundText (const DeviceValue& device, const juce::Identifier& property)
    {
        return getDeviceSound (device, property);
    }

    juce::String readSoundText (const juce::ValueTree& sounds, const juce::Identifier& property)
    {
        return readSoundsProperty (sounds, property);
    }

    template <typename Sounds>
    juce::File getTableFile (const Song& song, const Sounds& sounds, int osc)
    {
        return findProjectFile (song, readSoundText (sounds, schema::getOscillatorWavetableFile (osc)));
    }

    template <typename Sounds>
    int getFactoryTable (const Sounds& sounds, int osc)
    {
        return std::max (0, devices::findFactoryWavetable (readSoundText (sounds, schema::getOscillatorWavetable (osc)).toStdString()));
    }

    // At most this much of a sound becomes a table: 256 frames of 8192 samples.
    constexpr juce::int64 longestSound = (juce::int64) devices::Wavetable::maxFrames * 8192;

    // The frame length a WAV file's 'clm ' chunk gives, as Serum writes it ("<!>2048" and more), or 0 if it has none.
    int findSerumFrameLength (const juce::File& file)
    {
        if (! file.hasFileExtension ("wav"))
            return 0;

        juce::FileInputStream in (file);
        char id[4] = {};

        if (! in.openedOk() || in.read (id, 4) != 4 || juce::String (id, 4) != "RIFF")
            return 0;

        in.readInt(); // the file's length

        if (in.read (id, 4) != 4 || juce::String (id, 4) != "WAVE")
            return 0;

        while (! in.isExhausted())
        {
            if (in.read (id, 4) != 4)
                return 0;

            const auto size = (juce::int64) (juce::uint32) in.readInt();

            if (juce::String (id, 4) != "clm ")
            {
                in.skipNextBytes (size + (size & 1)); // chunks are padded to even lengths
                continue;
            }

            juce::MemoryBlock text;
            in.readIntoMemoryBlock (text, std::min (size, (juce::int64) 64));
            const auto value = text.toString().fromFirstOccurrenceOf ("<!>", false, false).initialSectionContainingOnly ("0123456789");
            return value.isEmpty() ? 0 : value.getIntValue();
        }

        return 0;
    }

    // A sound file read as a wavetable, each time it is asked.
    std::shared_ptr<const devices::Wavetable> readTableFile (const juce::File& file)
    {
        const auto reader = makeAudioReader (file);

        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            return {};

        const auto length = (int) std::min (reader->lengthInSamples, longestSound);
        const auto channels = (int) std::min (reader->numChannels, 2u);
        juce::AudioBuffer<float> audio (channels, length);

        if (! reader->read (&audio, 0, length, 0, true, channels > 1))
            return {};

        clearWhatIsNotSound (audio);
        std::vector<float> mono ((size_t) length, 0.0f);

        for (int channel = 0; channel < channels; ++channel)
            for (int i = 0; i < length; ++i)
                mono[(size_t) i] += audio.getSample (channel, i) / (float) channels;

        return devices::Wavetable::fromSound (file.getFileNameWithoutExtension(), mono, findSerumFrameLength (file));
    }
} // namespace

std::shared_ptr<const devices::Wavetable> readWavetable (const juce::File& file)
{
    // Each file read once, while anything holds what was read, by its path, its size and when it was last written, as a
    // sampler's sound is (readSampleSound()): a synth loaded again (an undo that puts its sounds back, a song applied) gets
    // the same table back, which it doesn't take anew.
    struct FileKey
    {
        juce::String path;
        juce::int64 size = 0, written = 0;

        bool operator< (const FileKey& other) const
        {
            return std::tie (path, size, written) < std::tie (other.path, other.size, other.written);
        }
    };

    static std::map<FileKey, std::weak_ptr<const devices::Wavetable>> read; // message thread
    const auto start = startFileRead();
    const FileKey key { file.getFullPathName(), file.getSize(), file.getLastModificationTime().toMilliseconds() };

    // The file as read here, or as what is kept was read, known to the record of files from now on (readSampleSound()).
    takeFileIdentity (file, makeFoundIdentity (file, key.size, key.written, start));

    if (const auto found = read.find (key); found != read.end())
        if (auto table = found->second.lock())
            return table;

    auto table = readTableFile (file);

    if (table == nullptr)
        return {};

    // Forget what nothing holds any more.
    for (auto each = read.begin(); each != read.end();)
        each = each->second.expired() ? read.erase (each) : std::next (each);

    read[key] = table;
    return table;
}

bool isSynth (const Song& song, DeviceID id)
{
    return findOscillatorSounds (song, id, 0).has_value();
}

juce::String getWavetableName (const Song& song, DeviceID id, int osc)
{
    const auto sounds = findOscillatorSounds (song, id, osc);

    if (! sounds.has_value())
        return {};

    if (const auto file = getTableFile (song, *sounds, osc); file != juce::File())
        return file.getFileNameWithoutExtension();

    const auto name = devices::getFactoryWavetableNames()[(size_t) getFactoryTable (*sounds, osc)];
    return juce::String::fromUTF8 (name.data(), (int) name.size());
}

bool hasWavetableFile (const Song& song, DeviceID id, int osc)
{
    const auto sounds = findOscillatorSounds (song, id, osc);
    return sounds.has_value() && getTableFile (song, *sounds, osc) != juce::File();
}

std::shared_ptr<const devices::Wavetable> getWavetable (const Song& song, DeviceID id, int osc)
{
    const auto sounds = findOscillatorSounds (song, id, osc);

    if (! sounds.has_value())
        return nullptr;

    // What the engine plays, while it plays the song.
    if (const auto* session = findPlayingSession (song))
        if (const auto* node = session->getPlayer().findDevice ((std::int64_t) id.getRaw()))
            if (const auto* synth = dynamic_cast<const Synth*> (&node->getRunner().getProcessor()))
                return synth->getTable (osc);

    // Else what its sounds name: a file read once while it stays the same, or a factory table.
    if (const auto file = getTableFile (song, *sounds, osc); file.existsAsFile())
    {
        // The last few read, the one used last at the back: an editor shows a synth's three oscillators at most, so that a
        // project's many tables, or a browser's worth tried one after another, aren't all kept.
        struct Read
        {
            juce::String path;
            juce::Time written;
            std::shared_ptr<const devices::Wavetable> table;
        };

        constexpr size_t kept = 8;
        static std::vector<Read> read; // message thread
        const auto path = file.getFullPathName();
        const auto written = file.getLastModificationTime();
        auto found = std::find_if (read.begin(), read.end(), [&path] (const Read& each) { return each.path == path; });
        auto entry = found != read.end() ? *found : Read { path, {}, nullptr };

        if (found != read.end())
            read.erase (found);

        if (entry.table == nullptr || entry.written != written)
            entry = { path, written, readWavetable (file) };

        if (read.size() >= kept)
            read.erase (read.begin());

        read.push_back (entry);

        if (entry.table != nullptr)
            return entry.table;
    }

    return devices::getFactoryWavetable (getFactoryTable (*sounds, osc));
}

void setFactoryWavetable (Song& song, DeviceID id, int osc, int index)
{
    const auto names = devices::getFactoryWavetableNames();

    if (! isSynth (song, id) || ! juce::isPositiveAndBelow (osc, Synth::numOscillators)
        || ! juce::isPositiveAndBelow (index, (int) names.size()))
        return;

    const auto name = juce::String::fromUTF8 (names[(size_t) index].data(), (int) names[(size_t) index].size());

    if (! hasWavetableFile (song, id, osc) && getWavetableName (song, id, osc) == name)
        return;

    const UndoStep step (song, getStepName (name, osc));
    setDeviceSound (song, id, schema::getOscillatorWavetableFile (osc), {});
    const auto kept = devices::getFactoryWavetableIDs()[(size_t) index]; // the name projects keep it by
    setDeviceSound (song, id, schema::getOscillatorWavetable (osc), phazite::toString (kept));
}

bool setWavetableFile (Song& song, DeviceID id, int osc, const juce::File& file)
{
    if (! isSynth (song, id) || ! juce::isPositiveAndBelow (osc, Synth::numOscillators) || ! file.existsAsFile()
        || getFileKind (file) != FileKind::audio)
        return false;

    const auto copy = copyIntoProject (song, file);
    const UndoStep step (song, getStepName (copy.getFileNameWithoutExtension(), osc));
    setDeviceSound (song, id, schema::getOscillatorWavetableFile (osc), getProjectPath (song, copy));
    return true;
}

void loadOscillatorTable (Synth& synth, const Song& song, const juce::ValueTree& sounds, int osc)
{
    // A file that is gone or can't be read leaves the oscillator on its factory table.
    if (const auto file = getTableFile (song, sounds, osc); file.existsAsFile())
    {
        if (auto table = readWavetable (file))
        {
            synth.setTable (osc, std::move (table));
            return;
        }
    }

    synth.setTable (osc, devices::getFactoryWavetable (getFactoryTable (sounds, osc)));
}
} // namespace phazite
