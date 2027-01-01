// SPDX-License-Identifier: AGPL-3.0-or-later
// The Genre Guide (src/ui/shell/GenreGuidePanel.h) and its picture of a song's sections (OutlineStrip.h), driven as the user
// would, with the mouse and the keys: what it says of each genre, the progressions common in it in the song's key, what its
// two buttons hand on, and that looking things up in it leaves the song as it was. The window it is in is the main window's
// (tests/MainWindowTests.cpp).
#include "ButtonIntentWalk.h"
#include "PaintCheck.h"
#include "TestEngine.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "model/arrangement/Outlines.h"
#include "model/arrangement/internal/Outlines.h"
#include "model/chords/ChordModel.h"
#include "model/chords/Progressions.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/Preview.h"
#include "ui/shell/GenreGuidePanel.h"
#include "ui/shell/OutlineStrip.h"
#include "ui/theme/LookAndFeel.h"

#include <memory>
#include <utility>

namespace
{
using phazite::ui::GenreGuidePanel;

const phazite::Outline& getOutline (const char* id)
{
    const auto* outline = phazite::findOutline (id);
    INFO (id);
    REQUIRE (outline != nullptr);
    return *outline;
}

// The guide over an empty song, or over none, in the app's font.
struct Guide
{
    explicit Guide (bool withSong = true, const char* outlineOfTheSong = nullptr)
    {
        if (withSong)
            setSong (context, song.get());

        if (outlineOfTheSong != nullptr)
            phazite::applyOutline (*song, outlineOfTheSong);

        panel = std::make_unique<GenreGuidePanel> (context, *previewer);
        panel->onUseSections = [this] (const phazite::Outline& outline) { usedOutlines.add (outline.id); };
        panel->onUseProgression = [this] (const phazite::Progression& progression, const juce::String& genre)
        { usedProgressions.add (progression.id + ", " + genre); };
        panel->onClose = [this] { ++timesClosed; };
        window = std::make_unique<phazite::test::TestWindow> (*panel, GenreGuidePanel::defaultWidth, GenreGuidePanel::defaultHeight);
        phazite::test::dispatchPendingMessages();
    }

    ~Guide()
    {
        window = nullptr;
        panel = nullptr;
        setSong (context, nullptr);
    }

    // Whether one of its labels says this.
    bool says (const juce::String& text) const
    {
        for (const auto* label : phazite::test::findAll<juce::Label> (*panel))
            if (label->isShowing() && label->getText() == text)
                return true;

        return false;
    }

    static void clickRow (juce::ListBox& list, int row)
    {
        list.scrollToEnsureRowIsOnscreen (row);
        phazite::test::Mouse (list).click (list.getRowPosition (row, true).getCentre());
        phazite::test::dispatchPendingMessages();
    }

    void chooseGenre (const char* id)
    {
        clickRow (panel->getGenreList(), (int) (&getOutline (id) - phazite::getBuiltInOutlines().data()));
        REQUIRE (panel->getGenre().id == juce::String (id));
    }

    void press (int keyCode)
    {
        window->pressKey (juce::KeyPress (keyCode));
        phazite::test::dispatchPendingMessages();
    }

    phazite::test::AppFontLook look;
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    std::unique_ptr<phazite::Previewer> previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    juce::StringArray usedOutlines, usedProgressions; // what the panel handed on
    int timesClosed = 0;
    std::unique_ptr<GenreGuidePanel> panel;
    std::unique_ptr<phazite::test::TestWindow> window;
};
} // namespace

TEST_CASE ("The Genre Guide says how a genre's songs are built: their tempo, parts and sections, and the chords common in them")
{
    Guide guide;
    auto& panel = *guide.panel;
    phazite::test::checkButtonIntents (panel, "the Genre Guide");

    // Its lists have names for a screen reader, and its buttons say in the hint bar what they do.
    for (const auto* list : { &panel.getGenreList(), &panel.getSectionList(), &panel.getProgressionList() })
        CHECK (list->getTitle().isNotEmpty());

    for (auto* button : { &panel.getPlayButton(), &panel.getUseSectionsButton(), &panel.getUseProgressionButton() })
        CHECK (button->getTooltip().isNotEmpty());

    // Every genre there is an outline of, from the first one, as this song has none.
    CHECK (panel.getGenreList().getListBoxModel()->getNumRows() == (int) phazite::getBuiltInOutlines().size());
    CHECK (&panel.getGenre() == &phazite::getBuiltInOutlines().front());

    // How a house song goes.
    guide.chooseGenre ("house");
    const auto& house = getOutline ("house");
    CHECK (panel.getGenreList().getListBoxModel()->getNameForRow (panel.getGenreList().getSelectedRow()) == juce::String ("House"));

    for (const auto& text : { house.name, house.description, house.beat, house.bass, house.chords, house.sounds })
    {
        CAPTURE (text.toStdString());
        CHECK (guide.says (text));
    }

    CHECK (guide.says ("About 124 BPM, from 118 to 130."));
    CHECK (guide.says ("224 bars, or 7:14 at 124 BPM"));

    // Its sections, each with its length and its tip.
    auto* sections = panel.getSectionList().getListBoxModel();
    REQUIRE (sections->getNumRows() == (int) house.sections.size());
    CHECK (sections->getNameForRow (2)
           == juce::String ("Breakdown, 16 bars: No kick and no bass: chords, a pad and the voice, then a riser in the last four bars."));

    // The progressions common in it, the most typical first, the first one selected: each named with its chords in the song's
    // key as a list, for a screen reader.
    CHECK (panel.getProgressions() == phazite::findCommonProgressions ({ "house" }, house.typicalProgressions));
    CHECK (panel.getProgressions().front()->id == house.typicalProgressions[0]);
    REQUIRE (panel.getProgressions().size() >= 5u);
    CHECK (panel.getSelectedProgression() == panel.getProgressions().front());
    CHECK (guide.says ("in C major"));
    const auto& first = *panel.getProgressions().front();
    CHECK (panel.getProgressionList().getListBoxModel()->getNameForRow (0).startsWith (first.name + ": "));
    CHECK (panel.getProgressionList().getListBoxModel()->getNameForRow (0).endsWith (". " + first.feel));

    // Another genre, and all of it is that one's.
    guide.chooseGenre ("lofi");
    CHECK_FALSE (guide.says (house.description));
    CHECK (guide.says (getOutline ("lofi").description));
    CHECK (sections->getNumRows() == (int) getOutline ("lofi").sections.size());
    CHECK (panel.getProgressions()
           == phazite::findCommonProgressions (getOutline ("lofi").progressionGenres, getOutline ("lofi").typicalProgressions));
    CHECK (panel.getSelectedProgression() == panel.getProgressions().front());
}

TEST_CASE ("The Genre Guide opens at the genre whose outline the song has, and shows its chords in the song's key as it changes")
{
    Guide guide (true, "techno");
    auto& panel = *guide.panel;
    CHECK (panel.getGenre().id == juce::String ("techno"));

    guide.chooseGenre ("pop");
    const auto nameOfFirst = [&panel] { return panel.getProgressionList().getListBoxModel()->getNameForRow (0); };
    const auto namedIn = [&panel] (const phazite::Key& key)
    {
        return phazite::getChordNamesIn (*panel.getProgressions().front(), key)
            .joinIntoString (", ")
            .upToLastOccurrenceOf (", ", false, false);
    };
    CHECK (nameOfFirst().contains (namedIn ({ 0, phazite::Scale::major })));

    // The key set in the song is the guide's too, a tick later.
    const phazite::Key key { 9, phazite::Scale::minor };
    phazite::setLaneKey (guide.context, {}, key);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&guide] { return guide.says ("in A minor"); }));
    CHECK (nameOfFirst().contains (namedIn (key)));
}

TEST_CASE ("Every genre fits the Genre Guide, at the size it opens at and at its least")
{
    Guide guide;
    auto& panel = *guide.panel;

    for (const auto& [width, height] : { std::pair { GenreGuidePanel::defaultWidth, GenreGuidePanel::defaultHeight },
                                         std::pair { GenreGuidePanel::leastWidth, GenreGuidePanel::leastHeight } })
    {
        guide.window->setSize (width, height);
        CAPTURE (width);

        for (const auto& outline : phazite::getBuiltInOutlines())
        {
            CAPTURE (outline.id.toStdString());
            panel.showGenre (outline);
            phazite::test::checkChildrenApart (panel);
            CHECK (phazite::test::findCutControls (panel) == juce::StringArray());
            CHECK (phazite::test::findCutWords (panel) == juce::StringArray());

            // Both lists show more than one of their rows whole.
            for (auto* list : { &panel.getSectionList(), &panel.getProgressionList() })
                CHECK (list->getHeight() >= 2 * list->getRowHeight());

            // The names of its progressions beside their numerals, and their feels, are whole or say all of it in a tooltip.
            auto* rows = panel.getProgressionList().getListBoxModel();
            const juce::Font small { juce::FontOptions (phazite::ui::TextSize::small) };
            const auto room =
                panel.getProgressionList().getVisibleRowWidth() - 2 * ((int) phazite::ui::ListRow::inset + phazite::ui::Space::s);

            for (int row = 0; row < rows->getNumRows(); ++row)
            {
                const auto& progression = *panel.getProgressions()[(size_t) row];
                CAPTURE (progression.name.toStdString());

                if (juce::GlyphArrangement::getStringWidth (small, progression.feel) > (float) room)
                    CHECK (rows->getTooltipForRow (row).contains (progression.feel));
            }
        }
    }
}

TEST_CASE ("The Genre Guide paints in each theme, with a row selected and the keys in each list")
{
    Guide guide;
    auto& panel = *guide.panel;
    guide.chooseGenre ("trance");

    for (const auto theme : { phazite::ui::ThemeName::porcelainDark, phazite::ui::ThemeName::porcelainLight,
                              phazite::ui::ThemeName::highContrast, phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light })
    {
        guide.look.get().setTheme (theme);
        panel.sendLookAndFeelChange();
        Guide::clickRow (panel.getSectionList(), 1);
        phazite::test::checkPaints (panel, "the Genre Guide with a section selected");
        Guide::clickRow (panel.getProgressionList(), 1);
        phazite::test::checkPaints (panel, "the Genre Guide with a progression selected");
    }
}

TEST_CASE ("A section selected in the Genre Guide's list is selected in its picture, and the other way round")
{
    Guide guide;
    auto& panel = *guide.panel;
    auto& strip = panel.getStrip();
    guide.chooseGenre ("house");
    CHECK (strip.getSelected() == -1);

    Guide::clickRow (panel.getSectionList(), 3);
    CHECK (strip.getSelected() == 3);

    phazite::test::Mouse (strip).click (strip.getColumn (5).getCentre());
    CHECK (strip.getSelected() == 5);
    CHECK (panel.getSectionList().getSelectedRow() == 5);

    // Another genre starts with none selected.
    guide.chooseGenre ("techno");
    CHECK (strip.getSelected() == -1);
    CHECK (panel.getSectionList().getSelectedRow() == -1);
}

TEST_CASE ("The picture of a song's sections draws each as wide as it is long and as tall as its energy")
{
    const phazite::test::AppFontLook look;
    phazite::ui::OutlineStrip strip;
    const phazite::test::TestWindow window (strip, 448, 88);
    CHECK (strip.getColumn (0).isEmpty()); // nothing to draw yet
    phazite::test::paintComponent (strip);

    const auto& house = getOutline ("house"); // 224 bars: 2 pixels a bar
    strip.setOutline (house);
    phazite::test::checkPaints (strip, "the picture of a song's sections");

    auto bar = 0;

    for (int i = 0; i < (int) house.sections.size(); ++i)
    {
        CAPTURE (i);
        const auto& section = house.sections[(size_t) i];
        const auto column = strip.getColumn (i), filled = strip.getFilled (i);
        CHECK (column.getX() == 2 * bar);
        bar += section.bars;

        // Up to the gap before the next one, the last one to the end.
        CHECK (column.getRight() == 2 * bar - (i + 1 < (int) house.sections.size() ? phazite::ui::OutlineTint::gap : 0));
        CHECK (filled.getBottom() == column.getBottom());
        CHECK (filled.getHeight()
               == juce::jmax (phazite::ui::OutlineTint::lowest, juce::roundToInt (section.energy * (float) column.getHeight())));
    }

    CHECK (strip.getFilled (6) == strip.getColumn (6)); // the last drop, at full energy
    CHECK (strip.getColumn (8).isEmpty());

    // A section too short for a letter of its name goes without: a punk song's ending, two bars of 78.
    const auto& punk = getOutline ("punk");
    strip.setOutline (punk);
    strip.setSize (775, 88);
    const auto picture = phazite::test::paintComponent (strip);

    const auto showsName = [&] (int section)
    {
        const auto name = strip.getFilled (section).removeFromBottom (phazite::ui::OutlineTint::lowest).reduced (phazite::ui::Space::xs, 2);

        for (int y = name.getY(); y < name.getBottom(); ++y)
            for (int x = name.getX(); x < name.getRight(); ++x)
                if (picture.getPixelAt (x, y) != picture.getPixelAt (name.getX(), name.getY()))
                    return true;

        return false;
    };

    for (int i = 0; i < (int) punk.sections.size(); ++i)
    {
        CAPTURE (i);
        CHECK (showsName (i) == (punk.sections[(size_t) i].bars > 2));
    }
}

TEST_CASE ("The Genre Guide plays a progression with its button, a double-click and Return, and stops it")
{
    Guide guide;
    auto& panel = *guide.panel;
    guide.chooseGenre ("house");
    auto& list = panel.getProgressionList();
    CHECK_FALSE (panel.isPlaying());
    CHECK (panel.getPlayButton().getButtonText() == juce::String ("Play"));

    const auto press = [] (juce::Button& button)
    {
        button.triggerClick();
        phazite::test::dispatchPendingMessages();
    };

    press (panel.getPlayButton());
    CHECK (panel.isPlaying());
    CHECK (guide.previewer->getFile().getFileName() == juce::String ("Phazite genre guide.mid"));
    CHECK (panel.getPlayButton().getButtonText() == juce::String ("Stop"));

    // The one selected plays on in its place, another genre's first one too.
    const auto readPlayed = [&guide]
    {
        juce::MemoryBlock bytes;
        CHECK (guide.previewer->getFile().loadFileAsData (bytes));
        return bytes;
    };

    const auto playedFirst = readPlayed();
    Guide::clickRow (list, 1);
    CHECK (panel.isPlaying());
    CHECK (readPlayed() != playedFirst);
    guide.chooseGenre ("jazz");
    CHECK (panel.isPlaying());

    press (panel.getPlayButton());
    CHECK_FALSE (panel.isPlaying());
    CHECK (panel.getPlayButton().getButtonText() == juce::String ("Play"));

    // A double-click plays it; Return plays it or stops it.
    phazite::test::Mouse (list).doubleClick (list.getRowPosition (2, true).getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (panel.isPlaying());
    CHECK (list.getSelectedRow() == 2);
    list.grabKeyboardFocus();
    guide.press (juce::KeyPress::returnKey);
    CHECK_FALSE (panel.isPlaying());
    guide.press (juce::KeyPress::returnKey);
    CHECK (panel.isPlaying());

    // Another sound played elsewhere is not the guide's to stop, and its button says Play again.
    guide.previewer->playSound (juce::AudioBuffer<float> (2, 48000), 48000.0);
    CHECK_FALSE (panel.isPlaying());
    panel.stop();
    CHECK (guide.previewer->isPlaying());
    guide.previewer->stop();
    CHECK (phazite::test::dispatchMessagesUntil ([&panel] { return panel.getPlayButton().getButtonText() == juce::String ("Play"); }));

    // What it plays goes with it.
    panel.play();
    REQUIRE (panel.isPlaying());
    guide.window = nullptr;
    guide.panel = nullptr;
    CHECK_FALSE (guide.previewer->isPlaying());
}

TEST_CASE ("The Genre Guide's keys: the arrows go through a list and from list to list, Escape stops what plays and then closes")
{
    Guide guide;
    auto& panel = *guide.panel;
    panel.takeKeys();
    REQUIRE (panel.getGenreList().hasKeyboardFocus (true));

    guide.press (juce::KeyPress::downKey);
    CHECK (&panel.getGenre() == &phazite::getBuiltInOutlines()[1]);

    guide.press (juce::KeyPress::rightKey);
    CHECK (panel.getSectionList().hasKeyboardFocus (true));
    guide.press (juce::KeyPress::downKey);
    CHECK (panel.getStrip().getSelected() == 0);

    guide.press (juce::KeyPress::rightKey);
    CHECK (panel.getProgressionList().hasKeyboardFocus (true));
    guide.press (juce::KeyPress::rightKey); // the last one
    CHECK (panel.getProgressionList().hasKeyboardFocus (true));
    guide.press (juce::KeyPress::downKey);
    CHECK (panel.getProgressionList().getSelectedRow() == 1);

    // Delete and Backspace are for what is selected in the song, which isn't here.
    CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)));
    CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::backspaceKey)));
    CHECK_FALSE (panel.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey))); // plays the song, as anywhere

    panel.play();
    REQUIRE (panel.isPlaying());
    guide.press (juce::KeyPress::escapeKey);
    CHECK_FALSE (panel.isPlaying());
    CHECK (guide.timesClosed == 0);
    guide.press (juce::KeyPress::escapeKey);
    CHECK (guide.timesClosed == 1);

    guide.press (juce::KeyPress::leftKey);
    CHECK (panel.getSectionList().hasKeyboardFocus (true));
}

TEST_CASE ("Looking things up in the Genre Guide leaves the song as it was; its two buttons say what the user chose")
{
    Guide guide;
    auto& panel = *guide.panel;
    const auto before = phazite::test::copyWholeSong (*guide.song);

    for (const auto& outline : phazite::getBuiltInOutlines())
    {
        panel.showGenre (outline);
        panel.getSectionList().selectRow (0);
        panel.play();
        phazite::test::dispatchPendingMessages();
    }

    panel.stop();
    CHECK (phazite::test::copyWholeSong (*guide.song).isEquivalentTo (before));
    CHECK (phazite::describeUndo (guide.song.get()) == juce::String ("Undo"));
    CHECK (guide.usedOutlines.isEmpty());
    CHECK (guide.usedProgressions.isEmpty());

    // The sections, whole; and the progression selected, with the first of the genre's that it is common in, for the Chord
    // Progressions window's filter. That window plays its own, so this one's stops.
    guide.chooseGenre ("house");
    panel.getUseSectionsButton().triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (guide.usedOutlines == juce::StringArray ("house"));
    panel.play();
    panel.getUseProgressionButton().triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (guide.usedProgressions == juce::StringArray (panel.getSelectedProgression()->id + ", house"));
    CHECK_FALSE (panel.isPlaying());
    CHECK (phazite::test::copyWholeSong (*guide.song).isEquivalentTo (before)); // which is for whoever made the panel to do
}

TEST_CASE ("Without a song the Genre Guide is there to read, with nothing to put its ideas in")
{
    Guide guide (false);
    auto& panel = *guide.panel;
    guide.chooseGenre ("jazz");
    CHECK (guide.says (getOutline ("jazz").description));
    CHECK_FALSE (panel.getPlayButton().isEnabled());
    CHECK_FALSE (panel.getUseSectionsButton().isEnabled());
    CHECK_FALSE (panel.getUseProgressionButton().isEnabled());
    panel.play();
    CHECK_FALSE (panel.isPlaying());

    // A song opens: its buttons are for it, a tick later.
    setSong (guide.context, guide.song.get());
    CHECK (phazite::test::dispatchMessagesUntil ([&panel] { return panel.getUseSectionsButton().isEnabled(); }));
    CHECK (panel.getPlayButton().isEnabled());
}
