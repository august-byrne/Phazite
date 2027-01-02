// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Settings.h"
#include "model/base/Json.h"
#include "model/engine/AppInfo.h"

#include <cmath>

namespace phazite
{
namespace
{
    // A number to keep, within its range: one outside is a mistake in the code that sets it, for which the nearest within is
    // kept, or, for what is no number, the one held.
    double keepWithin (const NumberRange& range, double value, double held)
    {
        if (range.contains (value))
            return value;

        jassertfalse;
        return std::isnan (value) ? held : juce::jlimit (range.least, range.greatest, value);
    }

    // Each default is a value its setting takes.
    static_assert (Settings::theme.allows (Settings::theme.defaultValue));
    static_assert (Settings::look.allows (Settings::look.defaultValue));
    static_assert (Settings::exportFormat.allows (Settings::exportFormat.defaultValue));
    static_assert (Settings::mixCheckTarget.allows (Settings::mixCheckTarget.defaultValue));
    static_assert (Settings::aiControlTools.allows (Settings::aiControlTools.defaultValue));
    static_assert (Settings::assistantProvider.allows (Settings::assistantProvider.defaultValue));
    static_assert (Settings::aiControlPort.range.contains (Settings::aiControlPort.defaultValue));

    static_assert (Settings::interfaceScale.range.contains (Settings::interfaceScale.defaultValue));
    static_assert (Settings::exportSampleRate.range.contains (Settings::exportSampleRate.defaultValue));
    static_assert (Settings::exportBitDepth.range.contains (Settings::exportBitDepth.defaultValue));
    static_assert (Settings::exportBitRate.range.contains (Settings::exportBitRate.defaultValue));
    static_assert (Settings::exportLoudnessTarget.range.contains (Settings::exportLoudnessTarget.defaultValue));
    static_assert (Settings::exportTruePeakCeiling.range.contains (Settings::exportTruePeakCeiling.defaultValue));
    static_assert (Settings::recordingCorrection.range.contains (Settings::recordingCorrection.defaultValue));
    static_assert (Settings::playlistHeaderWidth.range.contains (Settings::playlistHeaderWidth.defaultValue));
    static_assert (Settings::undoSteps.range.contains (Settings::undoSteps.defaultValue));
    static_assert (Settings::audioToMidiSensitivity.range.contains (Settings::audioToMidiSensitivity.defaultValue));
    static_assert (Settings::audioToMidiShortest.range.contains (Settings::audioToMidiShortest.defaultValue));
    static_assert (Settings::soundsPerSet.range.contains (Settings::soundsPerSet.defaultValue));
    static_assert (Settings::soundsNextSeed.range.contains (Settings::soundsNextSeed.defaultValue));
} // namespace

Settings::Settings (juce::PropertiesFile* propertiesFile)
    : inMemory (propertiesFile == nullptr ? std::make_unique<juce::PropertySet>() : nullptr),
      storage (propertiesFile != nullptr ? static_cast<juce::PropertySet*> (propertiesFile) : inMemory.get()),
      file (propertiesFile)
{
}

juce::PropertiesFile::Options Settings::getFileOptions()
{
    juce::PropertiesFile::Options options;
    options.applicationName = appName;
    options.filenameSuffix = "settings";
#if JUCE_LINUX || JUCE_BSD
    options.folderName = getLocalFolder().getRelativePathFrom (juce::File ("~")); // as JUCE takes it from the home folder there
#else
    options.folderName = appName;
#endif
    options.osxLibrarySubFolder = "Application Support"; // not user text: macOS's folder
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    options.millisecondsBeforeSaving = 2000;
    return options;
}

juce::File Settings::getFolder()
{
    return getFileOptions().getDefaultFile().getParentDirectory();
}

juce::File Settings::getLocalFolder()
{
#if JUCE_WINDOWS
    return juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile (appName);
#else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (appName);
#endif
}

bool Settings::get (const BoolSetting& setting) const
{
    return storage->getBoolValue (setting.key, setting.defaultValue);
}

// A number from the file, which anything could have written: its default for what is no finite number or lies outside its
// range.
double Settings::get (const NumberSetting& setting) const
{
    return readNumber (setting.key, setting.range, setting.defaultValue);
}

double Settings::get (const NumberSettingWithoutDefault& setting, double defaultValue) const
{
    return readNumber (setting.key, setting.range, defaultValue);
}

double Settings::readNumber (const char* key, const NumberRange& range, double defaultValue) const
{
    if (! storage->containsKey (key))
        return defaultValue;

    // Read without the overflow of JUCE's reader of numbers ("1e12345678901"), as getDoubleValue() would read it.
    const auto value = readDouble (storage->getValue (key), defaultValue);
    return range.contains (value) ? value : defaultValue;
}

juce::String Settings::get (const TextSetting& setting) const
{
    return storage->getValue (setting.key, setting.defaultValue);
}

juce::String Settings::get (const ChoiceSetting& setting) const
{
    const auto word = storage->getValue (setting.key, setting.defaultValue);
    return setting.allows (word.toRawUTF8()) ? word : juce::String (setting.defaultValue);
}

juce::StringArray Settings::get (const ListSetting& setting) const
{
    auto lines = juce::StringArray::fromLines (storage->getValue (setting.key));
    lines.removeEmptyStrings();
    return lines;
}

void Settings::set (const BoolSetting& setting, bool value)
{
    store (setting.key, value, setting.save);
}

void Settings::set (const NumberSetting& setting, double value)
{
    store (setting.key, keepWithin (setting.range, value, get (setting)), setting.save);
}

void Settings::set (const NumberSettingWithoutDefault& setting, double value)
{
    store (setting.key, keepWithin (setting.range, value, get (setting, setting.range.least)), setting.save);
}

void Settings::set (const TextSetting& setting, const juce::String& value)
{
    store (setting.key, value, setting.save);
}

void Settings::set (const ChoiceSetting& setting, const juce::String& word)
{
    // A word the setting doesn't take is a mistake in the code that sets it: the default is kept.
    const auto allowed = setting.allows (word.toRawUTF8());
    jassert (allowed);
    store (setting.key, allowed ? word : juce::String (setting.defaultValue), setting.save);
}

void Settings::set (const ListSetting& setting, const juce::StringArray& lines)
{
    store (setting.key, lines.joinIntoString ("\n"), setting.save);
}

juce::String Settings::getKeyChanges (const juce::String& keymapName) const
{
    return storage->getValue (keyChangesPrefix + keymapName);
}

void Settings::setKeyChanges (const juce::String& keymapName, const juce::String& xml)
{
    store (keyChangesPrefix + keymapName, xml, SaveTiming::now);
}

void Settings::saveNow()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (file != nullptr)
        file->saveIfNeeded();
}

void Settings::store (const juce::String& key, const juce::var& value, SaveTiming timing)
{
    // A setting set to what it holds already changes nothing: it writes nothing and tells no one. What sets several as one of
    // them changes (the audio device's settings, app/AppServices.cpp) would otherwise write the file, and what waits with it,
    // at each step of a drag of one saved soon, and refresh what shows each of them as many times. A setting saved now is
    // written at once, with whatever waits to be saved soon; one saved soon waits for the file's own timer (PropertiesFile
    // saves a while after the last change).
    const auto before = storage->getValue (key);
    storage->setValue (key, value);

    if (storage->getValue (key) == before)
        return;

    if (timing == SaveTiming::now)
        saveNow();

    listeners.call ([&key] (Listener& listener) { listener.settingChanged (key); });
}

void Settings::addListener (Listener* listener)
{
    JUCE_ASSERT_MESSAGE_THREAD
    listeners.add (listener);
}

void Settings::removeListener (Listener* listener)
{
    listeners.remove (listener);
}
} // namespace phazite
