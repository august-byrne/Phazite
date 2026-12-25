// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/DrumKit.h"
#include "devices/drums/FactoryDrums.h"
#include "internal/DeviceFiles.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h"

#include <PhaziteText/model-devices.h>
#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::devices;

namespace
{
    using devices::DrumSampler;
    static_assert (schema::drumPads == DrumSampler::numPads && schema::drumLayers == DrumSampler::numLayers);

    constexpr double longestSound = 30.0; // seconds of a file a pad plays at most

    // A sound file's first seconds, in mono or stereo, or nullptr if it can't be read. Each file read once, while anything
    // holds what was read, by its path, its size and when it was last written, as a sampler's sound is (readSampleSound()):
    // a pad loaded again (an undo that puts a sampler's sounds back, a song applied) gets the same sound back, which the
    // sampler doesn't take anew, so that its hits still ringing ring on (a new sound, though alike, fades them out).
    std::shared_ptr<const DrumSampler::Sound> readSound (const juce::File& file)
    {
        struct FileKey
        {
            juce::String path;
            juce::int64 size = 0, written = 0;

            bool operator< (const FileKey& other) const
            {
                return std::tie (path, size, written) < std::tie (other.path, other.size, other.written);
            }
        };

        static std::map<FileKey, std::weak_ptr<const DrumSampler::Sound>> read; // message thread
        const auto start = startFileRead();
        const FileKey key { file.getFullPathName(), file.getSize(), file.getLastModificationTime().toMilliseconds() };

        // The file as read here, or as what is kept was read, known to the record of files from now on (readSampleSound()).
        takeFileIdentity (file, makeFoundIdentity (file, key.size, key.written, start));

        if (const auto found = read.find (key); found != read.end())
            if (auto sound = found->second.lock())
                return sound;

        const auto reader = makeAudioReader (file);

        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return {};

        auto sound = std::make_shared<DrumSampler::Sound>();
        const auto length = (int) std::min (reader->lengthInSamples, (juce::int64) (longestSound * reader->sampleRate));
        sound->audio.setSize (juce::jlimit (1, 2, (int) reader->numChannels), length);
        sound->sampleRate = reader->sampleRate;

        if (! reader->read (&sound->audio, 0, length, 0, true, true))
            return {};

        clearWhatIsNotSound (sound->audio);

        // Forget what nothing holds any more.
        for (auto each = read.begin(); each != read.end();)
            each = each->second.expired() ? read.erase (each) : std::next (each);

        read[key] = sound;
        return sound;
    }

    // A drum sampler's sound by its property, from its value (what the sampler's loader takes too).
    juce::String readSoundText (const DeviceValue& device, const juce::Identifier& property)
    {
        return getDeviceSound (device, property);
    }

    // The factory sound a pad's layer's sounds name, or else the pad's own in the default kit (its first layer's): -1 for
    // none, off the kit's sixteen pads.
    template <typename Sounds>
    int getFactorySound (const Sounds& sounds, int pad, int layer)
    {
        if (const auto named = devices::findFactoryDrum (readSoundText (sounds, schema::getPadSound (pad, layer)).toStdString());
            named >= 0)
            return named;

        const auto inKit = pad - DrumSampler::kitFirstNote;
        return layer == 0 && juce::isPositiveAndBelow (inKit, DrumSampler::kitPads) ? inKit : -1;
    }

    // The factory sound a pad's layer's sounds name, -1 for none: what the sampler is given rather than playing its default.
    int getNamedFactorySound (const DeviceValue& sounds, int pad, int layer)
    {
        return devices::findFactoryDrum (readSoundText (sounds, schema::getPadSound (pad, layer)).toStdString());
    }

    bool isPadLayer (int pad, int layer)
    {
        return juce::isPositiveAndBelow (pad, DrumSampler::numPads) && juce::isPositiveAndBelow (layer, DrumSampler::numLayers);
    }

    // A drum sampler in the song, if the device is one and the pad's layer is one of its.
    const DeviceValue* findPadSampler (const Song& song, DeviceID id, int pad, int layer)
    {
        const auto* device = findDevice (song, id);
        return device != nullptr && isDrumSampler (*device) && isPadLayer (pad, layer) ? device : nullptr;
    }

    template <typename Sounds>
    juce::File getPadFile (const Song& song, const Sounds& sounds, int pad, int layer)
    {
        return findProjectFile (song, readSoundText (sounds, schema::getPadSoundFile (pad, layer)));
    }

    // "Pad 36", or "Pad 36's Layer 2".
    juce::String describePadLayer (int pad, int layer)
    {
        return layer > 0 ? juce::String (words::pads::ofLayer (pad, layer + 1)) : juce::String (words::pads::ofPad (pad));
    }
} // namespace

bool isDrumSampler (const DeviceValue& device)
{
    return device.form == DeviceValue::Form::own && device.type == DrumSampler::typeID;
}

bool isDrumSampler (const Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);
    return device != nullptr && isDrumSampler (*device);
}

juce::String getPadName (const Song& song, const DeviceValue& sounds, int pad, int layer)
{
    if (! isPadLayer (pad, layer))
        return {};

    if (const auto file = getPadFile (song, sounds, pad, layer); file != juce::File())
        return file.getFileNameWithoutExtension();

    // Its factory sound, or else the default kit's for the pad; nothing for a layer without one.
    const auto index = getFactorySound (sounds, pad, layer);

    if (index < 0)
        return {};

    const auto name = devices::getFactoryDrumNames()[(size_t) index];
    return juce::String::fromUTF8 (name.data(), (int) name.size());
}

juce::String getPadName (const Song& song, DeviceID id, int pad, int layer)
{
    const auto* device = findDevice (song, id);
    return device != nullptr && isDrumSampler (*device) ? getPadName (song, *device, pad, layer) : juce::String();
}

bool hasPadSound (const Song& song, DeviceID id, int pad, int layer)
{
    const auto* sampler = findPadSampler (song, id, pad, layer);
    return sampler != nullptr && getPadFile (song, *sampler, pad, layer) != juce::File();
}

bool isPadEmpty (const Song& song, const DeviceValue& sounds, int pad)
{
    for (int layer = 0; layer < DrumSampler::numLayers; ++layer)
        if (getPadFile (song, sounds, pad, layer) != juce::File() || getFactorySound (sounds, pad, layer) >= 0)
            return false;

    return true;
}

bool isPadEmpty (const Song& song, DeviceID id, int pad)
{
    const auto* device = findDevice (song, id);
    return device == nullptr || ! isDrumSampler (*device) || ! juce::isPositiveAndBelow (pad, DrumSampler::numPads)
           || isPadEmpty (song, *device, pad);
}

int getPadFactorySound (const Song& song, DeviceID id, int pad, int layer)
{
    const auto* sampler = findPadSampler (song, id, pad, layer);
    return sampler != nullptr && getPadFile (song, *sampler, pad, layer) == juce::File() ? getFactorySound (*sampler, pad, layer) : -1;
}

int getPadKit (const Song& song, DeviceID id)
{
    const auto* device = findDevice (song, id);

    if (device == nullptr || ! isDrumSampler (*device))
        return -1;

    std::vector<int> counts (devices::getFactoryKitNames().size(), 0);

    for (int pad = 0; pad < DrumSampler::numPads; ++pad)
        if (getPadFile (song, *device, pad, 0) == juce::File())
            if (const auto kit = devices::getFactoryKitOf (getFactorySound (*device, pad, 0));
                juce::isPositiveAndBelow (kit, (int) counts.size()))
                ++counts[(size_t) kit];

    const auto most = std::max_element (counts.begin(), counts.end());
    return most != counts.end() && *most > 0 ? (int) std::distance (counts.begin(), most) : -1;
}

juce::String getShownPadName (const Song& song, const DeviceValue& sounds, int pad, int layer, int kit)
{
    if (! isPadLayer (pad, layer) || kit < 0 || getPadFile (song, sounds, pad, layer) != juce::File())
        return getPadName (song, sounds, pad, layer);

    // Only a sound of the kit loses its words: another kit's keeps its own.
    const auto sound = getFactorySound (sounds, pad, layer);

    if (sound < 0 || devices::getFactoryKitOf (sound) != kit)
        return getPadName (song, sounds, pad, layer);

    return toString (devices::getNameWithinKit (devices::getFactoryDrumNames()[(size_t) sound], devices::getFactoryKitWords (kit)));
}

juce::String getShownPadName (const Song& song, DeviceID id, int pad, int layer, int kit)
{
    const auto* sampler = findPadSampler (song, id, pad, layer);
    return sampler != nullptr ? getShownPadName (song, *sampler, pad, layer, kit) : juce::String();
}

std::vector<std::pair<int, juce::String>> getSoundingPads (const Song& song, DeviceID id)
{
    std::vector<std::pair<int, juce::String>> pads;
    const auto* device = findDevice (song, id);

    if (device == nullptr || ! isDrumSampler (*device))
        return pads;

    const auto kit = getPadKit (song, id);

    for (int pad = 0; pad < DrumSampler::numPads; ++pad)
        if (! isPadEmpty (song, *device, pad))
            pads.emplace_back (pad, getShownPadName (song, *device, pad, 0, kit));

    return pads;
}

bool setPadSound (Song& song, DeviceID id, int pad, const juce::File& file, int layer)
{
    if (! isDrumSampler (song, id) || ! isPadLayer (pad, layer) || ! file.existsAsFile() || getFileKind (file) != FileKind::audio)
        return false;

    const auto copy = copyIntoProject (song, file);
    const UndoStep step (song, words::steps::putSoundOn (copy.getFileNameWithoutExtension(), describePadLayer (pad, layer)));
    setDeviceSound (song, id, schema::getPadSoundFile (pad, layer), getProjectPath (song, copy));
    return true;
}

void clearPadSound (Song& song, DeviceID id, int pad, int layer)
{
    // The first layer's file, which leaves the pad its kit's sound; another layer's file and factory sound, which leave it
    // empty.
    if (findPadSampler (song, id, pad, layer) == nullptr
        || (layer == 0 ? ! hasPadSound (song, id, pad) : getPadName (song, id, pad, layer).isEmpty()))
        return;

    const UndoStep step (song, layer == 0 ? words::steps::resetPad (describePadLayer (pad, layer))
                                          : words::steps::clearPad (describePadLayer (pad, layer)));
    setDeviceSound (song, id, schema::getPadSoundFile (pad, layer), {});

    if (layer > 0)
        setDeviceSound (song, id, schema::getPadSound (pad, layer), {});
}

void loadPadSounds (DrumSampler& sampler, const Song& song, const DeviceValue& sounds, std::span<const int> pads)
{
    // The layers that play factory sounds, and which: made together, once the files are read.
    std::vector<std::pair<int, int>> layers;
    std::vector<int> factorySounds;

    for (const auto pad : pads)
    {
        for (int layer = 0; layer < DrumSampler::numLayers; ++layer)
        {
            // Its file; one that is gone or can't be read leaves it its factory sound.
            if (const auto file = getPadFile (song, sounds, pad, layer); file.existsAsFile())
            {
                if (auto sound = readSound (file))
                {
                    sampler.setSound (pad, layer, std::move (sound));
                    continue;
                }
            }

            if (const auto named = getNamedFactorySound (sounds, pad, layer); named >= 0)
            {
                layers.emplace_back (pad, layer);
                factorySounds.push_back (named);
            }
            else
            {
                sampler.setSound (pad, layer, nullptr);
            }
        }
    }

    auto made = devices::getFactoryDrums (factorySounds);

    for (size_t i = 0; i < layers.size(); ++i)
        sampler.setSound (layers[i].first, layers[i].second, std::move (made[i]));
}

TrackID findPadTrack (const Song& song, DeviceID id, int pad)
{
    // Among the pads' own tracks, by their sampler and their note (Tracks.h: getPadTracks()).
    for (const auto& each : getPadTracks (song))
        if (each.pad == pad && each.sampler == id)
            return each.track;

    return {};
}

std::optional<std::pair<DeviceID, int>> getPlayedPad (const Song& song, TrackID track)
{
    if (const auto played = getTrackPad (song, track))
        return std::pair (played->sampler, played->pad);

    return std::nullopt;
}

TrackID givePadItsOwnTrack (Song& song, DeviceID id, int pad)
{
    if (! isDrumSampler (song, id) || ! juce::isPositiveAndBelow (pad, DrumSampler::numPads))
        return {};

    if (const auto existing = findPadTrack (song, id, pad); existing.isValid())
        return existing;

    const auto drums = getDeviceChannel (song, id);
    const auto drumTrack = findHeldTrack (song, drums);

    if (! drumTrack.has_value() || drumTrack->isMaster())
        return {};

    // After the sampler's track, named after what the pad plays, in that track's colour where it has one of its own.
    const UndoStep step (song, words::steps::givePadItsOwnTrack (pad));
    const auto track = insertTrack (song, drums, nullptr);

    if (! track.isValid())
        return {};

    const auto sound = getPadName (song, id, pad);
    const auto name = sound.isNotEmpty() ? sound : juce::String (words::pads::ofPad (pad));
    const auto colour = drumTrack->colour;

    setTrackFields (song, track,
                    [&name, colour, id, pad] (TrackValue& value)
                    {
                        value.name = name;

                        if (colour.has_value())
                            value.colour = colour;

                        value.padDevice = id;
                        value.pad = pad;
                    });

    // It plays where the sampler's track plays, as it did on it: in that track's folder already, and by that one's saved
    // output.
    playWhere (song, track, drums);

    return track;
}

void bringPadBack (Song& song, DeviceID id, int pad)
{
    if (const auto track = findPadTrack (song, id, pad); track.isValid())
    {
        const UndoStep step (song, words::steps::bringPadBack (pad));
        deleteTracks (song, { track }, nullptr);
    }
}

bool hasPadsOnOwnTracks (const Song& song, TrackID track)
{
    const auto pads = getPadTracks (song);
    return std::any_of (pads.begin(), pads.end(),
                        [&song, track] (const TrackPad& each) { return getDeviceChannel (song, each.sampler) == track; });
}
} // namespace phazite
