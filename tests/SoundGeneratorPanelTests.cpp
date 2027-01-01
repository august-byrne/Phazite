// SPDX-License-Identifier: AGPL-3.0-or-later
// The Sound Generator window's panel (src/ui/shell/SoundGeneratorPanel.h), driven as the user would, by its buttons: a set
// made of the words typed, the same that sound.generate makes; its cards, played, locked, varied, kept and starred; and a
// sound tried on a drum track's pad and kept there, or put back.
#include "ButtonIntentWalk.h"
#include "PaintCheck.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "app/AppServices.h"
#include "devices/drums/DrumSampler.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/base/internal/SongHistory.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/CommandValue.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/generator/SoundRecipes.h"
#include "model/mixer/MixerModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/engine/Preview.h"
#include "services/SoundGenerator.h"
#include "ui/input/LibraryDrag.h"
#include "ui/shell/SoundGeneratorPanel.h"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace
{
using phazite::devices::drums::DrumRecipe;
using phazite::devices::drums::Trait;
using phazite::test::dispatchPendingMessages;
using phazite::test::TestSong;

// The panel in a window, over a song with a drum sampler on its one track, which is selected.
struct PanelScreen
{
    PanelScreen()
    {
        drums = song.setInstrument (song.firstTrack, phazite::devices::DrumSampler::typeID);
        song.rename (song.firstTrack, "Beat");
        getSelection (song.context).selectOnly (song.firstTrack);
        dispatchPendingMessages();
        panel.emplace (song.context, services.soundGenerator, services.settings, *services.previewer);
        window.emplace (*panel, 840, 640);
        dispatchPendingMessages();
    }

    ~PanelScreen()
    {
        window.reset();
        panel.reset();
        phazite::test::runTimersUntil ([this] { return ! services.library.isIndexing(); });
    }

    static void press (juce::Button& button)
    {
        REQUIRE (button.isEnabled());
        button.triggerClick();
        dispatchPendingMessages();
    }

    std::vector<DrumRecipe> getShown() const
    {
        std::vector<DrumRecipe> recipes;

        if (const auto* set = services.soundGenerator.getSet())
            for (const auto& sound : set->sounds)
                recipes.push_back (sound.recipe);

        return recipes;
    }

    juce::String getPadName() { return phazite::getDeviceHandle (song.context, drums).getPadName (36); }

    // The pad's sound file as the song names it, or none for a factory sound.
    juce::String getPadPath() const
    {
        return phazite::test::copyDevice (*phazite::findSong (song.context), drums)
            .getChildWithName (phazite::schema::SOUNDS)[phazite::schema::getPadSoundFile (36)]
            .toString();
    }

    phazite::test::TemporaryFolder temp;
    TestSong song;
    phazite::DeviceID drums;
    phazite::AppServices services { phazite::test::getEngineContext(),
                                    { .settingsInMemory = true,
                                      .packsFolder = temp.folder.getChildFile ("Packs"),
                                      .presetsFolder = temp.folder.getChildFile ("Presets"),
                                      .generatedSoundsFolder = temp.folder.getChildFile ("Generated Sounds"),
                                      .pluginInstalls = { .folder = temp.folder.getChildFile ("Plug-ins"),
                                                          .discard = phazite::PluginInstalls::deleteInstead } } };
    std::optional<phazite::ui::SoundGeneratorPanel> panel;
    std::optional<phazite::test::TestWindow> window;
};
} // namespace

TEST_CASE ("The Sound Generator: Generate makes a set of the words typed, says which it didn't use, and is what sound.generate makes")
{
    PanelScreen screen;
    auto& panel = *screen.panel;
    CHECK (panel.getNumCards() == 0);
    CHECK (panel.getMessage().isNotEmpty()); // what to do first
    CHECK_FALSE (panel.getBackButton().isEnabled());
    CHECK_FALSE (panel.getHoldButton (Trait::tone).isEnabled()); // no sound to hold it as

    panel.getWordsField().setText ("dark glassy snare", false);
    PanelScreen::press (panel.getCharacterButton (phazite::SoundCharacter::punchy));
    PanelScreen::press (panel.getGenerateButton());
    REQUIRE (panel.getNumCards() == 5);
    CHECK (panel.getMessage() == juce::String ("Not used: glassy."));
    CHECK (panel.getKindBox().getText() == juce::String ("Snare")); // the kind the words named
    phazite::test::checkButtonIntents (panel, "the sound generator");
    phazite::test::checkPaints (panel, "the sound generator");

    // The command, asked the same with the seed the window took, gives the same sounds, and the window shows them.
    const auto made = screen.getShown();
    phazite::CommandRegistry registry;
    phazite::addSoundGeneratorCommands (registry, screen.services.soundGenerator, screen.song.context);
    auto arguments = phazite::CommandValue::makeRecord();
    arguments.set ("words", "punchy dark snare");
    arguments.set ("seed", screen.services.soundGenerator.getSet()->seed);
    auto ran = false;
    registry.invoke ("sound.generate", arguments, [&ran] (phazite::CommandResult result) { ran = result.ok; });
    CHECK (ran);
    CHECK ((screen.getShown() == made));
    dispatchPendingMessages();
    CHECK (panel.getNumCards() == 5);

    // Another set, and back to the first through both.
    PanelScreen::press (panel.getGenerateButton());
    CHECK_FALSE ((screen.getShown() == made));
    PanelScreen::press (panel.getBackButton());
    CHECK ((screen.getShown() == made));
    PanelScreen::press (panel.getForwardButton());
    CHECK_FALSE (panel.getForwardButton().isEnabled());

    // As many as the field says, which is a whole number however it is typed.
    auto& count = panel.getCountField();
    CHECK (count.getTextFromValue (count.getValue()) == "5");
    count.setValue (count.getValueFromText ("7.4"), juce::sendNotificationSync);
    CHECK (count.getTextFromValue (count.getValue()) == "7");
    PanelScreen::press (panel.getGenerateButton());
    CHECK (panel.getNumCards() == 7);
}

TEST_CASE ("The Sound Generator's cards: Lock keeps a sound, Hold a trait of the one played last, and More Like This varies one")
{
    PanelScreen screen;
    auto& panel = *screen.panel;
    PanelScreen::press (panel.getGenerateButton());
    REQUIRE (panel.getNumCards() == 5);
    const auto first = screen.getShown();

    PanelScreen::press (panel.getCard (1).getLockButton());
    CHECK (panel.getCard (1).getLockButton().getToggleState());
    PanelScreen::press (panel.getCard (3).getPlayButton());
    PanelScreen::press (panel.getHoldButton (Trait::tone));
    CHECK (panel.getHoldButton (Trait::tone).getToggleState());

    PanelScreen::press (panel.getGenerateButton());
    const auto second = screen.getShown();
    REQUIRE (second.size() == 5);
    CHECK ((second[1] == first[1]));
    CHECK (panel.getCard (1).getLockButton().getToggleState());

    for (const auto place : { 0, 2, 3, 4 })
    {
        CHECK_FALSE ((second[(std::size_t) place] == first[(std::size_t) place]));
        CHECK (second[(std::size_t) place].get (Trait::tone) == first[3].get (Trait::tone));
    }

    PanelScreen::press (panel.getCard (1).getLockButton());
    PanelScreen::press (panel.getHoldButton (Trait::tone)); // let go, though no sound of this set was played
    CHECK_FALSE (panel.getHoldButton (Trait::tone).getToggleState());
    PanelScreen::press (panel.getCard (2).getMoreButton());

    for (const auto& recipe : screen.getShown())
        CHECK (phazite::getSoundDistance (recipe, second[2]) <= phazite::SoundGenerator::defaultDistance);

    // Star and Keep, on their own files.
    PanelScreen::press (panel.getCard (0).getFavoriteButton());
    CHECK (panel.getCard (0).getFavoriteButton().getToggleState());
    CHECK (screen.services.library.getFavorites().size() == 1);
    PanelScreen::press (panel.getCard (0).getKeepButton());
    const auto generated = screen.song.getProject().getFile().getSiblingFile ("Generated");
    CHECK (generated.getNumberOfChildFiles (juce::File::findFiles) == 1);
}

TEST_CASE ("Escape stops what the Sound Generator plays, puts back what it tries in the song, and closes it once it does neither")
{
    PanelScreen screen;
    auto& panel = *screen.panel;
    auto closed = 0;
    panel.onClose = [&closed] { ++closed; };
    const auto pressEscape = [&panel]
    {
        CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        dispatchPendingMessages();
    };

    PanelScreen::press (panel.getGenerateButton());
    REQUIRE (panel.getNumCards() == 5);
    PanelScreen::press (panel.getCard (0).getPlayButton());
    REQUIRE (screen.services.previewer->isPlaying());
    pressEscape();
    CHECK_FALSE (screen.services.previewer->isPlaying());
    CHECK (closed == 0);

    const auto before = screen.getPadName();
    PanelScreen::press (panel.getTryButton());
    PanelScreen::press (panel.getCard (0).getPlayButton());
    REQUIRE (screen.getPadName() != before);
    CHECK (panel.getMessage().isNotEmpty()); // that it plays on the track
    pressEscape();
    CHECK (screen.getPadName() == before);
    CHECK (panel.getMessage().isEmpty());
    CHECK (closed == 0);

    pressEscape();
    CHECK (closed == 1);
    CHECK_FALSE (panel.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey))); // it plays the song, as anywhere
}

TEST_CASE ("The Sound Generator tries sounds on the selected drum track's pad: Keep leaves one there as one undo step, else the old "
           "one comes back")
{
    PanelScreen screen;
    auto& panel = *screen.panel;
    auto& history = *screen.song.context.getSongHistory();
    const auto before = screen.getPadName();
    const auto stepBefore = history.getUndoName();

    CHECK (panel.getTryButton().getButtonText() == juce::String ("Try on Beat"));
    PanelScreen::press (panel.getGenerateButton()); // kicks, as the list starts
    REQUIRE (panel.getNumCards() == 5);
    PanelScreen::press (panel.getTryButton());
    REQUIRE (panel.getTryButton().getToggleState());

    PanelScreen::press (panel.getCard (0).getPlayButton());
    const auto tried = screen.getPadName();
    CHECK (tried == "Kick " + juce::String (screen.getShown()[0].seed));
    PanelScreen::press (panel.getCard (1).getPlayButton());
    CHECK (screen.getPadName() == "Kick " + juce::String (screen.getShown()[1].seed));

    // Switched off, the old one is back, and there is nothing to undo.
    PanelScreen::press (panel.getTryButton());
    CHECK (screen.getPadName() == before);
    CHECK (history.getUndoName() == stepBefore);

    // Hidden, as its window closed, too.
    PanelScreen::press (panel.getTryButton());
    PanelScreen::press (panel.getCard (2).getPlayButton());
    CHECK (screen.getPadName() != before);
    panel.setVisible (false);
    dispatchPendingMessages();
    CHECK (screen.getPadName() == before);
    panel.setVisible (true);

    // Kept: one step, which takes it back whole.
    PanelScreen::press (panel.getCard (3).getPlayButton());
    PanelScreen::press (panel.getCard (3).getKeepButton());
    CHECK (panel.getMessage() == juce::String ("Kept on Beat"));
    CHECK (screen.getPadName() == "Kick " + juce::String (screen.getShown()[3].seed));
    CHECK (screen.getPadPath() == "Audio/" + screen.getPadName() + ".wav");
    CHECK (history.getUndoName() != stepBefore);
    CHECK_FALSE (screen.song.getProject().hasKeptSounds()); // it went onto the pad instead
    phazite::undo (*phazite::findSong (screen.song.context));
    CHECK (screen.getPadName() == before);
    CHECK (history.getUndoName() == stepBefore);
}

TEST_CASE ("A sound the Sound Generator tries goes back once its track is left for one it can't play on or its card goes, and stays as "
           "its track is deleted, which Undo brings back with it")
{
    PanelScreen screen;
    auto& panel = *screen.panel;
    auto& previewer = *screen.services.previewer;
    const auto lead = screen.song.addTrack ("Lead");
    screen.song.setInstrument (lead, phazite::devices::Synth::typeID);
    auto& selection = getSelection (screen.song.context);
    selection.selectOnly (screen.song.firstTrack);
    dispatchPendingMessages();
    const auto before = screen.getPadName();
    PanelScreen::press (panel.getGenerateButton());
    REQUIRE (panel.getNumCards() == 5);
    PanelScreen::press (panel.getTryButton());

    // Another sound, clicked with a track selected that plays no pads: it plays by itself.
    PanelScreen::press (panel.getCard (0).getPlayButton());
    REQUIRE (screen.getPadName() != before);
    CHECK_FALSE (previewer.isPlaying());
    selection.selectOnly (lead);
    dispatchPendingMessages();
    PanelScreen::press (panel.getCard (1).getPlayButton());
    CHECK (screen.getPadName() == before);
    CHECK (previewer.isPlaying());

    // Another set in place of the one it is in.
    selection.selectOnly (screen.song.firstTrack);
    dispatchPendingMessages();
    PanelScreen::press (panel.getCard (0).getPlayButton());
    REQUIRE (screen.getPadName() != before);
    PanelScreen::press (panel.getGenerateButton());
    CHECK (screen.getPadName() == before);

    // One that stays in the next set, as it is locked, plays on.
    PanelScreen::press (panel.getCard (2).getLockButton());
    PanelScreen::press (panel.getCard (2).getPlayButton());
    const auto tried = screen.getPadName();
    REQUIRE (tried != before);
    PanelScreen::press (panel.getGenerateButton());
    CHECK (screen.getPadName() == tried);

    // Its track deleted keeps it first, as any other change does: a sound clicked plays by itself then.
    auto& song = *phazite::findSong (screen.song.context);

    {
        const phazite::UndoStep step (song, "Delete Track");
        phazite::deleteTracks (song, { screen.song.firstTrack }, &selection);
    }

    dispatchPendingMessages();
    REQUIRE_FALSE (phazite::test::hasTrack (song, screen.song.firstTrack));
    PanelScreen::press (panel.getCard (1).getPlayButton());
    CHECK (previewer.isPlaying());
    phazite::undo (song);
    CHECK (screen.getPadName() == tried);
    CHECK (screen.getPadPath() == "Audio/" + tried + ".wav");
}

TEST_CASE ("The Sound Generator stops what it plays itself, and leaves what the browser or another window plays")
{
    PanelScreen screen;
    auto& panel = *screen.panel;
    auto& previewer = *screen.services.previewer;
    auto closed = 0;
    panel.onClose = [&closed] { ++closed; };
    PanelScreen::press (panel.getGenerateButton());
    REQUIRE (panel.getNumCards() == 5);

    PanelScreen::press (panel.getCard (0).getPlayButton());
    REQUIRE (previewer.isPlaying());
    juce::AudioBuffer<float> others (1, 48000 * 60);
    others.clear();
    REQUIRE (previewer.playSound (others, 48000.0));
    CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (closed == 1); // it plays nothing of its own any more
    panel.setVisible (false);
    dispatchPendingMessages();
    CHECK (previewer.isPlaying());
    panel.setVisible (true);

    PanelScreen::press (panel.getCard (0).getPlayButton());
    panel.setVisible (false);
    dispatchPendingMessages();
    CHECK_FALSE (previewer.isPlaying());
}

TEST_CASE ("A file dragged from the Sound Generator drops as one of the browser's does, and is no item for its Recent")
{
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Kick 1.wav");
    const auto description = phazite::ui::makeFileDrag (file);
    CHECK (phazite::ui::getDraggedFile (description) == std::optional<juce::File> (file));
    CHECK (phazite::ui::getDraggedKey (description).isEmpty());
    CHECK_FALSE (phazite::ui::getDraggedDevice (description).has_value());
}
