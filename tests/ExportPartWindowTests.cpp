// SPDX-License-Identifier: AGPL-3.0-or-later
// The Export window with a song that has parts to choose from (src/ui/shell/ExportPanel.h): its loop and its sections, each as
// the song has it or as a loop, into a file or a folder of stems named after it; and what it says of a song that a plug-in is
// missing from. What such exports sound like is in ExportPartTests.cpp, the rest of the window in ExportTests.cpp.
#include "ButtonIntentWalk.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestLabels.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Loop.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/ExportScope.h"
#include "services/Settings.h"
#include "ui/shell/ExportPanel.h"
#include "ui/theme/LookAndFeel.h"

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using phazite::BeatRange;
using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::TrackID;
using phazite::test::at;
using phazite::test::TestSong;

namespace
{
constexpr int songID = 1, stemsID = 2; // what is exported, as the window lists it

// A song of twelve bars at 120 BPM in 4/4 (24 s): a clip of eight seconds on Drums in its first four bars and in its last four,
// and on Bass in its last four alone. With a section for each four, Verse, Break and Chorus, and bars 3 and 4 looped; or none of
// these. And its Export window, as the app makes it (src/app/MainWindow.cpp).
struct PartsWindow
{
    explicit PartsWindow (bool hasParts = true)
    {
        song.rename (song.firstTrack, "Drums");
        bass = song.addTrack ("Bass");
        const auto sound = phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 8.0);

        for (const auto& [track, beat] :
             std::initializer_list<std::pair<TrackID, double>> { { song.firstTrack, 0.0 }, { song.firstTrack, 32.0 }, { bass, 32.0 } })
            song.addAudioClip (track, sound, beat);

        if (hasParts)
        {
            auto beat = 0.0;

            for (const auto* name : { "Verse", "Break", "Chorus" })
            {
                phazite::insertSection (get(), at (beat), { .name = name, .length = phazite::test::lasting (16.0) });
                beat += 16.0;
            }

            phazite::loopBeatRange (get(), 8.0, 16.0);
        }

        open();
    }

    void open()
    {
        mouse.reset();
        window.reset();
        juce::StringArray stemNames;

        for (const auto track : phazite::getStemChannels (get()))
            stemNames.add (phazite::getTrackName (get(), track));

        panel.emplace (
            settings, file, 24.0, stemNames,
            [this] (const ExportSettings& chosen, const juce::File& to, std::function<void (const ExportReport&)> onFinished)
            { return phazite::startExport (get(), to, chosen, std::move (onFinished)); }, std::nullopt, phazite::getSongParts (get()));
        panel->askToReplace = [this] (const juce::File& existing, std::function<void (bool)> answer)
        {
            asked.add (existing);
            answer (false);
        };
        window.emplace (*panel, 560, 660);
        mouse.emplace (*panel);
    }

    phazite::Song& get() const { return *phazite::findSong (song.context); }

    juce::StringArray getChoices()
    {
        juce::StringArray items;

        for (int i = 0; i < panel->getPartBox().getNumItems(); ++i)
            items.add (panel->getPartBox().getItemText (i));

        return items;
    }

    // As the list's menu does.
    void choose (const juce::String& item)
    {
        const auto index = getChoices().indexOf (item);
        REQUIRE (index >= 0);
        panel->getPartBox().setSelectedItemIndex (index, juce::sendNotificationSync);
    }

    void chooseWhat (int id) { panel->getWhatBox().setSelectedId (id, juce::sendNotificationSync); }
    void click (juce::Component& c) { mouse->click (panel->getLocalPoint (&c, c.getLocalBounds().getCentre())); }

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

    TestSong song;
    TrackID bass;
    phazite::test::TemporaryFolder folder;
    phazite::Settings settings; // in memory
    const juce::File file = folder.folder.getChildFile ("Renders").getChildFile ("Song.wav");
    std::optional<phazite::ui::ExportPanel> panel;
    std::optional<phazite::test::TestWindow> window;
    std::optional<phazite::test::Mouse> mouse;
    juce::Array<juce::File> asked; // the files it asked whether to replace, and was told not to
};

// How long a sound file is, in its own samples' seconds: 8 s are exactly so many of them.
double getSeconds (const juce::File& file)
{
    const auto reader = phazite::makeAudioReader (file);
    REQUIRE (reader != nullptr);
    return (double) reader->lengthInSamples / reader->sampleRate;
}
} // namespace

TEST_CASE ("The export window opens with the whole song, and offers its loop and each of its sections by their bars")
{
    const phazite::test::AppFontLook look;
    PartsWindow w;
    CHECK (w.getChoices()
           == juce::StringArray { "The whole song", "The loop (bars 3 to 4)", "Verse (bars 1 to 4)", "Break (bars 5 to 8)",
                                  "Chorus (bars 9 to 12)" });
    CHECK (w.panel->getPartBox().getSelectedItemIndex() == 0);
    CHECK (w.panel->getPartBox().isEnabled());
    CHECK (w.panel->getPartBox().getTooltip() == juce::String ("Exports the whole song, its loop or one of its sections"));
    CHECK_FALSE (w.panel->getLoopBox().isVisible());
    CHECK (w.panel->getPart() == nullptr);
    CHECK_FALSE (w.panel->getSettings().part.has_value());
    CHECK (w.shows ("Export the Song"));
    CHECK (w.panel->getFile() == w.file);

    // In one bar alone, and a section without a name by the name its file has.
    phazite::insertSection (w.get(), at (4.0), { .length = phazite::test::lasting (4.0) });
    phazite::loopBeatRange (w.get(), 8.0, 12.0);
    w.open();
    CHECK (w.getChoices().contains ("The loop (bar 3)"));
    CHECK (w.getChoices().contains ("Section (bar 2)"));

    // Everything has its room, and says what it is for, whatever is chosen.
    for (const auto* item : { "The whole song", "The loop (bar 3)", "Chorus (bars 9 to 12)" })
        for (const auto what : { songID, stemsID })
        {
            CAPTURE (juce::String (item).toStdString());
            CAPTURE (what);
            w.choose (item);
            w.chooseWhat (what);
            phazite::test::checkButtonIntents (*w.panel, "the export window, with parts");
            phazite::test::checkChildrenApart (*w.panel);
            CHECK (phazite::test::findCutControls (*w.panel).joinIntoString (", ") == juce::String());
            CHECK (phazite::test::findCutWords (*w.panel).joinIntoString (", ") == juce::String());

            for (auto* label : phazite::test::findAll<juce::Label> (*w.panel))
                if (label->isVisible() && label->getText() == w.panel->getAbout())
                    CHECK (phazite::test::showsWhole (*label));
        }
}

TEST_CASE ("The export window exports a section as the song has it, into a file named after it, or as a loop where that is ticked")
{
    PartsWindow w;
    w.choose ("Verse (bars 1 to 4)");
    CHECK (w.shows ("Export Part of the Song"));
    CHECK (w.panel->getAbout().startsWith ("Verse (bars 1 to 4) as it sounds in the song (0:08), with what rings on into it"));
    const auto verse = w.file.getSiblingFile ("Song (Verse).wav");
    CHECK (w.panel->getFile() == verse);
    auto& loop = w.panel->getLoopBox();
    CHECK (loop.isVisible());
    CHECK (loop.getButtonText() == juce::String ("As a Loop"));
    CHECK_FALSE (loop.getToggleState());
    auto part = w.panel->getSettings().part;
    REQUIRE (part.has_value());
    CHECK (part->range == BeatRange (at (0.0), at (16.0)));
    CHECK_FALSE (part->loops);
    CHECK (w.exportIt().startsWith ("Exported Song (Verse).wav: 0:08, "));
    CHECK (getSeconds (verse) >= 8.0);

    // As a loop: exactly as long as it is, in a file of its own beside that one.
    w.click (loop);
    CHECK (loop.getToggleState());
    const auto verseLoop = w.file.getSiblingFile ("Song (Verse Loop).wav");
    CHECK (w.panel->getFile() == verseLoop);
    CHECK (w.panel->getAbout().startsWith ("Verse (bars 1 to 4) as a loop: exactly 0:08, with what rings on past its end in its start"));
    part = w.panel->getSettings().part;
    REQUIRE (part.has_value());
    CHECK (part->range == BeatRange (at (0.0), at (16.0)));
    CHECK (part->loops);
    const auto before = verse.getSize();
    CHECK (w.exportIt().startsWith ("Exported Song (Verse Loop).wav: 0:08, "));
    CHECK (getSeconds (verseLoop) == doctest::Approx (8.0).epsilon (1.0e-9));
    CHECK (verse.getSize() == before);
    CHECK (w.asked.isEmpty());
    w.click (loop);
    CHECK (w.panel->getFile() == verse);

    // The whole song again, and the next window opens with it too: the part is the song's own, not one for the next export.
    w.choose ("The whole song");
    CHECK (w.shows ("Export the Song"));
    CHECK (w.panel->getFile() == w.file);
    CHECK_FALSE (loop.isVisible());
    CHECK_FALSE (w.panel->getSettings().part.has_value());
    w.choose ("Verse (bars 1 to 4)");
    w.open();
    CHECK (w.panel->getPartBox().getSelectedItemIndex() == 0);
    CHECK_FALSE (w.panel->getSettings().part.has_value());
}

TEST_CASE ("The export window exports the song's loop so that it repeats, unless its box is unticked")
{
    PartsWindow w;
    auto& loop = w.panel->getLoopBox();
    w.choose ("The loop (bars 3 to 4)");
    CHECK (loop.isVisible());
    CHECK (loop.getToggleState());
    CHECK (w.panel->getAbout().startsWith ("The loop (bars 3 to 4) as a loop: exactly 0:04, "));
    const auto exported = w.file.getSiblingFile ("Song (Loop).wav");
    CHECK (w.panel->getFile() == exported);
    auto part = w.panel->getSettings().part;
    REQUIRE (part.has_value());
    CHECK (part->range == BeatRange (at (8.0), at (16.0)));
    CHECK (part->loops);
    CHECK (w.exportIt().startsWith ("Exported Song (Loop).wav: 0:04, "));
    CHECK (getSeconds (exported) == doctest::Approx (4.0).epsilon (1.0e-9));

    w.click (loop);
    part = w.panel->getSettings().part;
    REQUIRE (part.has_value());
    CHECK_FALSE (part->loops);
    CHECK (w.panel->getAbout().startsWith ("The loop (bars 3 to 4) as it sounds in the song (0:04), "));

    // A section isn't exported as a loop unless told so, and the loop is again each time it is chosen.
    w.choose ("Chorus (bars 9 to 12)");
    CHECK_FALSE (loop.getToggleState());
    w.choose ("The loop (bars 3 to 4)");
    CHECK (loop.getToggleState());
}

TEST_CASE ("The export window exports the stems of a part's channels into a folder named after it")
{
    PartsWindow w;
    w.chooseWhat (stemsID);
    CHECK (w.panel->getAbout().startsWith ("A file for each channel that reaches the master: Drums and Bass."));
    w.choose ("Verse (bars 1 to 4)");
    CHECK (w.shows ("Export Stems"));
    CHECK (w.panel->getAbout().startsWith (
        "A file for each channel that plays there: Drums. Each has Verse (bars 1 to 4) as it sounds in the song (0:08)"));
    const auto verse = w.file.getSiblingFile ("Song (Verse) Stems");
    CHECK (w.panel->getDestination() == verse);
    CHECK (w.exportIt() == juce::String ("Exported 1 stem into Song (Verse) Stems (0:08 with their tails)."));
    CHECK (verse.getNumberOfChildFiles (juce::File::findFiles) == 1);
    CHECK (verse.getChildFile ("01 Drums.wav").existsAsFile());

    w.choose ("Chorus (bars 9 to 12)");
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getAbout().startsWith (
        "A file for each channel that plays there: Drums and Bass. Each has Chorus (bars 9 to 12) as a loop, exactly 0:08, "));
    CHECK (w.exportIt() == juce::String ("Exported 2 stems into Song (Chorus Loop) Stems, each exactly 0:08 long."));
    const auto chorus = w.file.getSiblingFile ("Song (Chorus Loop) Stems");
    CHECK_FALSE (w.file.getSiblingFile ("Song (Chorus) Stems").exists());

    for (const auto* stem : { "01 Drums.wav", "02 Bass.wav" })
        CHECK (getSeconds (chorus.getChildFile (stem)) == doctest::Approx (8.0).epsilon (1.0e-9));

    // Nothing plays in the break, but that what played before it may ring on into it, as the song has it.
    w.choose ("Break (bars 5 to 8)");
    CHECK (w.panel->getAbout().startsWith ("A file for each channel that plays there: Drums. "));
    CHECK (w.panel->getExportButton().isEnabled());
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getAbout() == juce::String ("No channel plays anything in this part of the song, so it has no stems to export."));
    CHECK_FALSE (w.panel->getExportButton().isEnabled());
    w.chooseWhat (songID);
    CHECK (w.panel->getExportButton().isEnabled());
}

TEST_CASE ("The export window keeps the file chosen for each part while others are chosen, all in the folder chosen last")
{
    PartsWindow w;
    const auto elsewhere = w.folder.folder.getChildFile ("Elsewhere");
    w.choose ("Chorus (bars 9 to 12)");
    w.panel->setFile (elsewhere.getChildFile ("Hook 1.2.wav")); // as the file chooser does
    w.choose ("Verse (bars 1 to 4)");
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Song (Verse).wav"));
    w.choose ("The whole song");
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Song.wav"));
    w.panel->getFormatBox().setSelectedId (2, juce::sendNotificationSync); // FLAC
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Song.flac"));
    w.choose ("Chorus (bars 9 to 12)");
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Hook 1.2.flac"));

    // And for it as a loop another.
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Song (Chorus Loop).flac"));
    w.panel->setFile (elsewhere.getChildFile ("Hook Loop.flac"));
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Hook 1.2.flac"));
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getFile() == elsewhere.getChildFile ("Hook Loop.flac"));
    w.click (w.panel->getLoopBox());

    // The stems' folder, which is named after the part, in the folder chosen for it.
    w.chooseWhat (stemsID);
    CHECK (w.panel->getFolder() == w.file.getSiblingFile ("Song (Chorus) Stems"));
    w.panel->setFolder (elsewhere.getChildFile (w.panel->getFolder().getFileName()));
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getFolder() == elsewhere.getChildFile ("Song (Chorus Loop) Stems"));
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getFolder() == elsewhere.getChildFile ("Song (Chorus) Stems"));
    w.choose ("The whole song");
    CHECK (w.panel->getFolder() == elsewhere.getChildFile ("Song Stems"));
}

TEST_CASE ("The export window asks before a part's file replaces one that it didn't export")
{
    PartsWindow w;
    const auto there = w.file.getSiblingFile ("Song (Loop).wav");
    REQUIRE (there.create().wasOk());
    w.choose ("The loop (bars 3 to 4)");
    w.click (w.panel->getExportButton());
    CHECK (w.asked == juce::Array<juce::File> { there });
    CHECK_FALSE (w.panel->isExporting());
    CHECK (there.getSize() == 0);
}

TEST_CASE ("The export window asks before one part's sound replaces another's, and not before an export made again")
{
    // The song's loop as a loop and as the song has it, which are in one file, named after the song and the loop.
    PartsWindow w;
    const auto file = w.file.getSiblingFile ("Song (Loop).wav");
    w.choose ("The loop (bars 3 to 4)");
    CHECK (w.exportIt().startsWith ("Exported Song (Loop).wav: 0:04, "));
    CHECK (w.exportIt().startsWith ("Exported Song (Loop).wav: 0:04, "));
    CHECK (w.asked.isEmpty());
    const auto size = file.getSize();
    w.click (w.panel->getLoopBox());
    CHECK (w.panel->getFile() == file);
    w.click (w.panel->getExportButton());
    CHECK (w.asked == juce::Array<juce::File> { file });
    CHECK_FALSE (w.panel->isExporting());
    CHECK (file.getSize() == size);

    // Another part in a file chosen for both.
    w.choose ("Verse (bars 1 to 4)");
    w.panel->setFile (w.file.getSiblingFile ("Idea.wav"));
    CHECK (w.exportIt().startsWith ("Exported Idea.wav: 0:08, "));
    w.choose ("Chorus (bars 9 to 12)");
    w.panel->setFile (w.file.getSiblingFile ("Idea.wav"));
    w.click (w.panel->getExportButton());
    CHECK (w.asked == juce::Array<juce::File> { file, w.file.getSiblingFile ("Idea.wav") });
    CHECK_FALSE (w.panel->isExporting());
}

TEST_CASE ("The export window says how a song gets parts to export where it has none")
{
    PartsWindow w (false);
    CHECK (w.getChoices() == juce::StringArray { "The whole song" });
    CHECK_FALSE (w.panel->getPartBox().isEnabled());
    CHECK (w.panel->getPartBox().getTooltip() == juce::String ("Loop some bars, or give the song sections, to export only those"));
    CHECK (w.exportIt().startsWith ("Exported Song.wav: 0:24, "));
    CHECK_FALSE (w.panel->getPartBox().isEnabled());
}

TEST_CASE ("The export window says in a colour that stands out which plug-ins the song played without, all of it in view")
{
    const phazite::test::AppFontLook look;
    PartsWindow w;
    const auto& palette = phazite::ui::getPalette (*w.panel);
    CHECK_FALSE (w.exportIt().containsChar ('\n'));
    CHECK (w.panel->getStatusLabel().findColour (juce::Label::textColourId) == palette.text);

    const auto addMissing = [&w] (const juce::String& name)
    {
        juce::PluginDescription description;
        description.name = name;
        description.manufacturerName = "Elsewhere";
        description.pluginFormatName = "VST3";
        description.fileOrIdentifier = "C:/Plugins/" + name + ".vst3";
        description.uniqueId = 1234;
        const phazite::UndoStep step (w.get(), "Add Plug-in");
        REQUIRE (phazite::test::addPluginDevice (w.get(), w.bass, description).isValid());
    };

    addMissing ("Serum");
    const auto lines = juce::StringArray::fromLines (w.exportIt());
    REQUIRE (lines.size() == 2);
    CHECK (lines[0].startsWith ("Exported Song.wav: 0:24, "));
    CHECK (lines[1] == juce::String ("Serum (on Bass) isn't installed on this computer, so the song plays without it."));
    CHECK (w.panel->getStatusLabel().findColour (juce::Label::textColourId) == palette.warning);

    // With as much as is ever said of it, and of a song that its ceiling kept quieter than its target.
    phazite::setTrackName (w.get(), w.bass, "Bass with a name as long as a track's usually is");

    for (const auto* name : { "Vintage Tape Machine Deluxe", "The Glue of a Hundred Years", "Spectral Dynamics Studio", "Fourth" })
        addMissing (name);

    w.click (w.panel->getNormalizeBox());
    w.panel->getTargetField().setValue (-5.0, juce::sendNotificationSync);
    w.panel->getCeilingField().setValue (-9.0, juce::sendNotificationSync);
    const auto said = w.exportIt();
    CAPTURE (said.toStdString());
    CHECK (said.contains ("The ceiling kept it "));
    CHECK (said.contains (" and 2 more aren't installed on this computer, so the song plays without them."));
    CHECK (phazite::test::showsWhole (w.panel->getStatusLabel()));

    // A part that the track doesn't play in has nothing to say of it.
    w.choose ("Verse (bars 1 to 4)");
    CHECK_FALSE (w.exportIt().containsChar ('\n'));
    CHECK (w.panel->getStatusLabel().findColour (juce::Label::textColourId) == palette.text);
}
