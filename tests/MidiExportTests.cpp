// SPDX-License-Identifier: AGPL-3.0-or-later
// MIDI files of the song's notes: as an export (player/project/internal/Export.h), as the Export window makes them
// (ui/shell/ExportPanel.h), and of the selected clips alone (the clip.exportMidi command: app/ProjectSession.h). What such a file
// holds is checked byte by byte in MidiFileWriterTests.cpp: here, that each writes that file, of the right part of the song.
#include "AppScreen.h"
#include "ButtonIntentWalk.h"
#include "EnginePlayback.h"
#include "HeldFile.h"
#include "SessionIdle.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestLabels.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "app/ProjectSession.h"
#include "devices/synth/Synth.h"
#include "player/engine/internal/LiveInput.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/ExportScope.h"
#include "player/transport/PlaybackModel.h"
#include "player/transport/internal/Playback.h"
#include "services/RecentProjects.h"
#include "services/Settings.h"
#include "song/arrangement/internal/Import.h"
#include "song/arrangement/internal/Sections.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/WholeFile.h"
#include "song/base/internal/ClipNotesValue.h"
#include "song/base/internal/SongHistory.h"
#include "song/commands/internal/Undo.h"
#include "song/notes/internal/Notes.h"
#include "song/project/internal/MidiFileWriter.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Loop.h"
#include "song/transport/internal/Playhead.h"
#include "song/versions/VersionsModel.h"
#include "ui/playlist/Playlist.h"
#include "ui/shell/ExportPanel.h"
#include "ui/theme/LookAndFeel.h"

#include <atomic>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using phazite::BeatRange;
using phazite::ClipID;
using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::TrackID;
using phazite::test::at;
using phazite::test::lasting;
using phazite::test::TestSong;

namespace
{
constexpr int songID = 1, stemsID = 2, midiID = 4; // what is exported, as the window lists it

juce::MemoryBlock readBytes (const juce::File& file)
{
    juce::MemoryBlock bytes;
    REQUIRE (file.loadFileAsData (bytes));
    return bytes;
}

// The MIDI file of a part of a song. MidiFileWriterTests.cpp tests what such a file holds.
juce::MemoryBlock makeFile (const phazite::Song& song, const juce::String& name, double from, double to)
{
    const BeatRange range (at (from), at (to));
    return phazite::makeMidiFile (song, name, phazite::getMidiFileTracks (song, range), range).bytes;
}

// A song of twelve bars at 120 BPM in 4/4 (24 s): notes on Keys in its first four bars and in its last four, on Bass in its last
// four alone, and a sound on Drums in its first four. With a section for each four, Verse, Break and Chorus, and bars 3 and 4
// looped.
struct NotesSong
{
    NotesSong()
    {
        song.rename (keys, "Keys");
        const auto verse = song.addMidiClip (keys, 0.0, 16.0);
        song.addNote (verse, 60, 0.0, 1.0);
        song.addNote (verse, 64, 1.5, 0.5, 80);
        song.addNote (verse, 67, 10.0, 2.0);
        last = song.addMidiClip (keys, 32.0, 16.0);
        song.addNote (last, 72, 33.0, 3.0);
        song.addNote (song.addMidiClip (bass, 32.0, 16.0), 36, 32.0, 4.0);
        song.addAudioClip (drums, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Beat.wav"), 8.0), 0.0);
        auto beat = 0.0;

        for (const auto* name : { "Verse", "Break", "Chorus" })
        {
            phazite::insertSection (get(), at (beat), { .name = name, .length = lasting (16.0) });
            beat += 16.0;
        }

        phazite::loopBeatRange (get(), 8.0, 16.0);
    }

    phazite::Song& get() const { return *phazite::findSong (song.context); }

    // The first note of the last four bars on Keys, which the writer leaves out as a slide note.
    void makeSlide()
    {
        phazite::toggleNotesSlide (get(), { phazite::NoteRef { last, phazite::getClipNotesValue (get(), last).notes.front().id } });
    }

    TestSong song;
    const TrackID keys = song.firstTrack, bass = song.addTrack ("Bass"), drums = song.addTrack ("Drums");
    ClipID last;
    phazite::test::TemporaryFolder folder;
};

ExportSettings midi (std::optional<phazite::ExportPart> part = {})
{
    ExportSettings settings;
    settings.format = ExportSettings::Format::midi;
    settings.part = part;
    return settings;
}

ExportReport exportAndWait (phazite::Song& song, const juce::File& file, const ExportSettings& settings)
{
    std::optional<ExportReport> report;
    const auto exporting = phazite::startExport (song, file, settings, [&report] (const ExportReport& done) { report = done; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    return *report;
}

// Fails each write of a whole MIDI file, as a full drive does; the song's own files are written on.
bool isNoMidiFile (const juce::File& file)
{
    return ! file.hasFileExtension ("mid");
}
} // namespace

//==============================================================================
TEST_CASE ("The song's notes export as a MIDI file, or those of a part of it, while the song plays on")
{
    NotesSong s;
    phazite::test::EnginePlayback playback;
    playback.waitForFiles();
    s.song.run ("transport.playStop");
    playback.play (0.5);
    REQUIRE (phazite::isSongPlaying (s.get()));

    const auto file = s.folder.folder.getChildFile ("Renders").getChildFile ("Song.mid"); // in a folder that isn't there yet
    auto report = exportAndWait (s.get(), file, midi());
    CHECK (report.result.wasOk());
    CHECK (report.file == file);
    CHECK (report.seconds == doctest::Approx (24.0));
    CHECK (report.noteTracks == 2);
    CHECK (report.notices.isEmpty());
    CHECK (readBytes (file) == makeFile (s.get(), "Song", 0.0, 48.0));
    CHECK (phazite::isSongPlaying (s.get()));

    // The chorus, into the same file, and a part that goes on past the song's end, which the file doesn't.
    report = exportAndWait (s.get(), file, midi (phazite::ExportPart { BeatRange (at (32.0), at (48.0)) }));
    CHECK (report.result.wasOk());
    CHECK (report.seconds == doctest::Approx (8.0));
    CHECK (report.noteTracks == 2);
    CHECK (readBytes (file) == makeFile (s.get(), "Song", 32.0, 48.0));
    report = exportAndWait (s.get(), file, midi (phazite::ExportPart { BeatRange (at (40.0), at (64.0)) }));
    CHECK (report.result.failed()); // no note is there any more

    report = exportAndWait (s.get(), file, midi (phazite::ExportPart { BeatRange (at (8.0), at (16.0)) }));
    CHECK (report.seconds == doctest::Approx (4.0));
    CHECK (report.noteTracks == 1);
    CHECK (readBytes (file) == makeFile (s.get(), "Song", 8.0, 16.0));
    CHECK (phazite::isSongPlaying (s.get()));
    CHECK (file.getParentDirectory().getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 1); // nothing left beside it
}

TEST_CASE ("Notes that a MIDI file can't be exported of say why, and write nothing")
{
    NotesSong s;
    const auto file = s.folder.folder.getChildFile ("Song.mid");

    const auto refuse = [&] (const ExportSettings& settings, const char* why)
    {
        CAPTURE (juce::String (why).toStdString());
        const auto report = exportAndWait (s.get(), file, settings);
        CHECK (report.result.failed());
        CHECK (report.result.getErrorMessage() == juce::String (why));
        CHECK_FALSE (file.exists());
    };

    // What a file of notes has no meaning for: stems, a loudness, and a loop that what rings on goes round in.
    constexpr const char* badSettings = "Phazite can't export with these settings.";
    auto settings = midi();
    settings.stems = true;
    refuse (settings, badSettings);
    settings = midi();
    settings.loudnessTarget = -14.0;
    refuse (settings, badSettings);
    refuse (midi (phazite::ExportPart { BeatRange (at (8.0), at (16.0)), true }), badSettings);

    // No notes there, or none that are heard.
    constexpr const char* noNotes = "No track plays any notes, so there is no MIDI file to export.";
    refuse (midi (phazite::ExportPart { BeatRange (at (16.0), at (32.0)) }), noNotes);
    phazite::setTrackMuted (s.get(), s.keys, true);
    phazite::setTrackMuted (s.get(), s.bass, true);
    refuse (midi(), noNotes);

    // No song at all.
    TestSong empty;
    const auto report = exportAndWait (*phazite::findSong (empty.context), file, midi());
    CHECK (report.result.getErrorMessage() == juce::String ("The song has no clips yet, so there is nothing to export."));
    CHECK_FALSE (file.exists());
}

TEST_CASE ("The notes of a song that records aren't exported until it stops")
{
    NotesSong s;
    phazite::test::EnginePlayback playback;
    s.song.setInstrument (s.keys, phazite::devices::Synth::typeID);
    s.song.setSwitch ("transport.countIn", false);
    phazite::routeLiveMidiInput (s.get());
    playback.waitForFiles();
    playback.play (0.01);
    s.song.run ("transport.record");
    REQUIRE (phazite::isRecording (s.get()));

    const auto file = s.folder.folder.getChildFile ("Song.mid");
    CHECK (exportAndWait (s.get(), file, midi()).result.getErrorMessage() == juce::String ("Stop recording first."));
    CHECK_FALSE (file.exists());
    CHECK (phazite::isRecording (s.get()));
    s.song.run ("transport.record");
    REQUIRE_FALSE (phazite::isRecording (s.get()));
    CHECK (exportAndWait (s.get(), file, midi()).result.wasOk());
}

TEST_CASE ("A MIDI file that can't be written, or whose export is canceled, leaves the one that was there")
{
    NotesSong s;
    const auto file = s.folder.folder.getChildFile ("Song.mid");
    REQUIRE (file.replaceWithData ("before", 6));
    const auto isAsItWas = [&]
    {
        return readBytes (file) == juce::MemoryBlock ("before", 6)
               && s.folder.folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 1;
    };

    SUBCASE ("A full drive")
    {
        const phazite::WholeFileHook failing (isNoMidiFile);
        const auto report = exportAndWait (s.get(), file, midi());
        CHECK (report.result.getErrorMessage() == juce::String ("Phazite couldn't write Song.mid."));
        CHECK (isAsItWas());
    }

    SUBCASE ("Another app that has it open")
    {
        {
            const phazite::test::HeldFile held (file, phazite::test::HeldFile::Against::deletion);

            // But on Windows nothing can be written beside it then either.
#if JUCE_WINDOWS
            const juce::String said ("Phazite couldn't replace Song.mid. Is it open in another app?");
#else
            const juce::String said ("Phazite couldn't write Song.mid.");
#endif

            if (held.works())
                CHECK (exportAndWait (s.get(), file, midi()).result.getErrorMessage() == said);
        }

        CHECK (isAsItWas());
    }

    SUBCASE ("Cancel")
    {
        auto told = false;
        auto exporting = phazite::startExport (s.get(), file, midi(), [&told] (const ExportReport&) { told = true; });
        exporting = nullptr;
        phazite::test::dispatchPendingMessages();
        CHECK_FALSE (told);
        CHECK (isAsItWas());
    }

    SUBCASE ("Cancel, as the new file is whole beside it and waits to take its place")
    {
        const auto expected = makeFile (s.get(), "Song", 0.0, 48.0);
        juce::File beside; // there once it is whole (writeWholeFile()), and until the export ends
        std::atomic<bool> isNamed { false };
        const phazite::WholeFileHook naming (
            [&] (const juce::File& written)
            {
                if (! isNoMidiFile (written))
                {
                    beside = written;
                    isNamed = true;
                }

                return true;
            });
        const auto isWritten = [&] { return isNamed && beside.existsAsFile(); };

        auto told = false;
        auto exporting = phazite::startExport (s.get(), file, midi(), [&told] (const ExportReport&) { told = true; });

        // Waited for without the messages, of which one will say that it is written.
        for (const auto began = juce::Time::getMillisecondCounter();
             ! isWritten() && juce::Time::getMillisecondCounter() - began < (juce::uint32) phazite::test::hangTimeout;)
            juce::Thread::sleep (1);

        REQUIRE (isWritten());
        CHECK (beside != file);
        CHECK (readBytes (beside) == expected);
        exporting = nullptr;
        phazite::test::dispatchPendingMessages();
        CHECK_FALSE (told);
        CHECK (isAsItWas());
    }
}

TEST_CASE ("The parts there are to export say which tracks have notes there, for a MIDI file of them")
{
    NotesSong s;
    const auto parts = phazite::getSongParts (s.get());
    REQUIRE (parts.size() == 4);
    CHECK (parts[0].isLoop);
    CHECK (parts[0].inSong.notes.joinIntoString (", ") == juce::String ("Keys"));
    CHECK (parts[1].inSong.notes.joinIntoString (", ") == juce::String ("Keys"));
    CHECK (parts[2].inSong.notes.joinIntoString (", ") == juce::String());
    CHECK (parts[3].inSong.notes.joinIntoString (", ") == juce::String ("Keys, Bass"));

    for (const auto& part : parts)
        CHECK (part.asLoop.notes.isEmpty());

    // A track that is muted has none there.
    phazite::setTrackMuted (s.get(), s.keys, true);
    CHECK (phazite::getSongParts (s.get())[3].inSong.notes.joinIntoString (", ") == juce::String ("Bass"));
}

//==============================================================================
namespace
{
// The song's Export window, as the app makes it (src/app/MainWindow.cpp).
struct NotesWindow : NotesSong
{
    NotesWindow() { open(); }

    void open()
    {
        mouse.reset();
        window.reset();
        juce::StringArray stems, noteTracks;

        for (const auto track : phazite::getStemChannels (get()))
            stems.add (phazite::getTrackName (get(), track));

        for (const auto& track : phazite::getMidiFileTracks (get(), phazite::getExportRange (get())))
            noteTracks.add (track.name);

        panel.emplace (
            settings, file, 24.0, stems,
            [this] (const ExportSettings& chosen, const juce::File& to, std::function<void (const ExportReport&)> onFinished)
            { return phazite::startExport (get(), to, chosen, std::move (onFinished)); }, std::nullopt, phazite::getSongParts (get()),
            noteTracks);
        panel->askToReplace = [this] (const juce::File& existing, std::function<void (bool)> answer)
        {
            asked.add (existing);
            answer (false);
        };
        window.emplace (*panel, 560, 660);
        mouse.emplace (*panel);
    }

    void chooseWhat (int id) { panel->getWhatBox().setSelectedId (id, juce::sendNotificationSync); }
    void click (juce::Component& c) { mouse->click (panel->getLocalPoint (&c, c.getLocalBounds().getCentre())); }

    void choosePart (const juce::String& name)
    {
        auto& box = panel->getPartBox();

        for (int i = 0; i < box.getNumItems(); ++i)
            if (box.getItemText (i).startsWith (name))
            {
                box.setSelectedItemIndex (i, juce::sendNotificationSync);
                return;
            }

        FAIL (("There is no part of that name: " + name).toStdString());
    }

    bool shows (const juce::String& text)
    {
        for (auto* label : phazite::test::findAll<juce::Label> (*panel))
            if (label->isVisible() && label->getText() == text)
                return true;

        return false;
    }

    // Clicks Export, and waits for what it says then.
    juce::String exportIt()
    {
        click (panel->getExportButton());
        REQUIRE (panel->isExporting());
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! panel->isExporting(); }));
        return panel->getStatus();
    }

    // Everything has its room, and says what it is for.
    void checkItsLook()
    {
        phazite::test::checkButtonIntents (*panel, "the export window, for a MIDI file");
        phazite::test::checkChildrenApart (*panel);
        CHECK (phazite::test::findCutControls (*panel).joinIntoString (", ") == juce::String());
        CHECK (phazite::test::findCutWords (*panel).joinIntoString (", ") == juce::String());

        for (auto* label : phazite::test::findAll<juce::Label> (*panel))
            if (label->isVisible() && label->getText().length() > 40)
            {
                CAPTURE (label->getText().toStdString());
                CHECK (phazite::test::showsWhole (*label));
            }
    }

    phazite::Settings settings; // in memory
    const juce::File file = folder.folder.getChildFile ("Renders").getChildFile ("Song.wav");
    std::optional<phazite::ui::ExportPanel> panel;
    std::optional<phazite::test::TestWindow> window;
    std::optional<phazite::test::Mouse> mouse;
    juce::Array<juce::File> asked; // the files it asked whether to replace, and was told not to
};
} // namespace

TEST_CASE ("The export window exports the song's notes as a MIDI file, without the choices that are a sound's")
{
    const phazite::test::AppFontLook look;
    NotesWindow w;
    auto& what = w.panel->getWhatBox();
    REQUIRE (what.getNumItems() == 3);
    CHECK (what.getItemText (2) == juce::String ("MIDI: the notes of each track"));
    CHECK (what.getItemId (2) == midiID);
    const std::initializer_list<juce::Component*> ofSound { &w.panel->getFormatBox(),   &w.panel->getSampleRateBox(),
                                                            &w.panel->getBitDepthBox(), &w.panel->getNormalizeBox(),
                                                            &w.panel->getTargetField(), &w.panel->getCeilingField() };

    for (auto* control : ofSound)
        CHECK (control->isVisible());

    // FLAC chosen first: a MIDI file's suffix all the same, and FLAC's again for the song.
    w.panel->getFormatBox().setSelectedId (2, juce::sendNotificationSync);
    w.chooseWhat (midiID);
    CHECK (w.panel->isExportingMidi());
    CHECK (w.shows ("Export MIDI"));
    CHECK (w.panel->getAbout()
           == juce::String ("The song's notes (0:24) in one file for other music programs, with its tempo, its time signatures and its "
                            "sections. Muted tracks are left out. The file has a track for each of these: Keys and Bass."));
    CHECK (w.shows ("A MIDI file has the notes and how their controllers move, but no sound: instruments, effects, audio clips and "
                    "automation aren't in it."));

    for (auto* control : ofSound)
        CHECK_FALSE (control->isVisible());

    CHECK_FALSE (w.panel->getBitRateBox().isVisible());
    CHECK (w.panel->getPartBox().isVisible());
    CHECK_FALSE (w.panel->getLoopBox().isVisible());
    w.checkItsLook();
    const auto exported = w.file.withFileExtension ("mid");
    CHECK (w.panel->getFile() == exported);
    CHECK (w.panel->getDestination() == exported);

    CHECK (w.exportIt() == juce::String ("Exported Song.mid with the notes of 2 tracks (0:24)."));
    CHECK (readBytes (exported) == makeFile (w.get(), "Song", 0.0, 48.0));
    CHECK (w.panel->getShowButton().isVisible());
    w.checkItsLook();

    // Again, in the same file, which it replaces without asking.
    CHECK (w.exportIt() == juce::String ("Exported Song.mid with the notes of 2 tracks (0:24)."));
    CHECK (w.asked.isEmpty());

    // The song again, as it was chosen, which the next export starts with only once the song was exported so.
    w.chooseWhat (songID);
    CHECK_FALSE (w.panel->isExportingMidi());
    CHECK (w.shows ("Export the Song"));
    CHECK (w.panel->getFile() == w.file.withFileExtension ("flac"));

    for (auto* control : ofSound)
        CHECK (control->isVisible());

    CHECK (w.settings.get (phazite::Settings::exportFormat) == juce::String ("wav"));
    w.open();
    CHECK (w.panel->getWhatBox().getSelectedId() == songID);
}

TEST_CASE ("The export window exports the notes of a part of the song into a MIDI file named after it, and never as a loop")
{
    const phazite::test::AppFontLook look;
    NotesWindow w;
    w.choosePart ("The loop");
    REQUIRE (w.panel->getLoopBox().getToggleState());
    w.chooseWhat (midiID);
    CHECK_FALSE (w.panel->getLoopBox().isVisible());
    auto part = w.panel->getSettings().part;
    REQUIRE (part.has_value());
    CHECK (part->range == BeatRange (at (8.0), at (16.0)));
    CHECK_FALSE (part->loops);
    const auto loop = w.file.getSiblingFile ("Song (Loop).mid");
    CHECK (w.panel->getFile() == loop);
    CHECK (w.exportIt() == juce::String ("Exported Song (Loop).mid with the notes of 1 track (0:04)."));
    CHECK (readBytes (loop) == makeFile (w.get(), "Song (Loop)", 8.0, 16.0));

    w.choosePart ("Chorus");
    CHECK (w.panel->getAbout()
           == juce::String ("The notes of Chorus (bars 9 to 12), 0:08 long, in one file for other music programs, with the tempo and the "
                            "time signature there. Muted tracks are left out. The file has a track for each of these: Keys and Bass."));
    w.checkItsLook();
    const auto chorus = w.file.getSiblingFile ("Song (Chorus).mid");
    CHECK (w.exportIt() == juce::String ("Exported Song (Chorus).mid with the notes of 2 tracks (0:08)."));
    CHECK (readBytes (chorus) == makeFile (w.get(), "Song (Chorus)", 32.0, 48.0));

    // No note is in the break.
    w.choosePart ("Break");
    CHECK (w.panel->getAbout() == juce::String ("No track plays any notes in this part of the song, so there is no MIDI file to export."));
    CHECK_FALSE (w.panel->getExportButton().isEnabled());
    w.checkItsLook();
    w.chooseWhat (stemsID);
    CHECK (w.panel->getExportButton().isEnabled()); // what rings on into it is
    w.chooseWhat (midiID);
    w.choosePart ("The whole song");
    CHECK (w.panel->getExportButton().isEnabled());

    // The loop as a loop again, for its sound.
    w.choosePart ("The loop");
    w.chooseWhat (songID);
    CHECK (w.panel->getLoopBox().isVisible());
    part = w.panel->getSettings().part;
    REQUIRE (part.has_value());
    CHECK (part->loops);
    CHECK (w.panel->getFile() == loop.withFileExtension ("wav"));

    // And a section as a loop, which has a file of its own: its notes go into the section's.
    w.choosePart ("Chorus");
    w.click (w.panel->getLoopBox());
    const auto chorusLoop = w.file.getSiblingFile ("Song (Chorus Loop).wav");
    CHECK (w.panel->getFile() == chorusLoop);
    w.chooseWhat (midiID);
    CHECK (w.panel->getFile() == chorus);
    w.chooseWhat (songID);
    CHECK (w.panel->getFile() == chorusLoop);
}

TEST_CASE ("The export window says how a MIDI file differs from the song, why one couldn't be written, and that there are no notes")
{
    const phazite::test::AppFontLook look;
    NotesWindow w;
    w.makeSlide();
    w.chooseWhat (midiID);
    auto& status = w.panel->getStatusLabel();
    const auto& palette = phazite::ui::getPalette (status);

    {
        const phazite::WholeFileHook failing (isNoMidiFile);
        CHECK (w.exportIt() == juce::String ("Phazite couldn't export the notes: Phazite couldn't write Song.mid."));
        CHECK (status.findColour (juce::Label::textColourId) == palette.danger);
        CHECK_FALSE (w.panel->getShowButton().isVisible());
    }

    CHECK (w.exportIt()
           == juce::String ("Exported Song.mid with the notes of 2 tracks (0:24).\nA slide note was left out: MIDI files have no notes "
                            "like it."));
    CHECK (status.findColour (juce::Label::textColourId) == palette.warning);
    w.checkItsLook();

    // A file that is there already, which another window asks about.
    w.open();
    w.chooseWhat (midiID);
    w.click (w.panel->getExportButton());
    CHECK_FALSE (w.panel->isExporting());
    REQUIRE (w.asked.size() == 1);
    CHECK (w.asked.getFirst() == w.file.withFileExtension ("mid"));

    // No notes at all.
    phazite::setTrackMuted (w.get(), w.keys, true);
    phazite::setTrackMuted (w.get(), w.bass, true);
    w.open();
    w.chooseWhat (midiID);
    CHECK (w.panel->getAbout() == juce::String ("No track plays any notes, so there is no MIDI file to export."));
    CHECK_FALSE (w.panel->getExportButton().isEnabled());
    w.chooseWhat (songID);
    CHECK (w.panel->getExportButton().isEnabled());
}

//==============================================================================
namespace
{
// A project called Song open in the app's session, with the clip's command; and what came of it.
struct OpenSession
{
    OpenSession()
    {
        session.emplace (phazite::test::getEngineContext(), recent, projects, temp.folder.getChildFile ("Unsaved"));
        session->setAutoSave (false);
        session->onError = [] (const juce::String& title, const juce::String& message)
        { FAIL_CHECK ((title + ": " + message).toStdString()); };
        session->onNotice = [this] (const juce::String& title, const juce::String& text) { notices.add (title + ": " + text); };
        session->addCommands (registry, host);
        juce::String error;
        const auto file = phazite::Project::create (projects, "Song", error)->getFile();
        session->openProject (file);
        REQUIRE (session->getProject() != nullptr);
        REQUIRE (phazite::test::waitForVersionHistory (session->getContext()));
        lead = phazite::getTrackIDs (get()).front();
        phazite::setTrackName (get(), lead, "Lead");
        phazite::test::dispatchPendingMessages();
    }

    ~OpenSession()
    {
        if (session.has_value())
            phazite::test::checkSessionIdle (*session);
    }

    phazite::Song& get() const { return session->getProject()->getSong(); }
    juce::File getRenders() const { return session->getProject()->getRendersFolder(); }

    TrackID addTrack (const juce::String& name) const
    {
        const auto track = phazite::insertTrack (get(), phazite::getTrackIDs (get()).back(), nullptr);
        phazite::setTrackName (get(), track, name);
        return track;
    }

    // A clip of a bar with these notes, a beat each, one after the other.
    ClipID addClip (TrackID track, double start, const juce::String& name, std::initializer_list<int> pitches) const
    {
        const auto clip = phazite::test::addMidiClip (get(), track, { at (start), at (start + 4.0) }, name);
        auto beat = 0.0;

        for (const auto pitch : pitches)
        {
            phazite::test::addMidiNote (get(), clip, pitch, at (beat), lasting (0.75), 60 + pitch / 2);
            beat += 1.0;
        }

        return clip;
    }

    void select (std::initializer_list<ClipID> clips)
    {
        session->getSelection().deselectAll();

        for (const auto clip : clips)
            session->getSelection().addToSelection (clip);
    }

    bool isEnabled() const { return registry.find ("clip.exportMidi")->isEnabled(); }

    // Runs the command, and waits for what it says then: the file it wrote, or why it wrote none.
    juce::String exportThem()
    {
        host.finished.clear();
        host.wrote.clear();
        REQUIRE (isEnabled());
        REQUIRE (registry.invoke ("clip.exportMidi"));
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! host.finished.isEmpty(); }));
        phazite::test::dispatchPendingMessages();
        REQUIRE (host.finished.size() == 1);
        REQUIRE (host.wrote.size() <= 1);
        return host.wrote.isEmpty() ? host.finished[0] : host.wrote.getFirst().getFullPathName();
    }

    phazite::test::TemporaryFolder temp;
    const juce::File projects = temp.folder.getChildFile ("Projects");
    phazite::Settings settings; // in memory
    phazite::RecentProjects recent { settings };
    phazite::test::TestProgressHost host;
    phazite::CommandRegistry registry;
    std::optional<phazite::ProjectSession> session;
    juce::StringArray notices;
    TrackID lead;
};

// The notes of a clip, in time order, by all that they are but their IDs.
juce::String describeNotes (const phazite::Song& song, ClipID clip)
{
    juce::StringArray all;

    for (const auto& note : phazite::getClipNotesValue (song, clip).notes)
        all.add (phazite::test::describeBeats (note.start.inBeats()) + ": " + juce::String (note.pitch) + " for "
                 + phazite::test::describeBeats (note.length.inBeats()) + " v" + juce::String (note.velocity) + " ch"
                 + juce::String (note.channel));

    all.sort (false);
    return all.joinIntoString ("; ");
}

// The file of clips, track by track, from the first's start to the last's end.
juce::MemoryBlock makeFileOf (const phazite::Song& song, const juce::String& name, const std::vector<phazite::MidiFileTrack>& tracks,
                              double from, double to)
{
    return phazite::makeMidiFile (song, name, tracks, { at (from), at (to) }).bytes;
}
} // namespace

TEST_CASE ("A MIDI clip exports as a MIDI file named after it, which imported again holds the same notes")
{
    OpenSession s;
    const auto riff = s.addClip (s.lead, 4.0, "Riff", { 60, 67, 63 });
    s.select ({ riff });
    const auto before = s.get().getHistory().getUndoNames();
    const auto file = s.getRenders().getChildFile ("Riff.mid");
    CHECK (s.exportThem() == file.getFullPathName());
    CHECK (s.host.finished[0] == juce::String ("Export as MIDI File: ok"));
    CHECK (s.notices.isEmpty());
    CHECK (readBytes (file) == makeFileOf (s.get(), "Riff", { { "Riff", { riff } } }, 4.0, 8.0));
    CHECK (s.get().getHistory().getUndoNames() == before); // nothing of the song changed

    const auto back = phazite::importFile (s.get(), s.addTrack ("Again"), file, at (4.0));
    REQUIRE (back.isValid());
    CHECK (phazite::getClipRange (s.get(), back) == phazite::getClipRange (s.get(), riff));
    CHECK (phazite::getClipName (s.get(), back) == juce::String ("Riff"));
    CHECK (describeNotes (s.get(), back) == describeNotes (s.get(), riff));
    CHECK (describeNotes (s.get(), back).contains ("60 for 0.750000 v90 ch1"));

    // Again, changed: beside the file that is there, which stays as it was.
    const auto bytes = readBytes (file);
    phazite::test::addMidiNote (s.get(), riff, 72, at (3.0), lasting (0.5));
    CHECK (s.exportThem() == file.getSiblingFile ("Riff 2.mid").getFullPathName());
    CHECK (readBytes (file) == bytes);
    CHECK (readBytes (file.getSiblingFile ("Riff 2.mid")) != bytes);
    CHECK (s.exportThem() == file.getSiblingFile ("Riff 3.mid").getFullPathName());
}

TEST_CASE ("Several clips export into one MIDI file, with a track for each that they are on, from the first's start to the last's end")
{
    OpenSession s;
    const auto riff = s.addClip (s.lead, 4.0, "Riff", { 60, 67 });
    const auto answer = s.addClip (s.lead, 12.0, "Answer", { 63, 65 });
    s.addClip (s.lead, 20.0, "Not chosen", { 70 });
    const auto low = s.addClip (s.addTrack ("Bass"), 8.0, "Low", { 36 });

    // All on one track: named after it.
    s.select ({ answer, riff });
    CHECK (s.exportThem() == s.getRenders().getChildFile ("Lead.mid").getFullPathName());
    CHECK (readBytes (s.getRenders().getChildFile ("Lead.mid"))
           == makeFileOf (s.get(), "Lead", { { "Lead", { riff, answer } } }, 4.0, 16.0));

    // On two: after the project.
    s.select ({ low, answer, riff });
    CHECK (s.exportThem() == s.getRenders().getChildFile ("Song.mid").getFullPathName());
    CHECK (readBytes (s.getRenders().getChildFile ("Song.mid"))
           == makeFileOf (s.get(), "Song", { { "Lead", { riff, answer } }, { "Bass", { low } } }, 4.0, 16.0));
}

TEST_CASE ("The selected clips export as MIDI though they or their track are silent, and only where they have notes that play")
{
    OpenSession s;
    CHECK_FALSE (s.isEnabled()); // nothing selected
    const auto riff = s.addClip (s.lead, 4.0, "Riff", { 60, 67 });
    const auto empty = s.addClip (s.lead, 8.0, "Empty", {});
    const auto silent = s.addClip (s.lead, 12.0, "Silent", { 62 });
    phazite::toggleNotesMuted (s.get(), { phazite::NoteRef { silent, phazite::getClipNotesValue (s.get(), silent).notes.front().id } });
    const auto other = s.addTrack ("Beat");
    const auto sound = phazite::test::addAudioClip (s.get(), other, "Beat",
                                                    phazite::test::writeSound (s.temp.folder.getChildFile ("Beat.wav"), 2.0), 0.0, 2.0);

    for (const auto clip : { empty, silent, sound })
    {
        CAPTURE (phazite::getClipName (s.get(), clip).toStdString());
        s.select ({ clip });
        CHECK_FALSE (s.isEnabled());
    }

    // The sound has no part in it, and the file starts where the first of the clips with notes does.
    s.select ({ sound, empty, riff });
    CHECK (s.exportThem() == s.getRenders().getChildFile ("Lead.mid").getFullPathName());
    CHECK (readBytes (s.getRenders().getChildFile ("Lead.mid"))
           == makeFileOf (s.get(), "Lead", { { "Lead", { riff, empty } } }, 4.0, 12.0));

    // Muted, its track too, and the other soloed: the same notes.
    s.select ({ riff });
    const auto heard = makeFileOf (s.get(), "Riff", { { "Riff", { riff } } }, 4.0, 8.0);
    phazite::toggleClipsMuted (s.get(), { riff });
    phazite::setTrackMuted (s.get(), s.lead, true);
    phazite::setTrackSoloed (s.get(), other, true);
    CHECK (s.exportThem() == s.getRenders().getChildFile ("Riff.mid").getFullPathName());
    CHECK (readBytes (s.getRenders().getChildFile ("Riff.mid")) == heard);
}

TEST_CASE ("A clip's MIDI file has a name that every system takes, whatever the clip is called")
{
    OpenSession s;
    const auto clip = s.addClip (s.lead, 0.0, "", { 60 });
    s.select ({ clip });

    struct Name
    {
        const char* clip;
        const char* file;
    };

    for (const auto& [name, file] : std::initializer_list<Name> { { "Verse/Chorus: \"a\"?", "VerseChorus a.mid" },
                                                                  { "CON", "CON_.mid" },
                                                                  { "~Hook...", "_Hook.mid" },
                                                                  { "???", "Notes.mid" },
                                                                  { "", "Lead.mid" } }) // its track's, where it has none
    {
        CAPTURE (juce::String (name).toStdString());
        phazite::renameClips (s.get(), { clip }, name);
        CHECK (s.exportThem() == s.getRenders().getChildFile (file).getFullPathName());
    }
}

TEST_CASE ("A clip's MIDI file says how it differs from the clip, or why it couldn't be written")
{
    OpenSession s;
    const auto riff = s.addClip (s.lead, 4.0, "Riff", { 60, 67 });
    s.select ({ riff });

    {
        const phazite::WholeFileHook failing (isNoMidiFile);
        CHECK (s.exportThem() == juce::String ("Export as MIDI File: Phazite couldn't write Riff.mid."));
        CHECK (s.host.wrote.isEmpty());
        CHECK_FALSE (s.getRenders().getChildFile ("Riff.mid").exists());
    }

    phazite::toggleNotesPortamento (s.get(), { phazite::NoteRef { riff, phazite::getClipNotesValue (s.get(), riff).notes.back().id } });
    CHECK (s.exportThem() == s.getRenders().getChildFile ("Riff.mid").getFullPathName());
    REQUIRE (s.notices.size() == 1);
    CHECK (s.notices[0]
           == juce::String ("Export as MIDI File: A portamento note was written as a plain note: MIDI files have no notes like it."));
}

TEST_CASE ("A clip of a version open in the song's place exports its notes there, and the version stays open")
{
    OpenSession s;
    auto& context = s.session->getContext();
    const auto riff = s.addClip (s.lead, 4.0, "Riff", { 60, 67 });
    const auto then = makeFileOf (s.get(), "Riff", { { "Riff", { riff } } }, 4.0, 8.0);
    phazite::setVersionDraft (context, "Two notes", {});
    std::optional<juce::Result> saved;
    REQUIRE (phazite::saveVersion (context, [&saved] (juce::Result result) { saved = result; }));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&saved] { return saved.has_value(); }));
    REQUIRE (saved->wasOk());
    REQUIRE (phazite::test::waitForVersionHistory (context));
    const auto version = phazite::getLastVersion (context)->id;

    {
        const phazite::UndoStep step (s.get(), "Add a Note");
        phazite::test::addMidiNote (s.get(), riff, 72, at (3.0), lasting (0.5));
    }

    REQUIRE (phazite::test::finished (context, [&] { return phazite::openVersion (context, version); }));
    REQUIRE (phazite::getOpenVersion (context) == version);
    s.select ({ riff });
    CHECK (s.exportThem() == s.getRenders().getChildFile ("Riff.mid").getFullPathName());
    CHECK (readBytes (s.getRenders().getChildFile ("Riff.mid")) == then);
    CHECK (phazite::getOpenVersion (context) == version);
    REQUIRE (phazite::test::finished (context, [&] { return phazite::backToNow (context); }));
}

TEST_CASE ("A project that has no name yet writes its clips' MIDI files where its exports go, and closing it waits for them")
{
    OpenSession s;
    REQUIRE (s.session->createProject ({}).wasOk());
    REQUIRE (s.session->isUntitled());
    REQUIRE (phazite::test::waitForVersionHistory (s.session->getContext()));
    const auto track =
        phazite::getTrackIDs (s.get()).empty() ? phazite::insertTrack (s.get(), {}, nullptr) : phazite::getTrackIDs (s.get()).front();
    const auto riff = s.addClip (track, 0.0, "Riff", { 60 });
    s.select ({ riff });
    const auto folder = s.projects.getSiblingFile ("Exports");
    CHECK (s.exportThem() == folder.getChildFile ("Riff.mid").getFullPathName());

    // The session gone right after the command, as Phazite closes, with the first file still being written and the second
    // waiting its turn: both are there then, and it says nothing more.
    const auto expected = readBytes (folder.getChildFile ("Riff.mid"));
    s.host.finished.clear();
    std::atomic<bool> closing { false };
    const phazite::WholeFileHook slow (
        [&closing] (const juce::File& file)
        {
            if (isNoMidiFile (file))
                return true;

            for (const auto began = juce::Time::getMillisecondCounter();
                 ! closing && juce::Time::getMillisecondCounter() - began < (juce::uint32) phazite::test::hangTimeout;)
                juce::Thread::sleep (1);

            juce::Thread::sleep (50); // the session goes meanwhile
            return true;
        });
    REQUIRE (s.registry.invoke ("clip.exportMidi"));
    REQUIRE (s.registry.invoke ("clip.exportMidi"));
    closing = true;
    s.session.reset();
    CHECK (readBytes (folder.getChildFile ("Riff 2.mid")) == expected);
    CHECK (readBytes (folder.getChildFile ("Riff 3.mid")) == expected);
    phazite::test::dispatchPendingMessages();
    CHECK (s.host.finished.isEmpty());
}

TEST_CASE ("A MIDI clip's right-click menu offers to export it as a MIDI file")
{
    const phazite::test::ScopedDisplay display;
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& song = *phazite::findSong (screen.session.getContext());
    const auto track = phazite::insertTrack (song, {}, nullptr);
    phazite::test::addMidiNote (song, phazite::test::addMidiClip (song, track, { at (0.0), at (8.0) }, "Riff"), 60, at (0.0),
                                lasting (1.0));
    phazite::test::dispatchPendingMessages();
    screen.window.showFrame (0.1);

    auto* playlist = phazite::test::findAll<phazite::ui::Playlist> (screen.shell).getFirst();
    REQUIRE (playlist != nullptr);
    auto* lanes = phazite::test::findComponentWithTitle (*playlist, "Tracks");
    REQUIRE (lanes != nullptr);
    const auto clips = phazite::test::findAll<juce::Component> (*lanes);
    juce::Component* clip = nullptr;

    for (auto* component : clips)
        if (component->getTitle() == juce::String ("Riff"))
            clip = component;

    REQUIRE (clip != nullptr);
    phazite::test::Mouse mouse (*clip);
    mouse.click (clip->getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);

    if (auto* menu = juce::Component::getCurrentlyModalComponent(); menu != nullptr)
    {
        juce::StringArray items;

        for (auto* item : phazite::test::findAll<juce::Component> (*menu))
            if (const auto handler = static_cast<juce::Component&> (*item).createAccessibilityHandler(); handler != nullptr)
                items.add (handler->getTitle());

        CAPTURE (items.joinIntoString (" | ").toStdString());
        CHECK (items.contains ("Export as MIDI File"));
    }
    else
    {
        CHECK (phazite::test::isMenuShown());
    }

    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages(); // the menu's window goes, which JUCE asserts on Windows if the program ends first
}
