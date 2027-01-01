// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's settings service and the recent projects kept in it (src/services).
#include "TestHelpers.h"
#include "services/RecentProjects.h"
#include "services/Settings.h"
#include "ui/input/Keymap.h"

#include <juce_gui_extra/juce_gui_extra.h> // RecentlyOpenedFilesList, whose format the recent projects keep

using phazite::Settings;

namespace
{
// A settings file as the Engine keeps Settings.xml: XML, saved by its timer some milliseconds after a change.
std::unique_ptr<juce::PropertiesFile> makeSettingsFile (const juce::File& file, int millisecondsBeforeSaving = 2000)
{
    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = millisecondsBeforeSaving;
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    return std::make_unique<juce::PropertiesFile> (file, options);
}

// What a settings file holds on disk for a key, read by a PropertiesFile of its own.
juce::String readFromDisk (const juce::File& file, const char* key)
{
    return makeSettingsFile (file)->getValue (key);
}

// An empty file, and the folders it is in.
juce::File createFile (const juce::File& file)
{
    REQUIRE (file.create().wasOk());
    return file;
}
} // namespace

TEST_CASE ("The settings are kept where the system keeps an app's, in a folder of Phazite's name")
{
    // On Linux too, where JUCE's own place for them is a folder in the home folder itself.
    const auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Phazite");

    CHECK (Settings::getFolder() == folder);
    CHECK (Settings::getFileOptions().getDefaultFile() == folder.getChildFile ("Phazite.settings"));
}

TEST_CASE ("Settings have their defaults, and are stored as plain values")
{
    Settings settings; // in memory

    CHECK (settings.get (Settings::theme) == "dark");
    CHECK (settings.get (Settings::hoverHelp));
    CHECK_FALSE (settings.get (Settings::computerKeyboard)); // single-key shortcuts work until it is turned on
    CHECK (settings.get (Settings::interfaceScale) == doctest::Approx (1.0));
    CHECK_FALSE (settings.get (Settings::welcomeShown));
    CHECK (settings.get (Settings::keymap) == "Phazite");
    CHECK (juce::String (Settings::keymap.defaultValue)
           == juce::String (phazite::ui::Keymap::defaultName)); // the keymap the UI loads first
    CHECK (settings.get (Settings::recentProjects).isEmpty());
    CHECK (settings.get (Settings::browserFolders).isEmpty());
    CHECK (settings.get (Settings::browserPreview));
    CHECK (settings.get (Settings::browserPreviewVolume, 0.7) == doctest::Approx (0.7));
    CHECK (settings.get (Settings::browserOpenness).isEmpty());
    CHECK (settings.get (Settings::exportFormat) == "wav");
    CHECK (settings.get (Settings::mixCheckTarget) == "streaming");
    CHECK (settings.get (Settings::exportSampleRate) == doctest::Approx (44100.0));
    CHECK (settings.get (Settings::exportBitDepth) == doctest::Approx (24.0));
    CHECK (settings.get (Settings::exportBitRate) == doctest::Approx (320.0));
    CHECK_FALSE (settings.get (Settings::exportNormalize));
    CHECK (settings.get (Settings::exportLoudnessTarget) == doctest::Approx (-14.0));
    CHECK (settings.get (Settings::exportTruePeakCeiling) == doctest::Approx (-1.0));
    CHECK_FALSE (settings.get (Settings::exportStems));
    CHECK (settings.get (Settings::pluginsGettingAllKeys).isEmpty());
    CHECK (settings.get (Settings::pluginsCrashedLoading).isEmpty());
    CHECK (settings.get (Settings::knownPlugins).isEmpty());
    CHECK (settings.get (Settings::guide));
    CHECK (settings.get (Settings::renderAhead)); // the tracks nobody plays made ahead, unless turned off
    CHECK (settings.get (Settings::guideStepsDone).isEmpty());
    CHECK (settings.getKeyChanges ("FL Studio").isEmpty());

    settings.set (Settings::theme, "light");
    settings.set (Settings::hoverHelp, false);
    settings.set (Settings::interfaceScale, 1.25);
    settings.set (Settings::browserPreviewVolume, 0.3);
    settings.set (Settings::browserFavorites, juce::StringArray { "Kick.wav", "", "Snare.wav" });
    settings.setKeyChanges ("FL Studio", "<KEYMAPPINGS/>");

    CHECK (settings.get (Settings::theme) == "light");
    CHECK_FALSE (settings.get (Settings::hoverHelp));
    CHECK (settings.get (Settings::interfaceScale) == doctest::Approx (1.25));
    CHECK (settings.get (Settings::browserPreviewVolume, 0.7) == doctest::Approx (0.3));
    CHECK (settings.get (Settings::browserFavorites) == juce::StringArray { "Kick.wav", "Snare.wav" }); // no empty lines
    CHECK (settings.getKeyChanges ("FL Studio") == "<KEYMAPPINGS/>");

    // In a file: a list as its lines, a switch as 1 or 0.
    phazite::test::TemporaryFolder temp;
    auto file = makeSettingsFile (temp.folder.getChildFile ("Settings.xml"));
    Settings stored (file.get());
    stored.set (Settings::browserFolders, juce::StringArray { "a", "b" });
    stored.set (Settings::welcomeShown, true);
    stored.set (Settings::computerKeyboard, false);
    stored.set (Settings::interfaceScale, 1.5);
    stored.setKeyChanges ("Phazite", "<KEYMAPPINGS/>");

    CHECK (file->getValue (Settings::browserFolders.key) == "a\nb");
    CHECK (file->getValue (Settings::welcomeShown.key) == "1");
    CHECK (file->getValue (Settings::computerKeyboard.key) == "0");
    CHECK (file->getDoubleValue (Settings::interfaceScale.key) == doctest::Approx (1.5));
    CHECK (file->getValue (juce::String (Settings::keyChangesPrefix) + "Phazite") == "<KEYMAPPINGS/>");
}

TEST_CASE ("A setting's number with an exponent JUCE's reader would overflow, or that is no finite number, reads as its default")
{
    // A reviewer, of known bug 170's fix: the settings' numbers were read with getDoubleValue(), which counts such an
    // exponent's digits into an int.
    phazite::test::TemporaryFolder temp;
    auto file = makeSettingsFile (temp.folder.getChildFile ("Settings.xml"));

    for (const auto* text : { "1e12345678901", "-2e98765432109", "1e999", "nan" })
    {
        CAPTURE (text);
        file->setValue (Settings::interfaceScale.key, text);
        Settings settings (file.get());
        CHECK (settings.get (Settings::interfaceScale) == doctest::Approx (Settings::interfaceScale.defaultValue));
    }

    file->setValue (Settings::interfaceScale.key, "1.5");
    CHECK (Settings (file.get()).get (Settings::interfaceScale) == doctest::Approx (1.5));
}

TEST_CASE ("A setting's number outside its range, or a word it doesn't take, in the file reads as its default")
{
    // A file edited by hand, or written by another build.
    phazite::test::TemporaryFolder temp;
    auto file = makeSettingsFile (temp.folder.getChildFile ("Settings.xml"));
    file->setValue (Settings::undoSteps.key, "5");
    file->setValue (Settings::interfaceScale.key, "3.5");
    file->setValue (Settings::playlistHeaderWidth.key, "-200");
    file->setValue (Settings::exportLoudnessTarget.key, "-60");
    file->setValue (Settings::browserPreviewVolume.key, "1.5");
    file->setValue (Settings::theme.key, "purple");
    file->setValue (Settings::exportFormat.key, "WAV");

    const Settings settings (file.get());
    CHECK (settings.get (Settings::undoSteps) == doctest::Approx (Settings::undoSteps.defaultValue));
    CHECK (settings.get (Settings::interfaceScale) == doctest::Approx (Settings::interfaceScale.defaultValue));
    CHECK (settings.get (Settings::playlistHeaderWidth) == doctest::Approx (Settings::playlistHeaderWidth.defaultValue));
    CHECK (settings.get (Settings::exportLoudnessTarget) == doctest::Approx (Settings::exportLoudnessTarget.defaultValue));
    CHECK (settings.get (Settings::browserPreviewVolume, 0.25) == doctest::Approx (0.25));
    CHECK (settings.get (Settings::theme) == juce::String (Settings::theme.defaultValue));
    CHECK (settings.get (Settings::exportFormat) == juce::String (Settings::exportFormat.defaultValue)); // words by their case

    // Their ends, and the words, read as they are.
    file->setValue (Settings::undoSteps.key, juce::String (Settings::undoSteps.range.greatest));
    file->setValue (Settings::interfaceScale.key, juce::String (Settings::interfaceScale.range.least));
    file->setValue (Settings::theme.key, "highContrast");
    file->setValue (Settings::exportFormat.key, "flac");
    CHECK (settings.get (Settings::undoSteps) == doctest::Approx (Settings::undoSteps.range.greatest));
    CHECK (settings.get (Settings::interfaceScale) == doctest::Approx (Settings::interfaceScale.range.least));
    CHECK (settings.get (Settings::theme) == "highContrast");
    CHECK (settings.get (Settings::exportFormat) == "flac");
}

TEST_CASE ("Settings that change often are saved within seconds, the others at once")
{
    phazite::test::TemporaryFolder temp;
    const auto xml = temp.folder.getChildFile ("Settings.xml");
    auto file = makeSettingsFile (xml);
    Settings settings (file.get());

    // Saved soon: the file's timer writes it later (no message loop runs here, so it doesn't yet).
    settings.set (Settings::browserOpenness, "Drums");
    CHECK (readFromDisk (xml, Settings::browserOpenness.key).isEmpty());

    // Saved now, with the change that was waiting.
    settings.set (Settings::theme, "light");
    CHECK (readFromDisk (xml, Settings::theme.key) == "light");
    CHECK (readFromDisk (xml, Settings::browserOpenness.key) == "Drums");

    // saveNow() writes what is waiting.
    settings.set (Settings::browserFavorites, juce::StringArray { "Kick.wav" });
    CHECK (readFromDisk (xml, Settings::browserFavorites.key).isEmpty());
    settings.saveNow();
    CHECK (readFromDisk (xml, Settings::browserFavorites.key) == "Kick.wav");

    // The two that fields change at each step of a drag are saved soon (the audit of 2026-11-20: a whole file's write and a
    // flush at each step); and a setting saved now, set to what it holds already, writes nothing, as the audio device's
    // settings are all set again at each change of the recording correction.
    settings.set (Settings::recordOverdub, false);
    REQUIRE (readFromDisk (xml, Settings::recordOverdub.key) == "0");
    settings.set (Settings::undoSteps, 500.0);
    settings.set (Settings::recordingCorrection, 2.5);
    settings.set (Settings::theme, "light");
    settings.set (Settings::recordOverdub, false);
    CHECK (readFromDisk (xml, Settings::undoSteps.key).isEmpty());
    CHECK (readFromDisk (xml, Settings::recordingCorrection.key).isEmpty());
    settings.saveNow();
    CHECK (readFromDisk (xml, Settings::undoSteps.key).getDoubleValue() == doctest::Approx (500.0));
    CHECK (readFromDisk (xml, Settings::recordingCorrection.key).getDoubleValue() == doctest::Approx (2.5));
}

TEST_CASE ("Recent projects read and write the format JUCE's list used")
{
    phazite::test::TemporaryFolder temp;
    const auto a = createFile (temp.folder.getChildFile ("A/A.phazite"));
    const auto b = createFile (temp.folder.getChildFile ("B/B.phazite"));
    const auto c = createFile (temp.folder.getChildFile ("C/C.phazite"));

    auto file = makeSettingsFile (temp.folder.getChildFile ("Settings.xml"));
    Settings settings (file.get());
    phazite::RecentProjects recent (settings);

    // What earlier versions stored with RecentlyOpenedFilesList reads back.
    juce::RecentlyOpenedFilesList earlier;
    earlier.addFile (b);
    earlier.addFile (a);
    file->setValue (Settings::recentProjects.key, earlier.toString());
    CHECK (recent.getProjects() == juce::Array<juce::File> { a, b });

    // What is stored now restores into one.
    recent.add (c);
    juce::RecentlyOpenedFilesList restored;
    restored.restoreFromString (file->getValue (Settings::recentProjects.key));
    REQUIRE (restored.getNumFiles() == 3);
    CHECK (restored.getFile (0) == c);
    CHECK (restored.getFile (1) == a);
    CHECK (restored.getFile (2) == b);
}

TEST_CASE ("Recent projects list the newest first and skip missing ones")
{
    phazite::test::TemporaryFolder temp;
    const auto a = createFile (temp.folder.getChildFile ("A/A.phazite"));
    const auto b = createFile (temp.folder.getChildFile ("B/B.phazite"));
    const auto c = createFile (temp.folder.getChildFile ("C/C.phazite"));

    Settings settings;
    phazite::RecentProjects recent (settings);

    for (const auto& file : { a, b, c, a })
        recent.add (file);

    CHECK (recent.getProjects() == juce::Array<juce::File> { a, c, b });

    recent.remove (c);
    CHECK (recent.getProjects() == juce::Array<juce::File> { a, b });

    b.getParentDirectory().deleteRecursively();
    CHECK (recent.getProjects() == juce::Array<juce::File> { a });

    // The newest ten are kept.
    juce::Array<juce::File> newestFirst;

    for (int i = 0; i < phazite::RecentProjects::maxNumProjects + 1; ++i)
    {
        const auto project = createFile (temp.folder.getChildFile ("P" + juce::String (i) + "/P.phazite"));
        recent.add (project);
        newestFirst.insert (0, project);
    }

    const auto projects = recent.getProjects();
    REQUIRE (projects.size() == phazite::RecentProjects::maxNumProjects);
    CHECK (projects.getFirst() == newestFirst.getFirst());
    CHECK_FALSE (projects.contains (newestFirst.getLast())); // the oldest of them
    CHECK_FALSE (projects.contains (a));
}

TEST_CASE ("Settings tell their listeners of each setting set, by its key")
{
    Settings settings;

    struct Heard : Settings::Listener
    {
        juce::StringArray keys;
        void settingChanged (const juce::String& key) override { keys.add (key); }
    } heard;

    settings.addListener (&heard);
    settings.set (Settings::hoverHelp, false);
    settings.set (Settings::undoSteps, 50.0);
    settings.set (Settings::theme, "light");
    settings.setKeyChanges ("Phazite", "<KEYMAPPINGS/>");
    CHECK (heard.keys == juce::StringArray { "phaziteHoverHelp", "phaziteUndoSteps", "phaziteTheme", "phaziteKeyChanges.Phazite" });

    settings.removeListener (&heard);
    settings.set (Settings::hoverHelp, true);
    CHECK (heard.keys.size() == 4);
}

TEST_CASE ("A setting set to what it holds already tells no listener; a changed one tells each once")
{
    Settings settings;

    struct Heard : Settings::Listener
    {
        juce::StringArray keys;
        void settingChanged (const juce::String& key) override { keys.add (key); }
    } first, second;

    settings.set (Settings::undoSteps, 500.0);
    settings.set (Settings::theme, "light");
    settings.set (Settings::browserFolders, juce::StringArray { "a", "b" });
    settings.setKeyChanges ("Phazite", "<KEYMAPPINGS/>");
    settings.addListener (&first);
    settings.addListener (&second);

    // The audio device's settings are set again, all of them, as one of them changes (app/AppServices.cpp).
    settings.set (Settings::undoSteps, 500.0);
    settings.set (Settings::theme, "light");
    settings.set (Settings::browserFolders, juce::StringArray { "a", "b" });
    settings.setKeyChanges ("Phazite", "<KEYMAPPINGS/>");
    CHECK (first.keys.isEmpty());
    CHECK (second.keys.isEmpty());

    settings.set (Settings::undoSteps, 600.0);
    settings.set (Settings::undoSteps, 600.0);
    CHECK (first.keys == juce::StringArray (Settings::undoSteps.key));
    CHECK (second.keys == juce::StringArray (Settings::undoSteps.key));

    settings.removeListener (&first);
    settings.removeListener (&second);
}
