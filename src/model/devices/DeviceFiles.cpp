// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/DeviceFiles.h"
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

juce::String getPresetSoundPath (const Song& song, const juce::Identifier& property, const juce::String& path)
{
    if (schema::isSoundFileProperty (property) && path.isNotEmpty() && (! juce::File::isAbsolutePath (path) || isHomePath (path)))
        if (const auto file = findProjectFile (song, path); file != juce::File())
            return file.getFullPathName();

    return path;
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
