// SPDX-License-Identifier: AGPL-3.0-or-later
// What the open project holds, as the Project view shows it (src/model/project/ProjectContents.h): its notes, the audio files
// its song plays and its plug-ins, by the project's context.
#include "InstrumentFiles.h"
#include "TestCaptures.h"
#include "TestDeviceValues.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/drums/DrumSampler.h"
#include "devices/sampler/Sampler.h"
#include "model/base/internal/Schema.h"
#include "model/commands/SongGesture.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/AmpSound.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/plugins/PluginState.h"
#include "model/project/ProjectContents.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"

TEST_CASE ("The project's notes are the song's, each change an undo step, a gesture's changes one, and kept in its file")
{
    phazite::test::TestSong test;
    auto& song = *findSong (test.context);
    auto& undo = song.getHistory();
    CHECK (phazite::getProjectNotes (test.context).isEmpty());

    phazite::setProjectNotes (test.context, "Verse needs a lift");
    CHECK (phazite::getProjectNotes (test.context) == juce::String ("Verse needs a lift"));
    CHECK (undo.getUndoName() == juce::String ("Change Notes"));
    CHECK (test.getProject().hasUnsavedChanges());

    // A burst of typing, as the Project view makes one: one step.
    {
        phazite::SongGesture typing (test.context, "Change Notes");
        phazite::setProjectNotes (test.context, "Verse needs a lift\nT");
        phazite::setProjectNotes (test.context, "Verse needs a lift\nTry a key change");
    }

    phazite::undo (song);
    CHECK (phazite::getProjectNotes (test.context) == juce::String ("Verse needs a lift"));
    phazite::undo (song);
    CHECK (phazite::getProjectNotes (test.context).isEmpty());
    CHECK_FALSE (phazite::test::copyWholeSong (song).hasProperty (phazite::schema::notes)); // none written while there are none

    // In the project's file.
    phazite::setProjectNotes (test.context, "Lyrics:\nfirst line");
    test.reopen();
    CHECK (phazite::getProjectNotes (test.context) == juce::String ("Lyrics:\nfirst line"));
}

TEST_CASE ("The project's audio files: each once, with the tracks that play it; a missing one so marked, and found again")
{
    phazite::test::TestSong test;
    const auto sounds = test.getSoundsFolder();
    const auto kick = phazite::test::writeSound (sounds.getChildFile ("Kick.wav"), 0.5);
    const auto loop = phazite::test::writeSound (sounds.getChildFile ("Loop.wav"), 2.0);
    const auto drums = test.firstTrack;
    test.rename (drums, "Drums");
    const auto bass = test.addTrack ("Bass");
    test.addAudioClip (drums, kick, 0.0);
    test.addAudioClip (drums, kick, 4.0);
    test.addAudioClip (bass, kick, 8.0);
    test.addAudioClip (bass, loop, 0.0);

    // The project's copies, in its Audio folder, in the order the tracks play them first.
    auto files = phazite::getProjectAudioFiles (test.context);
    REQUIRE (files.size() == 2);
    CHECK (files[0].path == juce::String ("Audio/Kick.wav"));
    CHECK (files[0].channels == juce::StringArray { "Drums", "Bass" });
    CHECK (files[0].uses == 3);
    CHECK_FALSE (files[0].missing);
    CHECK (files[1].path == juce::String ("Audio/Loop.wav"));
    CHECK (files[1].channels == juce::StringArray { "Bass" });
    CHECK (files[1].file.existsAsFile());

    // The copy gone: missing, as a check of the disk finds it in the background (none without one).
    REQUIRE (files[1].file.deleteFile());
    CHECK_FALSE (phazite::getProjectAudioFiles (test.context)[1].missing);
    phazite::MissingAudioCheck check;
    check.check ({ files[0].file, files[1].file });
    CHECK (check.isChecking());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&check] { return ! check.isChecking(); }));
    CHECK (check.getMissing() == std::set<juce::File> { files[1].file });
    files = phazite::getProjectAudioFiles (test.context, check.getMissing());
    CHECK_FALSE (files[0].missing);
    CHECK (files[1].missing);

    // Found again elsewhere: the project's copy of what was found plays in its place, as one undo step.
    auto& song = *findSong (test.context);
    const auto found = phazite::test::writeSound (sounds.getChildFile ("Found/Loop take 2.wav"), 2.0);
    CHECK (phazite::locateAudioFile (test.context, "Audio/Loop.wav", found));
    phazite::test::waitForAudioWork (test.context); // copied into the project in the background (known bug 123)
    CHECK (song.getHistory().getUndoName() == juce::String ("Locate Audio File"));
    files = phazite::getProjectAudioFiles (test.context, check.getMissing());
    REQUIRE (files.size() == 2);
    CHECK (files[1].path == juce::String ("Audio/Loop take 2.wav"));
    CHECK_FALSE (files[1].missing);
    CHECK (files[1].uses == 1);

    phazite::undo (song);
    CHECK (phazite::getProjectAudioFiles (test.context)[1].path == juce::String ("Audio/Loop.wav"));

    // A path the song doesn't play, or a file that isn't there, changes nothing.
    CHECK_FALSE (phazite::locateAudioFile (test.context, "Audio/Nothing.wav", found));
    CHECK_FALSE (phazite::locateAudioFile (test.context, "Audio/Loop.wav", sounds.getChildFile ("Gone.wav")));
}

TEST_CASE ("A drum pad's missing file and a sampler's, found again: each device's sound names the project's copy, as one undo step")
{
    // What Locate Audio File writes into a device (ProjectContents.cpp: locateAudioFileNow(), Mixer.h: setDeviceSound()):
    // a drum sampler's pad's file and a sampler's sample, each read back by its device's ID.
    phazite::test::TestSong test;
    auto& song = *findSong (test.context);
    const auto sounds = test.getSoundsFolder();
    const auto drumsTrack = test.firstTrack;
    const auto keysTrack = test.addTrack ("Keys");
    const auto drums = test.setInstrument (drumsTrack, phazite::devices::DrumSampler::typeID);
    const auto sampler = test.setInstrument (keysTrack, phazite::devices::Sampler::typeID);
    const auto padFile = phazite::schema::getPadSoundFile (36, 0);
    const juce::Identifier sampleFile = phazite::schema::samplerSampleFile;

    {
        const phazite::UndoStep step (song, "Sounds");
        REQUIRE (phazite::setPadSound (song, drums, 36, phazite::test::writeSound (sounds.getChildFile ("Kick.wav"), 0.1)));
        REQUIRE (phazite::setSampleFile (song, sampler, phazite::test::writeSound (sounds.getChildFile ("Pluck.wav"), 0.1)));
    }

    const auto soundOf = [&song] (phazite::DeviceID device, const juce::Identifier& property)
    { return phazite::test::copyDevice (song, device).getChildWithName (phazite::schema::SOUNDS)[property].toString(); };

    REQUIRE (soundOf (drums, padFile) == juce::String ("Audio/Kick.wav"));
    REQUIRE (soundOf (sampler, sampleFile) == juce::String ("Audio/Pluck.wav"));

    // The project's copies gone, each found again elsewhere.
    for (const auto& file : phazite::getProjectAudioFiles (test.context))
        REQUIRE (file.file.deleteFile());

    test.saveWithPluginStates();
    REQUIRE_FALSE (test.getProject().hasUnsavedChanges());

    const auto locate = [&] (phazite::DeviceID device, const juce::Identifier& property, const juce::String& path, const char* found)
    {
        const auto before = song.getHistory().getUndoName();
        CHECK (phazite::locateAudioFile (test.context, path, phazite::test::writeSound (sounds.getChildFile (found), 0.1)));
        phazite::test::waitForAudioWork (test.context); // copied into the project in the background
        const auto located = "Audio/" + juce::String (found).fromLastOccurrenceOf ("/", false, false);
        CHECK (soundOf (device, property) == located);
        CHECK (song.getHistory().getUndoName() == juce::String ("Locate Audio File"));
        CHECK (test.getProject().hasUnsavedChanges());

        // One step: its Undo puts the old path back, and the step before it is next; Redo the new.
        phazite::undo (song);
        CHECK (soundOf (device, property) == path);
        CHECK (song.getHistory().getUndoName() == before);
        phazite::redo (song);
        CHECK (soundOf (device, property) == located);
    };

    locate (drums, padFile, "Audio/Kick.wav", "Found/Kick take 2.wav");
    locate (sampler, sampleFile, "Audio/Pluck.wav", "Found/Pluck take 2.wav");
}

TEST_CASE ("An amp's missing files found again: only a capture takes the capture's place, and only a sound the cabinet's")
{
    phazite::test::AmpScreen screen;
    auto& song = screen.getSong();
    auto& context = screen.song.context;
    const auto sounds = screen.song.getSoundsFolder();
    const juce::String capturePath ("Audio/Plexi.nam"), cabinetPath ("Audio/Closet.wav");
    REQUIRE (phazite::setCaptureFile (song, screen.amp, screen.writeCapture ("Plexi.nam", phazite::test::makeLinearText())));
    REQUIRE (phazite::setCabinetFile (song, screen.amp, phazite::test::writeSound (sounds.getChildFile ("Closet.wav"), 0.1)));

    const auto files = phazite::getProjectAudioFiles (context);
    REQUIRE (files.size() == 2);

    for (const auto& file : files)
    {
        CAPTURE (file.path);
        CHECK ((file.path == capturePath || file.path == cabinetPath));
        CHECK (file.capture == (file.path == capturePath));
        REQUIRE (file.file.deleteFile());
    }

    const auto capture = screen.writeCapture ("Bright.nam", phazite::test::makeLstmText());
    const auto sound = phazite::test::writeSound (sounds.getChildFile ("Barn.wav"), 0.1);
    const auto before = song.getHistory().getUndoName();

    for (const auto locate : { &phazite::locateAudioFile, &phazite::locateAudioFileNow })
    {
        CHECK_FALSE (locate (context, capturePath, sound));
        CHECK_FALSE (locate (context, cabinetPath, capture));
    }

    CHECK (song.getHistory().getUndoName() == before);
    CHECK (phazite::getCaptureName (song, screen.amp) == juce::String ("Plexi"));
    CHECK (phazite::getCabinetName (song, screen.amp) == juce::String ("Closet"));

    CHECK (phazite::locateAudioFile (context, capturePath, capture));
    phazite::test::waitForAudioWork (context); // copied into the project in the background
    CHECK (phazite::getCaptureName (song, screen.amp) == juce::String ("Bright"));
    CHECK (phazite::getCapture (song, screen.amp) != nullptr);
    CHECK (song.getHistory().getUndoName() == juce::String ("Locate Audio File"));

    CHECK (phazite::locateAudioFile (context, cabinetPath, sound));
    phazite::test::waitForAudioWork (context);
    CHECK (phazite::getCabinetName (song, screen.amp) == juce::String ("Barn"));
}

TEST_CASE (
    "The project's SFZ instruments: each once with the tracks whose samplers play it, a missing one so marked, and found again where it is")
{
    // What the Project view lists after the audio files (ProjectContents.h: getProjectInstruments(), locateInstrument()).
    phazite::test::TestSong test;
    phazite::test::TemporaryFolder outside; // instruments are named where they are, never copied
    auto& song = *findSong (test.context);
    const auto grand = phazite::test::writeGrand (outside.folder);
    const auto keys = test.firstTrack;
    test.rename (keys, "Keys");
    const auto pads = test.addTrack ("Pads");
    const auto first = test.setInstrument (keys, phazite::devices::Sampler::typeID);
    const auto second = test.setInstrument (pads, phazite::devices::Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, first, grand));
    REQUIRE (phazite::setSamplerInstrument (song, second, grand));

    // The second plays its sample again: it still names the instrument, and keeps its mode as it is found.
    const auto modeOf = [&song] (phazite::DeviceID device)
    { return phazite::makeDeviceHandle (song, device).getParameter ("mode").getValue(); };
    test.setParameter (second, "mode", (float) phazite::devices::Sampler::Mode::classic);

    auto instruments = phazite::getProjectInstruments (test.context);
    REQUIRE (instruments.size() == 1);
    CHECK (instruments[0].instrument);
    CHECK (instruments[0].file == grand);
    CHECK (instruments[0].channels == juce::StringArray { "Keys", "Pads" });
    CHECK (instruments[0].uses == 2);
    CHECK_FALSE (instruments[0].missing);
    CHECK (phazite::getProjectAudioFiles (test.context).empty()); // nor any of its recordings, which aren't the project's
    const auto path = instruments[0].path;
    CHECK (phazite::readInstrumentPath (path, song.getFile().getParentDirectory()) == grand);

    // Moved away: missing, as the check of the disk finds it.
    const auto moved = outside.folder.getChildFile ("Moved");
    REQUIRE (moved.createDirectory());
    REQUIRE (grand.getParentDirectory().moveFileTo (moved.getChildFile ("Grand")));
    phazite::MissingAudioCheck check;
    check.check ({ grand });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&check] { return ! check.isChecking(); }));
    instruments = phazite::getProjectInstruments (test.context, check.getMissing());
    REQUIRE (instruments.size() == 1);
    CHECK (instruments[0].missing);

    // Found again where it went: both samplers name it there, as one undo step, each in its own mode.
    const auto found = moved.getChildFile ("Grand/Grand.sfz");
    REQUIRE (found.existsAsFile());
    phazite::test::UndoCheck (test.context)
        .check ("Locate Instrument", [&] { CHECK (phazite::locateInstrument (test.context, path, found)); });
    CHECK (phazite::findSamplerInstrument (song, first) == found);
    CHECK (phazite::findSamplerInstrument (song, second) == found);
    CHECK (modeOf (first) == (float) phazite::devices::Sampler::Mode::instrument);
    CHECK (modeOf (second) == (float) phazite::devices::Sampler::Mode::classic);
    instruments = phazite::getProjectInstruments (test.context, check.getMissing());
    REQUIRE (instruments.size() == 1);
    CHECK (instruments[0].file == found);
    CHECK_FALSE (instruments[0].missing);

    // Undone, both name the old path again.
    phazite::undo (song);
    CHECK (phazite::findSamplerInstrument (song, first) == grand);
    CHECK (phazite::findSamplerInstrument (song, second) == grand);

    // Nothing for a path no sampler names, a file that isn't an SFZ file, one that isn't there, or the same file.
    const auto steps = song.getHistory().getUndoName();
    CHECK_FALSE (phazite::locateInstrument (test.context, "Nothing.sfz", found));
    CHECK_FALSE (phazite::locateInstrument (test.context, path, moved.getChildFile ("Grand/samples/low.wav")));
    CHECK_FALSE (phazite::locateInstrument (test.context, path, moved.getChildFile ("Gone.sfz")));
    REQUIRE (phazite::test::writeGrand (outside.folder) == grand); // there again: refused as the same file, not as one gone
    CHECK_FALSE (phazite::locateInstrument (test.context, path, grand));
    CHECK (song.getHistory().getUndoName() == steps);

    // One of Phazite's own comes with every Phazite, as its factory sounds do: none of the project's files.
    REQUIRE (phazite::setSamplerInstrument (song, second, phazite::getOwnInstrumentsFolder().getChildFile ("Harp.phaziteinstrument")));
    instruments = phazite::getProjectInstruments (test.context);
    REQUIRE (instruments.size() == 1);
    CHECK (instruments[0].file == grand);
    CHECK (instruments[0].channels == juce::StringArray { "Keys" });
}

TEST_CASE ("One check of the missing files at a time: those asked for while one is held start one more, the newest")
{
    // The audit's review, 2026-11-20: each edit started one more check, and with a file on a share that had stopped
    // answering, every new check stuck on that same file.
    phazite::test::TemporaryFolder temp;
    const auto there = phazite::test::writeSound (temp.folder.getChildFile ("There.wav"), 0.1);
    const auto gone = temp.folder.getChildFile ("Gone.wav");

    const auto going = std::make_shared<std::atomic<bool>> (false);
    const auto held = std::make_shared<std::atomic<int>> (0);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    phazite::MissingAudioCheck check;
    check.setBeforeChecking (
        [going, held] (const juce::File&)
        {
            ++*held;
            const auto since = juce::Time::getMillisecondCounterHiRes();

            while (! going->load() && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout)
                juce::Thread::sleep (1);
        });

    check.check ({ there });
    REQUIRE (phazite::test::dispatchMessagesUntil ([held] { return held->load() == 1; }));

    for (int i = 0; i < 5; ++i)
        check.check ({ there, gone });

    phazite::test::dispatchPendingMessages();
    CHECK (check.getChecksStarted() == 1);
    CHECK (check.isChecking());

    // Let go: the one held stops, and the newest runs, once.
    *going = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&check] { return ! check.isChecking(); }));
    CHECK (check.getChecksStarted() == 2);
    CHECK (check.getMissing() == std::set<juce::File> { gone });
    CHECK (phazite::test::dispatchMessagesUntil ([] { return phazite::MissingAudioCheck::getChecksUnderWay() == 0; }));
}

TEST_CASE ("The project's plug-ins: each on its channel and as it plays; one the plug-in host doesn't know is missing")
{
    phazite::test::TestPlugin plugin; // the host knows it, before the songs that hold it

    {
        phazite::test::TestSong test;
        auto& song = *findSong (test.context);
        test.rename (test.firstTrack, "Lead");
        phazite::DeviceID device;

        {
            const phazite::UndoStep step (song, "Add Device");
            device = phazite::test::TestPlugin::add (song, test.firstTrack);
        }

        const auto plugins = phazite::getProjectPlugins (test.context);
        REQUIRE (plugins.size() == 1);
        CHECK (plugins[0].device == device);
        CHECK (plugins[0].channel == test.firstTrack);
        CHECK (plugins[0].channelName == juce::String ("Lead"));
        CHECK (plugins[0].name == juce::String ("Test Effect"));
        CHECK (plugins[0].maker == juce::String ("Phazite Tests"));
        CHECK_FALSE (plugins[0].isInstrument);
        CHECK (plugins[0].state == phazite::PluginState::playing);
    }
}

TEST_CASE ("A plug-in that isn't installed shows as missing among the project's plug-ins, and Phazite's own devices don't show")
{
    phazite::test::TestSong test; // no stand-in alive: the host doesn't know the plug-in
    auto& song = *findSong (test.context);
    test.setInstrument (test.firstTrack, "phaziteSynth");

    {
        const phazite::UndoStep step (song, "Add Device");
        phazite::test::TestPlugin::add (song, test.firstTrack);
    }

    const auto plugins = phazite::getProjectPlugins (test.context);
    REQUIRE (plugins.size() == 1);
    CHECK (plugins[0].state == phazite::PluginState::missing);
}
