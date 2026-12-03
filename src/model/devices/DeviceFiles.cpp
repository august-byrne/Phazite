// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/DeviceFiles.h"
#include "devices/drums/DrumSampler.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Import.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"

#include <vector>

namespace phazite
{
namespace
{
    juce::File getProjectFolder (const Song& song)
    {
        return song.getFile() != juce::File() ? song.getFile().getParentDirectory() : juce::File();
    }

    // The properties of a device's sounds (Schema.h: SOUNDS) that name files: a drum sampler's pads' and a synth's
    // oscillators', whose names differ; none for other elements.
    std::vector<juce::Identifier> getFileProperties (const juce::ValueTree& state)
    {
        std::vector<juce::Identifier> properties;

        if (! state.hasType (schema::SOUNDS))
            return properties;

        for (int pad = 0; pad < devices::DrumSampler::numPads; ++pad)
            for (int layer = 0; layer < devices::DrumSampler::numLayers; ++layer)
                properties.push_back (schema::getPadSoundFile (pad, layer));

        for (int osc = 0; osc < devices::Synth::numOscillators; ++osc)
            properties.push_back (schema::getOscillatorWavetableFile (osc));

        properties.push_back (schema::samplerSampleFile);
        return properties;
    }
} // namespace

const std::vector<juce::Identifier>& getSoundProperties (const devices::DeviceInfo& info)
{
    // The devices' values' own list (DevicesValue.h), by whose order a device's value holds its sounds.
    return getSoundPropertiesOf (info.typeID);
}

juce::String getProjectPath (const Song& song, const juce::File& file)
{
    return writeSongPath (file, getProjectFolder (song));
}

juce::File findProjectFile (const Song& song, const juce::String& path)
{
    return readSongPath (path, getProjectFolder (song));
}

void writeDeviceFilePaths (const Song& song, juce::ValueTree& state)
{
    for (const auto& property : getFileProperties (state))
        if (const auto path = state[property].toString(); path.isNotEmpty() && (! juce::File::isAbsolutePath (path) || isHomePath (path)))
            if (const auto file = findProjectFile (song, path); file != juce::File())
                state.setProperty (property, file.getFullPathName(), nullptr);

    for (auto child : state)
        writeDeviceFilePaths (song, child);
}

juce::String getWhySoundNotTaken (const juce::String& path)
{
    // Judged by where the path leads (WholeFile.h: readSongPath()) before anything is asked of the file: never a network
    // path, which Windows would connect to as it is asked whether the file is there ("\\server\share", "//server/share",
    // "\\?\UNC\...", or one whose steps lead there, "C:/..//server/share"); only a full path, or one from the home folder,
    // of a file whose name says it is audio; and one that is there.
    if (path.length() >= 2 && (path[0] == '\\' || path[0] == '/') && (path[1] == '\\' || path[1] == '/'))
        return "on a network share";

    if (! juce::File::isAbsolutePath (path) && ! isHomePath (path))
        return "not beside the preset";

    const auto file = readSongPath (path);

    if (file == juce::File())
        return "not beside the preset";

    if (getFileKind (file) != FileKind::audio)
        return "not a sound file";

    return file.existsAsFile() ? juce::String() : juce::String ("not found");
}

juce::File findSoundFileToTake (const juce::String& path)
{
    return isSoundFileToTake (path) ? readSongPath (path) : juce::File();
}

bool isSoundFileToTake (const juce::String& path)
{
    return getWhySoundNotTaken (path).isEmpty();
}

void copyDeviceFilesInto (Song& song, DeviceValue& device)
{
    // Each sound of the device's that names a file, in the order of its type's sounds (a copy's name can hang on the one
    // before it: "Kick 2.wav").
    const auto& properties = getSoundPropertiesOf (std::string_view (device.type.toRawUTF8()));

    for (size_t i = 0; i < properties.size(); ++i)
    {
        const auto index = (std::uint16_t) i;
        const auto* sound = device.sounds.find (index);

        if (sound == nullptr || ! schema::isSoundFileProperty (properties[i]))
            continue;

        const auto path = *sound;

        // A file that isn't there any more, or that the device can't take: it plays its own sound.
        if (const auto file = findSoundFileToTake (path); file != juce::File())
            device.sounds = device.sounds.set (index, getProjectPath (song, copyIntoProject (song, file)));
        else
            device.sounds = device.sounds.erase (index);
    }
}
} // namespace phazite
