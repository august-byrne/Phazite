// SPDX-License-Identifier: AGPL-3.0-or-later
// The synth's editor (src/ui/devices/SynthEditor.h), driven as the user would: its tables drawn and named, the table menu,
// a sound dropped on a table, a drag through a table; its three views (Sound, Envelopes & LFOs, Matrix & Voice), at the
// dock's size and at a maximized window's, side by side where they fit; the blocks it shares with the FM synth and the
// Sampler, in one order; an LFO's rate or note by its Sync; the modulators no slot uses said so; its filter's dot and an
// envelope as a note plays, and its pitch taking a value typed.
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/fm/FmSynth.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "devices/wavetable/FactoryWavetables.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/SynthEditor.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <span>
#include <sstream>
#include <vector>

namespace
{
using phazite::devices::Synth;
using phazite::ui::SynthEditor;

// The synth's Sound view's controls, in their order: the oscillators, the sub and the noise, the unison, the filter, and
// the level.
const std::vector<std::string> soundControls {
    "osc1Position", "osc1Pitch",    "osc1Fine",       "osc1Warp",     "osc1WarpAmount", "osc1Level",       "osc2Position",   "osc2Pitch",
    "osc2Fine",     "osc2Warp",     "osc2WarpAmount", "osc2Level",    "subLevel",       "subOctave",       "subShape",       "noiseLevel",
    "noiseColor",   "unisonVoices", "unisonDetune",   "unisonSpread", "unisonStack",    "unisonDrift",     "unisonPosition", "filterType",
    "filterSlope",  "cutoff",       "resonance",      "keyTracking",  "drive",          "filterCharacter", "level"
};

// Whether one control is before another as a grid of them is read: in a row above it, or in its row, left of it.
bool isReadBefore (const juce::Component& first, const juce::Component& second)
{
    const auto a = first.getScreenBounds(), b = second.getScreenBounds();

    if (a.getBottom() <= b.getY())
        return true;

    return a.getY() < b.getBottom() && b.getY() < a.getBottom() && a.getRight() <= b.getX();
}

// A device's parameter's ID.
template <typename Device>
std::string idOf (phazite::devices::DeviceParameter parameter)
{
    return std::string (Device::info.parameters[(size_t) parameter.getIndex()].id);
}

// The controls an editor shows somewhere, under any page or tab of the view it shows: each page and each tab shown in turn.
juce::StringArray findShownSomewhere (phazite::ui::DeviceEditorBase& editor, const std::vector<std::string>& ids)
{
    juce::StringArray found;
    auto& layout = editor.getLayout();

    const auto look = [&]
    {
        for (const auto& id : ids)
            if (auto* control = editor.findControlForTests (id);
                control != nullptr && control->isShowing()
                && editor.getLocalBounds().contains (editor.getLocalArea (control, control->getLocalBounds())))
                found.addIfNotAlreadyThere (id);
    };

    for (int page = 0; page < std::max (1, layout.getNumPages()); ++page)
    {
        if (layout.usesPages())
            layout.showPage (page);

        for (int column = 0; column < layout.getNumColumns(); ++column)
            if (layout.usesTabs (column))
                for (int part = 0; part < layout.getNumParts (column); ++part)
                {
                    layout.showPart (column, part);
                    look();
                }

        look();
    }

    return found;
}

// Where a control of the synth's shows, on the screen.
juce::Rectangle<int> screenBoundsOf (const SynthEditor& editor, const char* id)
{
    auto* control = editor.findControlForTests (id);
    REQUIRE (control != nullptr);
    return control->getScreenBounds();
}

// The synth on a project's first track, and its editor in a window.
struct Screen
{
    Screen()
    {
        auto& s = getSong();
        synth = phazite::test::setOwnInstrument (s, song.firstTrack, Synth::typeID);
        REQUIRE (synth.isValid());
        phazite::getSession (song.context)->update();
        s.getHistory().clear();

        editor = std::make_unique<SynthEditor> (phazite::makeDeviceHandle (s, synth));
        window = std::make_unique<phazite::test::TestWindow> (*editor, editor->getWidth(), editor->getHeight());
    }

    ~Screen()
    {
        window = nullptr;
        editor = nullptr;
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }
    float getValue (const char* id) const { return phazite::getValueSetByHand (getSong(), phazite::ParameterRef { synth, id }); }
    juce::String describeUndo() const { return phazite::describeUndo (&getSong()); }

    phazite::test::TemporaryFolder temp; // for sound files outside the project
    phazite::test::TestSong song;
    phazite::DeviceID synth;
    std::unique_ptr<SynthEditor> editor;
    std::unique_ptr<phazite::test::TestWindow> window;
};
} // namespace

TEST_CASE ("The synth's editor draws each oscillator's table and names it")
{
    Screen screen;
    auto& editor = *screen.editor;
    CHECK (dynamic_cast<SynthEditor*> (phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (screen.getSong(), screen.synth)).get())
           != nullptr);
    phazite::test::checkChildrenApart (editor);

    for (int osc = 0; osc < SynthEditor::numOscillators; ++osc)
    {
        CHECK (editor.getTableButton (osc).getButtonText() == juce::String ("Basic Shapes"));
        CHECK (editor.getTableButton (osc).getTitle() == "Osc " + juce::String (osc + 1) + " Wavetable Choice");
        CHECK (phazite::test::findComponentWithTitle (editor, "Osc " + juce::String (osc + 1) + " Wavetable") != nullptr);
    }

    // Every parameter has its control, titled with its whole name and named within its part: under "Envelope 2", its
    // attack is "Attack".
    for (const auto& parameter : Synth::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        const auto* control = editor.findControlForTests (parameter.id);
        REQUIRE (control != nullptr);
        CHECK (control->getTitle() == phazite::toString (parameter.name));
    }

    juce::StringArray names;

    for (auto* label : phazite::test::findAll<juce::Label> (editor))
        names.add (label->getText());

    CHECK (phazite::test::findComponentWithTitle (editor, "Envelope 2") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (editor, "Mod 8 Source") != nullptr);

    CHECK (editor.getWidth() < 1100);
    CHECK_FALSE (names.contains ("2 Attack"));
    CHECK_FALSE (names.contains ("Envelope 2 Attack"));
}

TEST_CASE ("The synth's table menu lists the factory tables and puts the one chosen on the oscillator")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto menu = editor.getTableMenu (0);

    const auto* basic = phazite::test::findMenuItem (menu, { "Basic Shapes" });
    REQUIRE (basic != nullptr);
    CHECK (basic->isTicked);
    CHECK (phazite::test::findMenuItem (menu, { "Load Wavetable File..." }) != nullptr);

    REQUIRE (phazite::test::runMenuItem (menu, { "Vowels" }));
    CHECK (editor.getTableButton (0).getButtonText() == juce::String ("Vowels"));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Vowels on Osc 1"));
    CHECK (phazite::test::findMenuItem (editor.getTableMenu (0), { "Vowels" })->isTicked);

    // Undo shows on the editor.
    phazite::undo (screen.getSong());
    editor.refresh();
    CHECK (editor.getTableButton (0).getButtonText() == juce::String ("Basic Shapes"));
}

TEST_CASE ("A sound dropped on a wavetable oscillator's drawing becomes its table")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Drops/Choir.wav"), 0.2);

    REQUIRE (editor.dropFile (1, sound));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    editor.refresh();                  // as the devices view refreshes it once the song changed
    CHECK (editor.getTableButton (1).getButtonText() == juce::String ("Choir"));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Choir on Osc 2"));

    // Its menu shows the file, ticked, above the factory tables, none of them ticked.
    const auto menu = editor.getTableMenu (1);
    const auto* choir = phazite::test::findMenuItem (menu, { "Choir" });
    REQUIRE (choir != nullptr);
    CHECK (choir->isTicked);
    CHECK_FALSE (choir->isEnabled);
    CHECK_FALSE (phazite::test::findMenuItem (menu, { "Basic Shapes" })->isTicked);

    // Not a sound: nothing changes.
    const auto text = screen.temp.folder.getChildFile ("words.txt");
    REQUIRE (text.replaceWithText ("words"));
    CHECK_FALSE (editor.dropFile (0, text));
    CHECK (editor.getTableButton (0).getButtonText() == juce::String ("Basic Shapes"));
}

TEST_CASE ("Dragging across a wavetable oscillator's drawing moves its position, as one undo step")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = editor.getTableView (0);
    const auto before = screen.getValue ("osc1Position");
    phazite::test::Mouse mouse (view);
    const auto centre = view.getLocalBounds().getCentre();

    // To the left: down the table.
    mouse.press (centre);
    mouse.dragTo (centre.translated (-view.getWidth() / 4, 0));
    mouse.release();
    CHECK (screen.getValue ("osc1Position") == doctest::Approx (before - 0.25f).epsilon (0.02));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Osc 1 Position"));

    phazite::undo (screen.getSong());
    CHECK (screen.getValue ("osc1Position") == doctest::Approx (before));
}

TEST_CASE ("The synth's editor has three views: Sound, Envelopes & LFOs, and Matrix & Voice, each block in its view")
{
    Screen screen;
    auto& editor = *screen.editor;
    REQUIRE (editor.getNumViews() == 3);
    CHECK (editor.getViewName (SynthEditor::soundView) == juce::String ("Sound"));
    CHECK (editor.getViewName (SynthEditor::envelopesView) == juce::String ("Envelopes & LFOs"));
    CHECK (editor.getViewName (SynthEditor::matrixView) == juce::String ("Matrix & Voice"));

    const auto titlesOf = [&editor] (int view)
    {
        juce::StringArray titles;
        const auto& layout = editor.getViewLayout (view);

        for (int column = 0; column < layout.getNumColumns(); ++column)
            for (int part = 0; part < layout.getNumParts (column); ++part)
                titles.add (layout.getTitle (column, part));

        return titles.joinIntoString (" | ");
    };

    // Sound in the order the sound goes: each oscillator over the sub and the noise or the unison, the filter over the level,
    // which is last and needs no title of its own.
    CHECK (titlesOf (SynthEditor::soundView) == juce::String ("Osc 1 | Sub and Noise | Osc 2 | Unison | Filter | "));
    CHECK (titlesOf (SynthEditor::envelopesView) == juce::String ("Amp | Envelope 2 | Envelope 3 | LFO 1 | LFO 2"));
    CHECK (titlesOf (SynthEditor::matrixView) == juce::String ("Matrix | Voice"));

    // The sub's octave two buttons, the unison's voices a knob that steps through its counts.
    auto* octave = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("subOctave"));
    REQUIRE (octave != nullptr);
    REQUIRE (octave->getNumButtons() == 2);
    CHECK (octave->getButton (0).getButtonText() == juce::String ("-1"));
    CHECK (octave->getButton (1).getButtonText() == juce::String ("-2"));
    CHECK (octave->getButton (1).getTitle().contains ("-2 Octaves"));
    CHECK (dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("unisonVoices")) != nullptr);
    octave->getButton (1).triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("subOctave") == doctest::Approx (1.0f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Sub Octave"));
}

TEST_CASE ("The synth's Sound view in the dock, 552 x 260: each oscillator's page, then the filter's, every control in it")
{
    Screen screen;
    auto& editor = *screen.editor;

    // Sound can't show whole there: its controls take some 1,900 pixels of rows 64 high, and the dock has 3 such rows of
    // 536. Its nearest: each oscillator's page, the oscillator beside the sub and the noise or the unison, no tabs, its table's
    // name in its drawing's top and its controls in one row under it; then the filter, with the level beside its controls. Each
    // page is named by its column's own name: Source 1 and Source 2, then Tone.
    constexpr int dockWidth = 552, dockHeight = 260;
    REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
    editor.setSize (dockWidth, dockHeight);
    editor.showView (SynthEditor::soundView);
    CHECK_FALSE (editor.areViewsSideBySide());
    auto& layout = editor.getLayout();
    REQUIRE (layout.getNumPages() == 3);
    CHECK (layout.getPageName (0) == juce::String ("Source 1"));
    CHECK (layout.getPageName (1) == juce::String ("Source 2"));
    CHECK (layout.getPageName (2) == juce::String ("Tone"));

    for (int osc = 0; osc < SynthEditor::numOscillators; ++osc)
    {
        CAPTURE (osc);
        layout.showPage (osc);
        phazite::test::checkChildrenApart (editor);
        CHECK_FALSE (layout.usesTabs (osc));
        auto& view = editor.getTableView (osc);
        CHECK (view.isShowing());
        CHECK_FALSE (editor.getTableView (1 - osc).isShowing());
        CHECK (view.getHeight() >= 100);
        auto* beside = layout.getContent (osc, 1);
        REQUIRE (beside != nullptr);
        CHECK (beside->isShowing());
        CHECK (beside->getScreenX() >= view.getScreenBounds().getRight()); // beside it, not under it
        auto& button = editor.getTableButton (osc);
        REQUIRE (button.isShowing());

        // Its table's name in its drawing's top, between the arrows, whole.
        const auto name = button.getScreenBounds(), drawing = view.getScreenBounds();
        CHECK (drawing.contains (name));
        CHECK (name.getY() < drawing.getY() + drawing.getHeight() / 4);
        CHECK (name.getX() >= editor.getTableStep (osc, false).getScreenBounds().getRight());
        CHECK (name.getRight() <= editor.getTableStep (osc, true).getScreenX());
        CHECK ((float) button.getWidth()
               > juce::GlyphArrangement::getStringWidth (juce::FontOptions (phazite::ui::TextSize::small), button.getButtonText()));

        // Its controls in one row under it, the Level under the drawing's right end.
        const auto prefix = "osc" + std::to_string (osc + 1);
        const auto position = screenBoundsOf (editor, (prefix + "Position").c_str());
        const auto level = screenBoundsOf (editor, (prefix + "Level").c_str());
        CHECK (position.getY() == level.getY());
        CHECK (position.getY() >= drawing.getBottom());
        CHECK (level.getRight()
               > drawing.getRight() - 2 * phazite::ui::ParameterControls::getCellWidth (phazite::ui::ParameterControls::Size::compact));
    }

    // The filter's page: the level beside the filter, no tabs, at the foot of the filter's controls.
    layout.showPage (2);
    CHECK_FALSE (layout.usesTabs (2));
    CHECK (layout.showsTitled (2, 0));
    const auto boundsOf = [&editor] (const char* id)
    {
        auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        return control->getScreenBounds();
    };
    const auto level = boundsOf ("level"), key = boundsOf ("keyTracking");
    CHECK (level.getX() >= boundsOf ("resonance").getRight());
    CHECK (level.getCentreY() > key.getY());
    CHECK (level.getCentreY() < key.getBottom());
    phazite::test::checkChildrenApart (editor);

    // Every control found there, in a page and under a tab, inside the editor.
    const auto found = findShownSomewhere (editor, soundControls);

    for (const auto& id : soundControls)
    {
        CAPTURE (id);
        CHECK (found.contains (id));
    }
}

TEST_CASE ("The synth's oscillator tabs stay where they are whichever part shows, its table's name in its drawing while it shows")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552, 260);
    editor.showView (SynthEditor::soundView);
    auto& layout = editor.getLayout();

    // Laid out where an oscillator doesn't fit a page even alone, the one place its parts still show under tabs: the dock
    // shows each oscillator's parts side by side.
    layout.layOut ({ 0, 0, 552, 120 });
    layout.showPage (0);
    REQUIRE (layout.usesTabs (0));

    for (int osc = 0; osc < SynthEditor::numOscillators; ++osc)
    {
        CAPTURE (osc);
        layout.showPage (osc); // each oscillator's column on a page of its own
        auto* first = layout.getPartTab (osc, 0);
        auto* second = layout.getPartTab (osc, 1);
        REQUIRE (first != nullptr);
        REQUIRE (second != nullptr);
        const auto firstBounds = first->getBounds(), secondBounds = second->getBounds();
        CHECK (editor.getTableButton (osc).isShowing());

        // Sub and Noise, or the unison: the tabs where they were, so that a second click on the same spot shows the same part;
        // the table's name gone with its oscillator.
        second->triggerClick();
        phazite::test::dispatchPendingMessages();
        CHECK (layout.getShownPart (osc) == 1);
        CHECK (first->getBounds() == firstBounds);
        CHECK (second->getBounds() == secondBounds);
        CHECK_FALSE (editor.getTableButton (osc).isShowing());

        first->triggerClick();
        phazite::test::dispatchPendingMessages();
        CHECK (layout.getShownPart (osc) == 0);
        CHECK (first->getBounds() == firstBounds);
        CHECK (editor.getTableButton (osc).isShowing());
    }
}

TEST_CASE ("At a maximized window's 1192 x 398 the synth shows Sound whole beside Envelopes & LFOs; Matrix & Voice shows with "
           "what fits beside it")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    phazite::test::checkChildrenApart (editor);
    CHECK (editor.areViewsSideBySide());
    CHECK (editor.isViewShown (SynthEditor::soundView));
    CHECK (editor.isViewShown (SynthEditor::envelopesView));
    CHECK_FALSE (editor.isViewShown (SynthEditor::matrixView));

    // Sound whole: no page, no tab; every control showing.
    const auto& sound = editor.getViewLayout (SynthEditor::soundView);
    CHECK_FALSE (sound.usesPages());

    for (int column = 0; column < sound.getNumColumns(); ++column)
        CHECK_FALSE (sound.usesTabs (column));

    for (const auto& id : soundControls)
    {
        CAPTURE (id);
        auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        CHECK (control->isShowing());
    }

    // In the order the sound goes: the oscillators left of the filter, each over its other block; the level last, at the
    // bottom right.
    const auto rightOf = [&editor] (const char* id) { return editor.findControlForTests (id)->getScreenBounds().getRight(); };
    const auto leftOf = [&editor] (const char* id) { return editor.findControlForTests (id)->getScreenX(); };
    CHECK (rightOf ("osc1Level") <= leftOf ("osc2Position"));
    CHECK (rightOf ("osc2Level") <= leftOf ("filterType"));
    CHECK (editor.findControlForTests ("subLevel")->getScreenY() > editor.findControlForTests ("osc1Level")->getScreenY());
    CHECK (editor.findControlForTests ("unisonVoices")->getScreenY() > editor.findControlForTests ("osc2Level")->getScreenY());
    const auto levelBounds = editor.findControlForTests ("level")->getScreenBounds();

    for (const auto& id : soundControls)
        if (id != "level")
        {
            CAPTURE (id);
            const auto bounds = editor.findControlForTests (id)->getScreenBounds();
            CHECK ((levelBounds.getY() >= bounds.getBottom() || levelBounds.getX() >= bounds.getRight()));
        }

    // Envelopes & LFOs beside it, a block at a time under its tabs.
    CHECK (editor.getViewLayout (SynthEditor::envelopesView).usesTabs (0));
    CHECK (editor.getEnvelope (0).isShowing());

    // A click on Matrix & Voice: it shows, with Envelopes & LFOs beside it, the amp's envelope now under its own title.
    auto* tab = editor.getViewTab (SynthEditor::matrixView);
    REQUIRE (tab != nullptr);
    tab->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.isViewShown (SynthEditor::matrixView));
    CHECK (editor.isViewShown (SynthEditor::envelopesView));
    CHECK_FALSE (editor.isViewShown (SynthEditor::soundView));
    CHECK (editor.findControlForTests ("mod1Source")->isShowing());
    CHECK (editor.findControlForTests ("voiceMode")->isShowing());
    CHECK (editor.getViewLayout (SynthEditor::envelopesView).showsTitled (0, 0));
    phazite::test::checkChildrenApart (editor);
}

TEST_CASE ("The synth's Envelopes & LFOs show the amp's beside one other where five don't fit, all five where they do")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto showsTitled = [&editor]
    {
        std::vector<bool> titled;
        const auto& layout = editor.getViewLayout (SynthEditor::envelopesView);

        for (int part = 0; part < layout.getNumParts (0); ++part)
            titled.push_back (layout.showsTitled (0, part));

        return titled;
    };

    // Narrower than the dock: one at a time under tabs.
    editor.setSize (440, 260);
    editor.showView (SynthEditor::envelopesView);
    CHECK (showsTitled() == std::vector<bool> { false, false, false, false, false });
    CHECK (editor.getLayout().usesTabs (0));
    phazite::test::checkChildrenApart (editor);

    // In the dock: the amp's under its title, the others under tabs beside it; Matrix & Voice a view of its own. (One at a time
    // until 2026-12-22, while the envelopes' times kept room for decimals they shouldn't have had: "123.456 ms".)
    editor.setSize (552, 260);
    editor.showView (SynthEditor::envelopesView);
    CHECK (showsTitled() == std::vector<bool> { true, false, false, false, false });
    CHECK (editor.getLayout().usesTabs (0));
    phazite::test::checkChildrenApart (editor);

    editor.setSize (760, 260);
    editor.showView (SynthEditor::envelopesView);
    CHECK (showsTitled() == std::vector<bool> { true, false, false, false, false });
    CHECK (editor.getEnvelope (0).isShowing());
    CHECK (editor.getEnvelope (1).isShowing());
    phazite::test::checkChildrenApart (editor);

    // As wide as a wide screen's dock: all five side by side, beside the other views.
    editor.setSize (2900, 260);
    editor.showView (SynthEditor::envelopesView);
    CHECK (showsTitled() == std::vector<bool> { true, true, true, true, true });

    for (int envelope = 0; envelope < 3; ++envelope)
        CHECK (editor.getEnvelope (envelope).isShowing());

    phazite::test::checkChildrenApart (editor);
}

TEST_CASE ("Envelope 2, Envelope 3 and the LFOs say they are not used while no slot of the matrix uses them, and not once one "
           "does, through its Undo too")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (760, 260);
    editor.showView (SynthEditor::envelopesView);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();
    const auto& layout = editor.getViewLayout (SynthEditor::envelopesView);
    const auto notes = [&layout]
    {
        juce::StringArray all;

        for (int part = 0; part < layout.getNumParts (0); ++part)
            all.add (layout.getPartNote (0, part));

        return all.joinIntoString (" | ");
    };

    // At first the first slot moves the cutoff by Envelope 2; Envelope 3 and the LFOs are not used. The amp's envelope plays
    // every note, so it never says so.
    CHECK (notes() == juce::String (" |  | not used | not used | not used"));
    auto* envelopeTab = layout.getPartTab (0, 2);
    REQUIRE (envelopeTab != nullptr);
    CHECK (envelopeTab->getTooltip().contains ("No slot of the matrix uses it"));

    // A slot from Envelope 3 with no target uses nothing; once it moves the resonance, Envelope 3 is used.
    auto* source = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mod2Source"));
    auto* target = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mod2Target"));
    REQUIRE (source != nullptr);
    REQUIRE (target != nullptr);
    source->setSelectedItemIndex ((int) Synth::ModSource::envelope3, juce::sendNotificationSync);
    ticker->tickNow();
    CHECK (notes() == juce::String (" |  | not used | not used | not used"));

    target->setSelectedItemIndex ((int) Synth::ModTarget::resonance, juce::sendNotificationSync);
    ticker->tickNow();
    CHECK (notes() == juce::String (" |  |  | not used | not used"));
    CHECK_FALSE (envelopeTab->getTooltip().contains ("No slot of the matrix uses it"));

    // Its Undo: not used again; its Redo: used.
    phazite::undo (screen.getSong());
    ticker->tickNow();
    CHECK (notes() == juce::String (" |  | not used | not used | not used"));
    phazite::redo (screen.getSong());
    ticker->tickNow();
    CHECK (notes() == juce::String (" |  |  | not used | not used"));

    // Set outside its control (as a MIDI controller or a preset sets it): LFO 2 on slot 8, at its own amount, does nothing, so
    // it is still not used; on the pitch, used. Envelope 2 taken off the first slot: not used.
    const auto set = [&screen] (const char* id, float value)
    { phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, id }, value); };
    set ("mod8Source", (float) Synth::ModSource::lfo2);
    set ("mod8Target", (float) Synth::getAmountTarget (7));
    ticker->tickNow();
    CHECK (notes() == juce::String (" |  |  | not used | not used"));
    set ("mod8Target", (float) Synth::ModTarget::pitch);
    set ("mod1Source", (float) Synth::ModSource::none);
    ticker->tickNow();
    CHECK (notes() == juce::String (" | not used |  | not used | "));
}

TEST_CASE ("Under tabs, an envelope or LFO no slot uses says \"not used\" in the tabs' row while it shows, the tabs staying put")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (440, 260); // too narrow for two of them side by side: all five under tabs
    editor.showView (SynthEditor::envelopesView);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();
    auto& layout = editor.getViewLayout (SynthEditor::envelopesView);
    REQUIRE (layout.usesTabs (0));
    const auto lastTab = [&layout] { return layout.getPartTab (0, layout.getNumParts (0) - 1)->getBounds(); };

    // Envelope 2, which the first slot uses: no word.
    layout.getPartTab (0, 1)->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (layout.getTabNoteArea (0).isEmpty());
    const auto tabs = lastTab();

    // Envelope 3, which no slot uses: the word after the tabs, in their row, whole; the tabs where they were.
    layout.getPartTab (0, 2)->triggerClick();
    phazite::test::dispatchPendingMessages();
    const auto area = layout.getTabNoteArea (0);
    REQUIRE_FALSE (area.isEmpty());
    CHECK (lastTab() == tabs);
    CHECK (area.getX() >= tabs.getRight());
    CHECK (area.getCentreY() == tabs.getCentreY());
    CHECK (area.getRight() <= editor.getWidth());
    const auto font = phazite::ui::TabLook { .textSize = phazite::ui::TextSize::small }.getFont();
    CHECK ((float) area.getWidth() >= juce::GlyphArrangement::getStringWidth (font, layout.getPartNote (0, 2)) - 1.0f);

    // Once a slot uses it, no word.
    phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, "mod2Source" },
                                      (float) Synth::ModSource::envelope3);
    phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, "mod2Target" },
                                      (float) Synth::ModTarget::resonance);
    ticker->tickNow();
    CHECK (layout.getTabNoteArea (0).isEmpty());
    CHECK (lastTab() == tabs);
}

TEST_CASE ("A synth LFO's rate and its note share a cell, its Sync choosing which shows")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::envelopesView);
    editor.getLayout().showPart (0, 3); // LFO 1
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();

    auto* rate = editor.findControlForTests ("lfo1Rate");
    auto* note = editor.findControlForTests ("lfo1Division");
    auto* sync = editor.findControlForTests ("lfo1Sync");
    REQUIRE (rate != nullptr);
    REQUIRE (note != nullptr);
    REQUIRE (sync != nullptr);
    CHECK (rate->isShowing());
    CHECK_FALSE (note->isShowing());
    CHECK (note->getBounds().getCentre() == rate->getBounds().getCentre());

    // After the shape and the rate, the sync; Fade In after Retrigger at the end.
    CHECK (isReadBefore (*editor.findControlForTests ("lfo1Shape"), *rate));
    CHECK (isReadBefore (*rate, *sync));
    CHECK (isReadBefore (*sync, *editor.findControlForTests ("lfo1Retrigger")));
    CHECK (isReadBefore (*editor.findControlForTests ("lfo1Retrigger"), *editor.findControlForTests ("lfo1FadeIn")));

    // Synced: the note in the rate's place, named Note.
    auto* syncButton = dynamic_cast<juce::Button*> (sync);
    REQUIRE (syncButton != nullptr);
    syncButton->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("lfo1Sync") == doctest::Approx (1.0f));
    ticker->tickNow();
    CHECK (note->isShowing());
    CHECK_FALSE (rate->isShowing());

    juce::StringArray names;

    for (auto* label : phazite::test::findAll<juce::Label> (editor))
        if (label->isShowing())
            names.add (label->getText());

    CHECK (names.contains ("Note"));

    // Its Undo: the rate again.
    phazite::undo (screen.getSong());
    ticker->tickNow();
    CHECK (rate->isShowing());
    CHECK_FALSE (note->isShowing());
}

TEST_CASE ("The synth, the FM synth and the Sampler show their filter, envelope and LFO blocks' controls in one order")
{
    using phazite::devices::FmSynth;
    using phazite::devices::Sampler;
    phazite::test::TestSong song;

    // Each editor wide enough for every block to show, a block shown where it is under a tab.
    const auto checkOrder = [] (phazite::ui::DeviceEditorBase& editor, const std::vector<std::vector<std::string>>& blocks)
    {
        editor.setSize (3000, 460);

        for (const auto& block : blocks)
        {
            CAPTURE (block.front());

            for (size_t n = 0; n + 1 < block.size(); ++n)
            {
                auto* first = editor.findControlForTests (block[n]);
                auto* second = editor.findControlForTests (block[n + 1]);
                REQUIRE (first != nullptr);
                REQUIRE (second != nullptr);
                CAPTURE (block[n + 1]);
                CHECK (first->getParentComponent() == second->getParentComponent());
                CHECK (isReadBefore (*first, *second));
            }
        }
    };

    const auto synth = phazite::test::setOwnInstrument (*phazite::findSong (song.context), song.firstTrack, Synth::typeID);
    auto synthEditor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*phazite::findSong (song.context), synth));
    auto* synthBase = dynamic_cast<phazite::ui::DeviceEditorBase*> (synthEditor.get());
    REQUIRE (synthBase != nullptr);
    phazite::test::TestWindow synthWindow (*synthBase, 3000, 460);
    checkOrder (*synthBase,
                { { "filterType", "filterSlope", "cutoff", "resonance", "keyTracking", "drive", "filterCharacter" },
                  { "env2Attack", "env2Decay", "env2Sustain", "env2Release", "env2AttackCurve", "env2DecayCurve", "env2ReleaseCurve" },
                  { "lfo1Shape", "lfo1Rate", "lfo1Sync", "lfo1Retrigger", "lfo1FadeIn" },
                  { "voiceMode", "glide", "glideMode", "bendRange", "velocity", "phase", "quality" } });

    const auto track = song.addTrack ("FM");
    const auto fm = song.setInstrument (track, FmSynth::typeID);
    auto fmEditor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*phazite::findSong (song.context), fm));
    auto* fmBase = dynamic_cast<phazite::ui::DeviceEditorBase*> (fmEditor.get());
    REQUIRE (fmBase != nullptr);
    phazite::test::TestWindow fmWindow (*fmBase, 3000, 460);
    checkOrder (
        *fmBase,
        { { idOf<FmSynth> (FmSynth::filterType), idOf<FmSynth> (FmSynth::filterSlope), idOf<FmSynth> (FmSynth::cutoff),
            idOf<FmSynth> (FmSynth::resonance), idOf<FmSynth> (FmSynth::keyTracking), idOf<FmSynth> (FmSynth::filterVelocity) },
          { idOf<FmSynth> (FmSynth::filterAttack), idOf<FmSynth> (FmSynth::filterDecay), idOf<FmSynth> (FmSynth::filterSustain),
            idOf<FmSynth> (FmSynth::filterRelease), idOf<FmSynth> (FmSynth::filterAttackCurve), idOf<FmSynth> (FmSynth::filterDecayCurve),
            idOf<FmSynth> (FmSynth::filterReleaseCurve), idOf<FmSynth> (FmSynth::filterEnvelope) },
          { idOf<FmSynth> (FmSynth::lfoShape), idOf<FmSynth> (FmSynth::lfoRate), idOf<FmSynth> (FmSynth::lfoDepth),
            idOf<FmSynth> (FmSynth::lfoTarget) } });

    const auto other = song.addTrack ("Sampler");
    const auto sampler = song.setInstrument (other, Sampler::typeID);
    auto samplerEditor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*phazite::findSong (song.context), sampler));
    auto* samplerBase = dynamic_cast<phazite::ui::DeviceEditorBase*> (samplerEditor.get());
    REQUIRE (samplerBase != nullptr);
    phazite::test::TestWindow samplerWindow (*samplerBase, 3000, 460);

    // The Sampler's filter in two halves, in the block's order: Main's Filter part holds the type, cutoff and resonance a
    // sound needs first, and More's Filter Shape the slope and key tracking (with the Sampler's own Velocity after them).
    checkOrder (*samplerBase,
                { { idOf<Sampler> (Sampler::filterType), idOf<Sampler> (Sampler::cutoff), idOf<Sampler> (Sampler::resonance) },
                  { idOf<Sampler> (Sampler::filterSlope), idOf<Sampler> (Sampler::keyTracking), idOf<Sampler> (Sampler::filterVelocity) },
                  { idOf<Sampler> (Sampler::attack), idOf<Sampler> (Sampler::decay), idOf<Sampler> (Sampler::sustain),
                    idOf<Sampler> (Sampler::release) },
                  { idOf<Sampler> (Sampler::filterAttack), idOf<Sampler> (Sampler::filterDecay), idOf<Sampler> (Sampler::filterSustain),
                    idOf<Sampler> (Sampler::filterRelease) },
                  { idOf<Sampler> (Sampler::lfoShape), idOf<Sampler> (Sampler::lfoRate), idOf<Sampler> (Sampler::lfoDepth),
                    idOf<Sampler> (Sampler::lfoTarget) } });
}

TEST_CASE ("The synth's slope shows faint for a filter type it doesn't shape")
{
    Screen screen;
    auto& editor = *screen.editor;
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    auto* slope = editor.findControlForTests ("filterSlope");
    REQUIRE (slope != nullptr);
    ticker->tickNow();
    CHECK (juce::exactlyEqual (slope->getAlpha(), 1.0f));

    phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, "filterType" },
                                      (float) phazite::devices::dsp::FilterMode::vowel);
    ticker->tickNow();
    CHECK (slope->getAlpha() < 1.0f);

    phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, "filterType" },
                                      (float) phazite::devices::dsp::FilterMode::notch);
    ticker->tickNow();
    CHECK (juce::exactlyEqual (slope->getAlpha(), 1.0f));
}

TEST_CASE ("The synth's unison shows its stack and drift with its other controls, named within their part")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    // Named within their part, as their neighbours are.
    juce::StringArray names;

    for (auto* label : phazite::test::findAll<juce::Label> (editor))
        if (label->isShowing())
            names.add (label->getText());

    CHECK (names.contains ("Stack"));
    CHECK (names.contains ("Drift"));
    CHECK_FALSE (names.contains ("Unison Stack"));

    // The stack is a list of its five ways, off at first, and the drift a knob in cents, at none: each changes its parameter
    // as an undo step the model names.
    auto* stack = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("unisonStack"));
    REQUIRE (stack != nullptr);
    CHECK (stack->getTitle() == juce::String ("Unison Stack"));
    CHECK (stack->getText() == juce::String ("Off"));
    REQUIRE (stack->getNumItems() == 5);
    CHECK (stack->getItemText (2) == juce::String ("Two Octaves"));
    CHECK (stack->getItemText (4) == juce::String ("Power Chord"));
    stack->setSelectedItemIndex ((int) Synth::Stack::twoOctaves, juce::sendNotificationSync);
    CHECK (screen.getValue ("unisonStack") == doctest::Approx ((float) Synth::Stack::twoOctaves));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Unison Stack"));

    auto* drift = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("unisonDrift"));
    REQUIRE (drift != nullptr);
    CHECK (drift->getTitle() == juce::String ("Unison Drift"));
    CHECK (drift->getValue() == doctest::Approx (0.0));
    CHECK (drift->getMaximum() == doctest::Approx (50.0));
    drift->setValue (12.0, juce::sendNotificationSync);
    CHECK (screen.getValue ("unisonDrift") == doctest::Approx (12.0f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Unison Drift"));

    // Undo shows on the editor.
    phazite::undo (screen.getSong());
    phazite::undo (screen.getSong());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (stack->getText() == juce::String ("Off"));
}

TEST_CASE ("The synth's Sound view in a dock a third as wide shows a page for each oscillator's part and the filter's, the "
           "page shown a whole tab")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552 / 3, 260);
    editor.showView (SynthEditor::soundView);
    auto& layout = editor.getLayout();
    const juce::StringArray names { "Osc 1", "Sub and Noise", "Osc 2", "Unison", "Filter", "Output" };
    REQUIRE (layout.getNumPages() == names.size());

    for (int page = 0; page < layout.getNumPages(); ++page)
    {
        CAPTURE (page);
        CHECK (layout.getPageName (page) == names[page]);
        layout.showPage (page);
        auto* tab = layout.getPageTab (page);
        REQUIRE (tab != nullptr);
        CHECK (tab->isShowing());
        CHECK (editor.getLocalBounds().contains (editor.getLocalArea (tab, tab->getLocalBounds())));
    }

    // Each oscillator's page shows its table and its controls.
    layout.showPage (2);
    CHECK (editor.getTableView (1).isShowing());
    CHECK_FALSE (editor.getTableView (0).isShowing());
    CHECK (findShownSomewhere (editor, soundControls).size() == (int) soundControls.size());
}

TEST_CASE (
    "The synth's editor shows each LFO's fade after its retrigger, Glide Mode after Glide, Phase after it, and Drift and the slots' amounts in the matrix")
{
    Screen screen;
    auto& editor = *screen.editor;

    // Each LFO's fade a knob in milliseconds, named within its part; Glide Mode a list of its two ways.
    for (const auto* id : { "lfo1FadeIn", "lfo2FadeIn" })
    {
        CAPTURE (id);
        auto* fade = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests (id));
        REQUIRE (fade != nullptr);
        CHECK (fade->getValue() == doctest::Approx (0.0));
        CHECK (fade->getMaximum() == doctest::Approx (10000.0));
    }

    auto* fade = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("lfo1FadeIn"));
    fade->setValue (250.0, juce::sendNotificationSync);
    CHECK (screen.getValue ("lfo1FadeIn") == doctest::Approx (250.0f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change LFO 1 Fade In"));

    auto* glideMode = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("glideMode"));
    REQUIRE (glideMode != nullptr);
    REQUIRE (glideMode->getNumButtons() == 2);
    CHECK (glideMode->getButton (0).getToggleState());
    CHECK (glideMode->getButton (0).getButtonText() == juce::String ("Always"));
    CHECK (glideMode->getButton (1).getButtonText() == juce::String ("Legato"));
    glideMode->getButton (1).triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("glideMode") == doctest::Approx ((float) Synth::GlideMode::legato));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Glide Mode"));

    // Phase two buttons, Reset and Free, at Reset, their tooltips saying what each does.
    auto* phase = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("phase"));
    REQUIRE (phase != nullptr);
    REQUIRE (phase->getNumButtons() == 2);
    CHECK (phase->getButton (0).getTitle() == juce::String ("Phase: Reset"));
    CHECK (phase->getButton (0).getToggleState());
    CHECK (phase->getButton (1).getButtonText() == juce::String ("Free"));
    CHECK (phase->getButton (1).getTooltip().contains ("run on from where they were"));
    phase->getButton (1).triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("phase") == doctest::Approx ((float) Synth::Phase::free));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Phase"));

    // The matrix's sources end with Drift, its targets with the eight slots' amounts, of which a slot's own can't be chosen.
    auto* source = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mod2Source"));
    REQUIRE (source != nullptr);
    CHECK (source->getItemText (source->getNumItems() - 1) == juce::String ("Drift"));

    for (int slot = 0; slot < Synth::numModSlots; ++slot)
    {
        CAPTURE (slot);
        auto* target = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mod" + std::to_string (slot + 1) + "Target"));
        REQUIRE (target != nullptr);
        REQUIRE (target->getNumItems() == (int) Synth::ModTarget::slot8Amount + 1);

        for (int other = 0; other < Synth::numModSlots; ++other)
        {
            const auto item = (int) Synth::getAmountTarget (other);
            CHECK (target->getItemText (item) == "Mod " + juce::String (other + 1) + " Amount");
            CHECK (target->isItemEnabled (item + 1) == (other != slot));
        }
    }

    auto* target = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mod1Target"));
    target->setSelectedItemIndex ((int) Synth::ModTarget::slot2Amount, juce::sendNotificationSync);
    CHECK (screen.getValue ("mod1Target") == doctest::Approx ((float) Synth::ModTarget::slot2Amount));
}

TEST_CASE ("The synth's editor drags its filter's dot for the cutoff and resonance, and shows a note's envelope as it plays")
{
    Screen screen;
    auto& editor = *screen.editor;

    // The dot, on the curve, dragged to the middle across and up by as far as half the resonance is from where it is set:
    // a lower cutoff, the resonance half way, one undo step.
    auto& filter = editor.getFilter();
    const auto cutoffBefore = screen.getValue ("cutoff");
    const auto up =
        juce::roundToInt ((0.5f - screen.getValue ("resonance")) * filter.getLocalBounds().toFloat().reduced (2.0f).getHeight());
    const auto dot = filter.getDotPosition().roundToInt();
    phazite::test::Mouse mouse (filter);
    mouse.press (dot);
    mouse.dragTo ({ filter.getWidth() / 2, dot.y - up });
    mouse.release();
    CHECK (screen.getValue ("cutoff") < cutoffBefore);
    CHECK (screen.getValue ("resonance") == doctest::Approx (0.5f).epsilon (0.1));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Filter Cutoff"));

    // A note held: the amp's envelope shows how far it has got.
    auto* synth = phazite::findProcessor<Synth> (phazite::makeDeviceHandle (screen.getSong(), screen.synth));
    REQUIRE (synth != nullptr);
    synth->prepare (48000.0, 4800);
    std::vector<float> values;

    for (const auto& parameter : Synth::info.parameters)
        values.push_back (parameter.defaultValue);

    juce::AudioBuffer<float> buffer (2, 4800);
    buffer.clear();
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    const phazite::devices::NoteEvent note { phazite::devices::NoteEvent::Type::noteOn, 0, 60, 1.0f };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    block.events = { &note, 1 };
    synth->process (block);

    editor.showView (SynthEditor::envelopesView);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getEnvelope (0).getShownLevel() > 0.1f);
}

TEST_CASE ("The synth's pitch takes a value typed over it, exactly, and drags in whole semitones")
{
    // The owner, 2026-11-09: "this is very important for things like pitch where a tiny bit off is totally wrong". The Pitch
    // is a strip over the Fine: a number typed while it has the keys (a click gives them) opens its field.
    Screen screen;
    auto& editor = *screen.editor;
    auto& s = screen.getSong();
    auto* strip = dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests ("osc2Pitch"));
    REQUIRE (strip != nullptr);
    REQUIRE (strip->isShowing());
    const auto pitch = [&screen] { return screen.getValue ("osc2Pitch"); };

    // A click gives it the keys; "7" and Enter set it to 7 semitones exactly, one undo step.
    phazite::test::Mouse mouse (editor);
    const auto centre = editor.getLocalArea (strip, strip->getLocalBounds()).getCentre();
    mouse.click (centre);
    REQUIRE (strip->hasKeyboardFocus (false));
    screen.window->pressKey (juce::KeyPress ('7', {}, '7'));
    REQUIRE (strip->getValueField() != nullptr);
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (juce::exactlyEqual (pitch(), 7.0f));
    CHECK (s.getHistory().getUndoName() == juce::String ("Change Osc 2 Pitch"));
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (strip->getShownText() == juce::String ("+7 st"));

    // Dragged, it stays on whole semitones.
    mouse.pause();
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (0, -7));
    mouse.release();
    CHECK (pitch() > 7.0f);
    CHECK (juce::exactlyEqual (pitch(), std::round (pitch())));
}

TEST_CASE ("The synth's filter has its Character as two buttons after its Drive, and its picture says Driven")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto* buttons = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("filterCharacter"));
    REQUIRE (buttons != nullptr);
    REQUIRE (buttons->getNumButtons() == 2);
    CHECK (buttons->getButton (0).getButtonText() == juce::String ("Clean"));
    CHECK (buttons->getButton (1).getButtonText() == juce::String ("Driven"));
    CHECK (buttons->getButton (0).getToggleState());

    // After the Drive as the controls are read (right of it in its row where four go to a row, the dock's page; at the head
    // of the next where three do, as narrow as the filter's column is beside the oscillators), each button wider than its
    // word.
    const auto* drive = editor.findControlForTests ("drive");
    REQUIRE (drive != nullptr);
    REQUIRE (buttons->isShowing());
    CHECK (isReadBefore (*drive, *buttons));

    for (int i = 0; i < buttons->getNumButtons(); ++i)
    {
        auto* button = dynamic_cast<juce::TextButton*> (&buttons->getButton (i));
        REQUIRE (button != nullptr);
        const auto font = button->getLookAndFeel().getTextButtonFont (*button, button->getHeight());
        CHECK ((float) button->getWidth() > juce::GlyphArrangement::getStringWidth (font, button->getButtonText()) + 4.0f);
    }
    CHECK_FALSE (editor.getFilter().getReadout().contains ("Driven"));

    // Driven: a click, one undo step, and the picture's readout says so, its curve Driven's small-signal response.
    phazite::test::Mouse mouse (buttons->getButton (1));
    mouse.click (buttons->getButton (1).getLocalBounds().getCentre());
    CHECK (screen.getValue ("filterCharacter") == doctest::Approx (1.0f));
    CHECK (screen.describeUndo() == juce::String ("Undo Change Filter Character"));
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (buttons->getButton (1).getToggleState());
    CHECK (editor.getFilter().getReadout().startsWith ("Driven  "));

    // A type the Driven character doesn't play (a comb) plays Clean, and the readout says nothing of it.
    phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, "filterType" },
                                      (float) phazite::devices::dsp::FilterMode::combPlus);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK_FALSE (editor.getFilter().getReadout().contains ("Driven"));
}

TEST_CASE ("The synth's wavetable picture draws the frame it plays through its warp, at the amount it plays it at")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto set = [&screen] (const char* id, float value)
    { phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, id }, value); };

    // The frame drawn as the device reads its place in the cycle (the synth's own mapping, written out here as it plays
    // it): the saw of Basic Shapes, where the first oscillator plays at first.
    const auto table = phazite::makeDeviceHandle (screen.getSong(), screen.synth).getWavetable (0);
    REQUIRE (table != nullptr);
    const auto place = screen.getValue ("osc1Position") * (float) (table->getNumFrames() - 1);
    const auto first = std::min ((int) place, table->getNumFrames() - 1);
    const auto from = table->getFrameForDrawing (first), to = table->getFrameForDrawing (std::min (first + 1, table->getNumFrames() - 1));
    const auto morph = place - (float) first;
    const auto readDrawn = [] (std::span<const float> samples, float along)
    { return samples[std::min (samples.size() - 1, (size_t) (along * (float) samples.size()))]; };
    const auto read = [&] (float at) { return readDrawn (from, at) + morph * (readDrawn (to, at) - readDrawn (from, at)); };
    const auto wrap = [] (float x) { return x - std::floor (x) < 1.0f ? x - std::floor (x) : 0.0f; };

    const auto expected = [&] (Synth::Warp warp, float amount, float t)
    {
        switch (warp)
        {
            case Synth::Warp::sync:
                return read (wrap (t * std::exp2 (3.0f * amount)));
            case Synth::Warp::bendUp:
            case Synth::Warp::bendDown:
            {
                const auto bent = warp == Synth::Warp::bendUp ? 1.0f + 7.0f * amount : 1.0f / (1.0f + 7.0f * amount);
                return read (wrap (t * bent / (1.0f + (bent - 1.0f) * t)));
            }
            case Synth::Warp::pulseWidth:
            {
                const auto width = 1.0f - 0.95f * amount;
                return read (t < width ? wrap (t / width) : 0.0f);
            }
            case Synth::Warp::mirror:
                return read (t) + amount * (read (wrap (t < 0.5f ? 2.0f * t : 2.0f - 2.0f * t)) - read (t));
            case Synth::Warp::none:
            case Synth::Warp::fm:
            case Synth::Warp::ringMod:
                break;
        }

        return read (t);
    };

    const auto compare = [&] (Synth::Warp warp, float amount)
    {
        const auto wave = editor.getPlayedWave (0);
        REQUIRE (wave.size() > 100);
        auto mostOff = 0.0f;

        for (size_t i = 0; i < wave.size(); ++i)
            mostOff = std::max (mostOff, std::abs (wave[i] - expected (warp, amount, (float) i / (float) (wave.size() - 1))));

        return mostOff;
    };

    for (const auto warp : { Synth::Warp::sync, Synth::Warp::bendUp, Synth::Warp::bendDown, Synth::Warp::pulseWidth, Synth::Warp::mirror,
                             Synth::Warp::fm, Synth::Warp::ringMod })
    {
        for (const auto amount : { 0.3f, 0.8f })
        {
            CAPTURE ((int) warp);
            CAPTURE (amount);
            set ("osc1Warp", (float) warp);
            set ("osc1WarpAmount", amount);
            editor.refresh();
            CHECK (compare (warp, amount) < 1.0e-5f);

            // FM and ring modulation, which the other oscillator's sound makes, name themselves.
            const auto readout = editor.getTableReadout (0);
            CHECK (readout
                   == (warp == Synth::Warp::fm ? juce::String ("FM")
                                               : (warp == Synth::Warp::ringMod ? juce::String ("Ring Mod") : juce::String())));
        }
    }

    // While a note plays, at the amount its modulation moves it to: sync at 20 %, a Velocity slot moving it by 50 %, a note at
    // full velocity: drawn at 70 %.
    set ("osc1Warp", (float) Synth::Warp::sync);
    set ("osc1WarpAmount", 0.2f);
    set ("mod2Source", (float) Synth::ModSource::velocity);
    set ("mod2Target", (float) Synth::ModTarget::osc1Warp);
    set ("mod2Amount", 0.5f);
    auto* synth = phazite::findProcessor<Synth> (phazite::makeDeviceHandle (screen.getSong(), screen.synth));
    REQUIRE (synth != nullptr);
    synth->prepare (48000.0, 4800);
    std::vector<float> values;

    for (const auto& parameter : Synth::info.parameters)
        values.push_back (screen.getValue (parameter.id.data()));

    juce::AudioBuffer<float> buffer (2, 4800);
    buffer.clear();
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    const phazite::devices::NoteEvent note { phazite::devices::NoteEvent::Type::noteOn, 0, 60, 1.0f };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    block.events = { &note, 1 };
    synth->process (block);
    editor.refresh();
    CHECK (compare (Synth::Warp::sync, 0.7f) < 1.0e-5f);
}

TEST_CASE ("A knob the synth's matrix moves shows a dashed ring over the range its slots move it, beside Phazite's modulators' ring")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto set = [&screen] (const char* id, float value)
    { phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, id }, value); };
    auto* cutoff = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("cutoff"));
    auto* resonance = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("resonance"));
    REQUIRE (cutoff != nullptr);
    REQUIRE (resonance != nullptr);
    const auto at = [cutoff] (double hertz) { return (float) cutoff->valueToProportionOfLength (hertz); };

    // A new synth's first slot: Envelope 2 (0 to 1) on the cutoff by 25 %, two of its eight octaves: from 2.5 to 10 kHz.
    editor.refresh();
    REQUIRE (cutoff->getOwnModulation().has_value());
    CHECK (cutoff->getOwnModulation()->low == doctest::Approx (at (2500.0)).epsilon (0.001));
    CHECK (cutoff->getOwnModulation()->high == doctest::Approx (at (10000.0)).epsilon (0.001));
    CHECK_FALSE (cutoff->getOwnModulation()->isOn);    // no note: no dot
    CHECK_FALSE (cutoff->getModulation().has_value()); // none of Phazite's modulators
    CHECK_FALSE (resonance->getOwnModulation().has_value());

    // A second slot on it, LFO 1 (-1 to 1) by 12.5 %, an octave each way: the two added, from an octave under to three
    // over, up to the knob's end.
    set ("mod2Source", (float) Synth::ModSource::lfo1);
    set ("mod2Target", (float) Synth::ModTarget::cutoff);
    set ("mod2Amount", 0.125f);
    editor.refresh();
    REQUIRE (cutoff->getOwnModulation().has_value());
    CHECK (cutoff->getOwnModulation()->low == doctest::Approx (at (1250.0)).epsilon (0.001));
    CHECK (cutoff->getOwnModulation()->high == doctest::Approx (at (20000.0)).epsilon (0.001));

    // Pitch on both oscillators' Pitch knobs, by its 24 semitones for 100 %; the first slot off: the cutoff's ring goes
    // with it but for the second slot's.
    set ("mod3Source", (float) Synth::ModSource::modWheel);
    set ("mod3Target", (float) Synth::ModTarget::pitch);
    set ("mod3Amount", 0.5f);
    set ("mod1Source", (float) Synth::ModSource::none);
    editor.refresh();
    auto* pitch = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("osc2Pitch"));
    REQUIRE (pitch != nullptr);
    REQUIRE (pitch->getOwnModulation().has_value());
    CHECK (pitch->getOwnModulation()->low == doctest::Approx (pitch->valueToProportionOfLength (0.0)));
    CHECK (pitch->getOwnModulation()->high == doctest::Approx (pitch->valueToProportionOfLength (12.0)));
    CHECK (cutoff->getOwnModulation()->low == doctest::Approx (at (1250.0)).epsilon (0.001));
    CHECK (cutoff->getOwnModulation()->high == doctest::Approx (at (5000.0)).epsilon (0.001));

    // Every slot off: no ring.
    set ("mod2Source", (float) Synth::ModSource::none);
    set ("mod3Source", (float) Synth::ModSource::none);
    editor.refresh();
    CHECK_FALSE (cutoff->getOwnModulation().has_value());
    CHECK_FALSE (pitch->getOwnModulation().has_value());
}

TEST_CASE ("The synth's matrix ring adds what a slot on another's amount moves, and while a note plays is about its cutoff")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto set = [&screen] (const char* id, float value)
    { phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, id }, value); };
    auto* cutoff = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("cutoff"));
    REQUIRE (cutoff != nullptr);
    const auto at = [cutoff] (double hertz) { return (float) cutoff->valueToProportionOfLength (hertz); };

    // The first slot, Envelope 2 on the cutoff by 25 % (2.5 to 10 kHz), its amount moved by LFO 1 by 50 %: from -25 % to
    // 75 %, so the cutoff from two octaves under the knob (625 Hz) to the knob's end.
    set ("mod2Source", (float) Synth::ModSource::lfo1);
    set ("mod2Target", (float) Synth::ModTarget::slot1Amount);
    set ("mod2Amount", 0.5f);
    editor.refresh();
    REQUIRE (cutoff->getOwnModulation().has_value());
    CHECK (cutoff->getOwnModulation()->low == doctest::Approx (at (625.0)).epsilon (0.001));
    CHECK (cutoff->getOwnModulation()->high == doctest::Approx (at (20000.0)).epsilon (0.001));

    // Without the mover, key tracking at 100 % and a note an octave over C4 playing: the ring is about 5 kHz, the cutoff the
    // note's key makes of the knob's, from it to the knob's end, and the dot where the note plays the cutoff, inside it.
    set ("mod2Source", (float) Synth::ModSource::none);
    set ("keyTracking", 1.0f);
    auto* synth = phazite::findProcessor<Synth> (phazite::makeDeviceHandle (screen.getSong(), screen.synth));
    REQUIRE (synth != nullptr);
    synth->prepare (48000.0, 4800);
    std::vector<float> values;

    for (const auto& parameter : Synth::info.parameters)
        values.push_back (screen.getValue (parameter.id.data()));

    juce::AudioBuffer<float> buffer (2, 4800);
    buffer.clear();
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    const phazite::devices::NoteEvent note { phazite::devices::NoteEvent::Type::noteOn, 0, 72, 1.0f };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    block.events = { &note, 1 };
    synth->process (block);
    editor.refresh();
    REQUIRE (cutoff->getOwnModulation().has_value());
    CHECK (cutoff->getOwnModulation()->low == doctest::Approx (at (5000.0)).epsilon (0.001));
    CHECK (cutoff->getOwnModulation()->high == doctest::Approx (at (20000.0)).epsilon (0.001));
    CHECK (cutoff->getOwnModulation()->isOn);
    CHECK (cutoff->getOwnModulation()->now >= cutoff->getOwnModulation()->low);
    CHECK (cutoff->getOwnModulation()->now <= cutoff->getOwnModulation()->high);
}

TEST_CASE ("The synth's Phase says what its two ways do, before its choices")
{
    // From its description, as every parameter's help is: not from the editor.
    CHECK (Synth::info.parameters[(size_t) Synth::phase].help.starts_with ("Reset starts every oscillator"));

    Screen screen;
    auto* phase = dynamic_cast<phazite::ui::ChoiceButtons*> (screen.editor->findControlForTests ("phase"));
    REQUIRE (phase != nullptr);
    CHECK (phase->getButton (0).getTooltip()
           == "Phase: Reset starts every oscillator at the start of its wave at each note, so that a note sounds the same every "
              "time; Free lets the oscillators run on from where they were. Reset and Free, Reset at first");
}

TEST_CASE ("A wavetable oscillator's drawing refuses an SFZ instrument, from the browser or Explorer, and takes a sound")
{
    // An instrument is a Sampler's (SamplerInstrumentModel.h: isInstrumentFile()); here it would be read as no sound.
    Screen screen;
    auto& target = dynamic_cast<juce::DragAndDropTarget&> (screen.editor->getTableView (0));
    auto& files = dynamic_cast<juce::FileDragAndDropTarget&> (screen.editor->getTableView (0));
    const auto instrument = screen.temp.folder.getChildFile ("Grand/Grand.sfz");
    const auto sound = screen.temp.folder.getChildFile ("Choir.wav");
    const auto dragOf = [] (const juce::File& file, phazite::LibraryItem::Kind kind)
    {
        phazite::LibraryItem item;
        item.kind = kind;
        item.name = file.getFileNameWithoutExtension();
        item.file = file;
        return juce::DragAndDropTarget::SourceDetails { phazite::ui::toDragDescription (item), nullptr, {} };
    };

    CHECK_FALSE (target.isInterestedInDragSource (dragOf (instrument, phazite::LibraryItem::Kind::instrumentFile)));
    CHECK_FALSE (files.isInterestedInFileDrag ({ instrument.getFullPathName() }));
    CHECK (target.isInterestedInDragSource (dragOf (sound, phazite::LibraryItem::Kind::sound)));
    CHECK (files.isInterestedInFileDrag ({ sound.getFullPathName() }));
}

TEST_CASE ("At a maximized window's 1192 x 398 each oscillator's drawing has room over its controls in one row, Sub and Noise "
           "and the unison whole under them")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    phazite::test::checkChildrenApart (editor);

    for (int osc = 0; osc < SynthEditor::numOscillators; ++osc)
    {
        CAPTURE (osc);
        const auto id = [osc] (const char* field) { return "osc" + std::to_string (osc + 1) + field; };
        const auto boundsOf = [&editor, &id] (const char* field) { return screenBoundsOf (editor, id (field).c_str()); };
        const auto drawing = editor.getTableView (osc).getScreenBounds();
        CHECK (drawing.getWidth() >= 280);
        CHECK (drawing.getHeight() >= 115);

        // Under it, one row in their order: Position, Pitch over Fine, the Warp over its Amount, Level.
        const auto position = boundsOf ("Position"), pitch = boundsOf ("Pitch"), fine = boundsOf ("Fine"), warp = boundsOf ("Warp"),
                   amount = boundsOf ("WarpAmount"), level = boundsOf ("Level");
        CHECK (position.getX() < pitch.getX());
        CHECK (pitch.getX() < warp.getX());
        CHECK (warp.getX() < level.getX());
        CHECK (pitch.getBottom() <= fine.getY());
        CHECK (fine.getX() == pitch.getX());
        CHECK (warp.getBottom() <= amount.getY());
        CHECK (amount.getX() < warp.getRight()); // the Warp's list over its Amount's strip, in one cell
        CHECK (warp.getX() < amount.getRight());
        CHECK (amount.getRight() <= level.getX());
        CHECK (pitch.getRight() <= warp.getX());

        for (const auto& bounds : { position, pitch, fine, warp, amount, level })
        {
            CHECK (bounds.getY() >= drawing.getBottom());
            CHECK (bounds.getY() < position.getBottom()); // all in the knob's row
            CHECK (bounds.getRight() <= drawing.getRight());
        }

        // The strips keep their names and values: each a strip with its own name on it.
        for (const auto* field : { "Pitch", "Fine", "WarpAmount" })
            CHECK (dynamic_cast<phazite::ui::ValueStrip*> (editor.findControlForTests (id (field))) != nullptr);
    }

    // Sub and Noise under Osc 1, and the unison under Osc 2, whole, inside the editor.
    for (const auto* id : { "subLevel", "subOctave", "subShape", "noiseLevel", "noiseColor", "unisonVoices", "unisonDetune", "unisonSpread",
                            "unisonStack", "unisonDrift", "unisonPosition" })
    {
        CAPTURE (id);
        auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        CHECK (control->isShowing());
        CHECK (editor.getScreenBounds().contains (control->getScreenBounds()));
    }
}

TEST_CASE ("At a maximized window's dock the synth's level sits beside the filter's last row, and its response takes the height")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    phazite::test::checkChildrenApart (editor);
    const auto boundsOf = [&editor] (const char* id) { return screenBoundsOf (editor, id); };

    // The filter and the level don't fit side by side there: the level in front of the filter's part, level with its last row
    // (the Character), past that row's controls, in its last column, under the Cutoff and the Drive; the response as
    // tall as the oscillators' drawings beside it, over the filter's controls, with no row of the level's under them.
    const auto level = boundsOf ("level"), character = boundsOf ("filterCharacter"), resonance = boundsOf ("resonance");
    const auto response = editor.getFilter().getScreenBounds();
    CHECK (level.getX() >= character.getRight());
    CHECK (std::abs (level.getCentreX() - boundsOf ("cutoff").getCentreX()) <= 1);
    CHECK (std::abs (level.getCentreX() - boundsOf ("drive").getCentreX()) <= 1);
    CHECK (level.getBottom() > character.getY());
    CHECK (level.getY() < character.getBottom());
    CHECK (level.getRight() <= response.getRight());
    CHECK (level.getY() > resonance.getBottom());
    CHECK (response.getHeight() >= 120);
    CHECK (response.getHeight() == editor.getTableView (1).getHeight());
    CHECK (editor.getScreenBounds().contains (level));
}

TEST_CASE ("The synth's level, in front of its filter's part, stays whole with the filter off and keeps the keys over a layout")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    auto* level = editor.findControlForTests ("level");
    REQUIRE (level != nullptr);
    REQUIRE (level->isShowing());

    // The filter off: its part faint, the level, which sets the synth's output whatever the filter, not, nor any component
    // that holds it, up to the editor; and not among the filter's controls.
    {
        const phazite::UndoStep step (screen.getSong(), "Filter Off");
        phazite::setValueSetByHand (screen.getSong(), phazite::ParameterRef { screen.synth, "filterOn" }, 0.0f);
    }

    phazite::test::runTimersUntil ([&editor] { return editor.getFilter().getParentComponent()->getAlpha() < 1.0f; });
    CHECK (editor.getFilter().getParentComponent()->getAlpha() < 1.0f);

    for (auto* holder = static_cast<juce::Component*> (level); holder != nullptr && holder != &editor;
         holder = holder->getParentComponent())
    {
        CAPTURE (holder->getTitle().toStdString());
        CHECK (holder->getAlpha() == doctest::Approx (1.0f));
        CHECK (holder != editor.getFilter().getParentComponent());
    }

    phazite::test::checkChildrenApart (editor);

    // With the keys, it keeps them as the editor is laid out again.
    level->grabKeyboardFocus();
    REQUIRE (level->hasKeyboardFocus (false));
    editor.setSize (1200, 398);
    CHECK (level->hasKeyboardFocus (false));
    editor.setSize (1192, 398);
    CHECK (level->hasKeyboardFocus (false));
}

TEST_CASE ("Where an oscillator is wider than its row of controls, its strips take the width to spare first")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.showView (SynthEditor::soundView);

    // At a maximized window's dock each oscillator is about its row's width; in a larger window's (2560 by 1440) wider.
    struct Row
    {
        juce::Rectangle<int> drawing, position, pitch, amount;
    };

    const auto rowAt = [&editor] (int width, int height, int osc)
    {
        editor.setSize (width, height);
        phazite::test::checkChildrenApart (editor);
        const auto id = [osc] (const char* field) { return "osc" + std::to_string (osc + 1) + field; };
        return Row { editor.getTableView (osc).getScreenBounds(), screenBoundsOf (editor, id ("Position").c_str()),
                     screenBoundsOf (editor, id ("Pitch").c_str()), screenBoundsOf (editor, id ("WarpAmount").c_str()) };
    };

    for (int osc = 0; osc < SynthEditor::numOscillators; ++osc)
    {
        CAPTURE (osc);
        const auto narrow = rowAt (1192, 398, osc), wide = rowAt (1832, 560, osc);
        REQUIRE (wide.drawing.getWidth() > narrow.drawing.getWidth());

        // The strips wider, and the gap between the Position and the Pitch no wider, until the strips are their widest.
        CHECK (wide.pitch.getWidth() > narrow.pitch.getWidth());
        CHECK (wide.amount.getWidth() > narrow.amount.getWidth());
        CHECK ((wide.pitch.getX() - wide.position.getRight() <= narrow.pitch.getX() - narrow.position.getRight()
                || wide.pitch.getWidth() >= phazite::ui::ValueStripTint::widest));
    }
}

TEST_CASE ("In a dock a third as wide an oscillator's controls go two over two, in their order")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552 / 3, 260);
    editor.showView (SynthEditor::soundView);
    auto& layout = editor.getLayout();
    REQUIRE (layout.getNumPages() == 6); // Osc 1's page first, then Sub and Noise's
    layout.showPage (0);
    phazite::test::checkChildrenApart (editor);
    REQUIRE (editor.getTableView (0).isShowing());

    const auto boundsOf = [&editor] (const char* id) { return screenBoundsOf (editor, id); };
    const auto position = boundsOf ("osc1Position"), pitch = boundsOf ("osc1Pitch"), fine = boundsOf ("osc1Fine"),
               warp = boundsOf ("osc1Warp"), amount = boundsOf ("osc1WarpAmount"), level = boundsOf ("osc1Level");

    // Position beside Pitch over Fine; under them the Warp over its Amount beside Level.
    CHECK (position.getRight() <= pitch.getX());
    CHECK (pitch.getBottom() <= fine.getY());
    CHECK (warp.getY() >= position.getBottom());
    CHECK (warp.getBottom() <= amount.getY());
    CHECK (amount.getRight() <= level.getX());
    CHECK (level.getY() >= position.getBottom());
    CHECK (level.getY() < amount.getBottom());

    for (const auto& bounds : { position, pitch, fine, warp, amount, level })
        CHECK (editor.getScreenBounds().contains (bounds));
}

TEST_CASE ("The arrows beside a table's name step through the factory tables, wrapping at both ends, each one undo step")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto names = phazite::devices::getFactoryWavetableNames();
    const auto first = phazite::toString (names.front()), last = phazite::toString (names.back());
    REQUIRE (names.size() == 13);
    REQUIRE (editor.getTableButton (0).getButtonText() == first);
    phazite::test::UndoCheck undo (screen.song.context);
    const auto click = [&editor] (bool forward)
    {
        editor.getTableStep (0, forward).triggerClick();
        phazite::test::dispatchPendingMessages();
    };

    // From the first back: the last. From the last on: the first. Each named as the menu's choice is.
    undo.check ("the table before the first", [&] { click (false); });
    CHECK (editor.getTableButton (0).getButtonText() == last);
    CHECK (screen.describeUndo() == "Undo Put " + last + " on Osc 1");
    undo.check ("the table after the last", [&] { click (true); });
    CHECK (editor.getTableButton (0).getButtonText() == first);
    undo.check ("the table after the first", [&] { click (true); });
    CHECK (editor.getTableButton (0).getButtonText() == phazite::toString (names[1]));
    CHECK (editor.getTableButton (1).getButtonText() == first); // the other oscillator's stays

    // From a sound file: on to the first, back to the last.
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Drops/Choir.wav"), 0.2);
    REQUIRE (editor.dropFile (0, sound));
    phazite::test::waitForAudioWork();
    editor.refresh();
    REQUIRE (editor.getTableButton (0).getButtonText() == juce::String ("Choir"));
    undo.check ("the table after a file", [&] { click (true); });
    CHECK (editor.getTableButton (0).getButtonText() == first);

    phazite::undo (screen.getSong());
    editor.refresh();
    REQUIRE (editor.getTableButton (0).getButtonText() == juce::String ("Choir"));
    undo.check ("the table before a file", [&] { click (false); });
    CHECK (editor.getTableButton (0).getButtonText() == last);
    undo.walkBackAndForth();
}

TEST_CASE ("A table's name and its arrows follow the oscillator's switch in the keys' focus, and Space and Enter click them")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    const auto order = juce::KeyboardFocusTraverser().getAllComponents (&editor);
    const auto indexOf = [&order] (const juce::Component* component)
    { return (int) (std::find (order.begin(), order.end(), component) - order.begin()); };
    auto* switch1 = editor.findControlForTests ("osc1On");
    REQUIRE (switch1 != nullptr);
    const auto at = indexOf (switch1);
    REQUIRE (at < (int) order.size());
    CHECK (indexOf (&editor.getTableStep (0, false)) > at);
    CHECK (indexOf (&editor.getTableButton (0)) == indexOf (&editor.getTableStep (0, false)) + 1);
    CHECK (indexOf (&editor.getTableStep (0, true)) == indexOf (&editor.getTableButton (0)) + 1);
    CHECK (indexOf (editor.findControlForTests ("osc1Position")) > indexOf (&editor.getTableStep (0, true)));
    CHECK (indexOf (editor.findControlForTests ("osc1Position")) < (int) order.size());

    // Space on the next table's arrow, then Enter on the one before: on a table, and back.
    const auto first = phazite::toString (phazite::devices::getFactoryWavetableNames().front());
    editor.getTableStep (0, true).grabKeyboardFocus();
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::spaceKey));
    phazite::test::dispatchPendingMessages();
    CHECK (editor.getTableButton (0).getButtonText() != first);
    editor.getTableStep (0, false).grabKeyboardFocus();
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (editor.getTableButton (0).getButtonText() == first);
}

TEST_CASE ("A sound file's name shows in its oscillator's drawing, cut to its strip, with its whole name as the tooltip")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552 / 3, 260); // a third of the dock, where Osc 2's page is narrower than the name
    editor.showView (SynthEditor::soundView);
    REQUIRE (editor.getLayout().getPageName (2) == juce::String ("Osc 2"));
    editor.getLayout().showPage (2);
    const juce::String longName ("A wavetable recorded through a very long chain of pedals");
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Drops/" + longName + ".wav"), 0.2);
    REQUIRE (editor.dropFile (1, sound));
    phazite::test::waitForAudioWork();
    editor.refresh();

    auto& button = editor.getTableButton (1);
    REQUIRE (button.isShowing());
    CHECK (button.getButtonText() == longName);
    CHECK (button.getTooltip().contains (longName));
    CHECK ((float) button.getWidth() < juce::GlyphArrangement::getStringWidth (juce::FontOptions (phazite::ui::TextSize::small), longName));
    CHECK (button.getScreenX() >= editor.getTableStep (1, false).getScreenBounds().getRight());
    CHECK (button.getScreenBounds().getRight() <= editor.getTableStep (1, true).getScreenX());

    // A factory table's name: what the button does.
    editor.stepTable (1, 1);
    CHECK_FALSE (editor.getTableButton (1).getTooltip().contains (longName));
}

TEST_CASE ("A click on a table's name opens the table menu")
{
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    Screen screen;
    auto& button = screen.editor->getTableButton (0);
    phazite::test::Mouse (button).click (button.getLocalBounds().getCentre());
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
}

TEST_CASE ("A sound file named as a factory table says it is a file, and the strip's arrows stand at its ends, the name's button "
           "the whole strip between them")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (1192, 398);
    editor.showView (SynthEditor::soundView);
    auto& button = editor.getTableButton (0);
    const auto factory = button.getTooltip();
    const auto basic = button.getButtonText();
    REQUIRE (basic == juce::String ("Basic Shapes"));

    // The arrows at the ends of the strip, a pill Space::s in from the drawing's sides and top; the name's button all of the
    // strip between them, so that a press anywhere on the pill between the arrows lands on it, and the strip centred.
    const auto previous = editor.getTableStep (0, false).getBounds(), next = editor.getTableStep (0, true).getBounds();
    const auto width = editor.getTableView (0).getWidth();
    CHECK (previous.getX() == phazite::ui::Space::s);
    CHECK (previous.getY() == phazite::ui::Space::s);
    CHECK (next.getRight() == width - phazite::ui::Space::s);
    CHECK (button.getX() == previous.getRight());
    CHECK (button.getRight() == next.getX());
    CHECK (button.getY() == previous.getY());
    CHECK (button.getHeight() == previous.getHeight());
    CHECK (std::abs (button.getX() + button.getRight() - width) <= 1);
    auto& view = editor.getTableView (0);

    for (const auto x : { previous.getRight() + 1, button.getBounds().getCentreX(), next.getX() - 2 })
        CHECK (view.getComponentAt (x, button.getBounds().getCentreY()) == &button);

    // A file of the same name: the name stays, the tooltip says it is a file of the user's.
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Drops/" + basic + ".wav"), 0.2);
    REQUIRE (editor.dropFile (0, sound));
    phazite::test::waitForAudioWork();
    editor.refresh();
    CHECK (button.getButtonText() == basic);
    CHECK (button.getTooltip() != factory);
    CHECK (button.getTooltip().contains (basic));

    // And back to the factory table: its own tooltip again.
    phazite::undo (screen.getSong());
    editor.refresh();
    CHECK (button.getTooltip() == factory);
}

TEST_CASE ("An oscillator's drawing is a surface whose depth is its position: slices evenly spaced in it, each the wave played "
           "there, the frame it plays at its own depth, on the inlay of the device's graphs")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552, 260);
    editor.showView (SynthEditor::soundView);
    editor.getLayout().showPage (0);
    REQUIRE (editor.getTableView (0).isShowing());

    // Basic Shapes: four frames, a sine, a triangle, a saw and a square, as the synth reads them (Synth::place()): the two
    // frames either side of a position mixed by how far it is between them, written out here.
    const auto table = phazite::makeDeviceHandle (screen.getSong(), screen.synth).getWavetable (0);
    REQUIRE (table != nullptr);
    REQUIRE (table->getNumFrames() == 4);
    const auto readDrawn = [] (std::span<const float> samples, float along)
    { return samples[std::min (samples.size() - 1, (size_t) (along * (float) samples.size()))]; };
    const auto expectedAt = [&] (float position, float along)
    {
        const auto frame = position * 3.0f;
        const auto first = std::min ((int) frame, 3);
        const auto morph = frame - (float) first;
        const auto from = table->getFrameForDrawing (first), to = table->getFrameForDrawing (std::min (first + 1, 3));
        return readDrawn (from, along) + morph * (readDrawn (to, along) - readDrawn (from, along));
    };
    const auto checkSlice = [&] (float position)
    {
        CAPTURE (position);
        const auto values = editor.getSliceValuesAt (0, position);
        REQUIRE (values.size() > 2);

        for (size_t i = 0; i < values.size(); ++i)
            CHECK (values[i] == doctest::Approx (expectedAt (position, (float) i / (float) (values.size() - 1))).epsilon (1.0e-5));
    };

    // Halfway: frames 1 and 2 mixed alike, unlike either.
    checkSlice (0.5f);
    const auto half = editor.getSliceValuesAt (0, 0.5f), triangle = editor.getSliceValuesAt (0, 1.0f / 3.0f);
    CHECK (std::abs (half[half.size() / 8] - triangle[triangle.size() / 8]) > 0.01f);

    // More slices than frames, evenly spaced from the first frame to the last, each the wave played at its position, its box
    // a step further back and up than the one before.
    const auto count = editor.getNumSlicesDrawn (0);
    REQUIRE (count > table->getNumFrames());

    for (int slice = 0; slice < count; ++slice)
    {
        CAPTURE (slice);
        CHECK (editor.getSlicePosition (0, slice) == doctest::Approx ((float) slice / (float) (count - 1)));
        checkSlice (editor.getSlicePosition (0, slice));

        if (slice > 0)
        {
            const auto box = editor.getSliceBox (0, slice), before = editor.getSliceBox (0, slice - 1);
            CHECK (box.getX() > before.getX());
            CHECK (box.getY() < before.getY());
            CHECK (box.getWidth() == doctest::Approx (before.getWidth()));
            CHECK (box.getHeight() == doctest::Approx (before.getHeight()));
        }
    }

    // The frame it plays at Position's depth: at a quarter of the table, a quarter of the way from the front slice's box to
    // the back one's.
    phazite::test::setValueAsControl (screen.getSong(), phazite::ParameterRef { screen.synth, "osc1Position" }, 0.25f);
    auto* synth = phazite::findProcessor<Synth> (phazite::makeDeviceHandle (screen.getSong(), screen.synth));
    REQUIRE (synth != nullptr);
    synth->prepare (48000.0, 480);
    std::vector<float> values;

    for (const auto& parameter : Synth::info.parameters)
        values.push_back (screen.getValue (parameter.id.data()));

    juce::AudioBuffer<float> buffer (2, 480);
    buffer.clear();
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    synth->process (block);
    editor.refresh();
    REQUIRE (synth->getPlayedPosition (0) == doctest::Approx (0.25f));
    const auto front = editor.getSliceBox (0, 0), back = editor.getSliceBox (0, count - 1), played = editor.getPlayedBox (0);
    CHECK (played.getX() == doctest::Approx (front.getX() + 0.25f * (back.getX() - front.getX())));
    CHECK (played.getY() == doctest::Approx (front.getY() + 0.25f * (back.getY() - front.getY())));
    CHECK (played.getWidth() == doctest::Approx (front.getWidth()));

    // The dock's drawing is wider than a wave's shape leaves its slices: each is no wider than boxAspect times its height, and
    // the depth's step to the right takes the width left, up to a slice's own width, the stack wider than a slice and in the
    // middle of the drawing.
    namespace WavetableTint = phazite::ui::WavetableTint;
    const auto drawingWidth = (float) editor.getTableView (0).getWidth();
    REQUIRE (front.getWidth() < drawingWidth * (1.0f - WavetableTint::shift));
    CHECK (front.getWidth() <= front.getHeight() * WavetableTint::boxAspect + 0.01f);
    CHECK (back.getRight() - front.getX() >= front.getWidth() * (1.0f + WavetableTint::shift / (1.0f - WavetableTint::shift)) - 0.5f);
    CHECK (back.getX() - front.getX() <= front.getWidth() + 0.01f);
    CHECK ((front.getX() + back.getRight()) / 2.0f == doctest::Approx (drawingWidth / 2.0f).epsilon (0.01));

    // On the inlay the device's other graphs are drawn in (graph::paintBackground()): an empty corner, under the front
    // slice's right end, is its colour.
    auto& view = editor.getTableView (0);
    const auto picture = view.createComponentSnapshot (view.getLocalBounds());
    const auto pixel = picture.getPixelAt (view.getWidth() - phazite::ui::Space::s, view.getHeight() - phazite::ui::Space::s);
    const auto inlay = phazite::ui::getPalette (view).background;
    CHECK (std::abs ((int) pixel.getRed() - (int) inlay.getRed()) <= 2);
    CHECK (std::abs ((int) pixel.getGreen() - (int) inlay.getGreen()) <= 2);
    CHECK (std::abs ((int) pixel.getBlue() - (int) inlay.getBlue()) <= 2);

    // At a third of the dock the surface fills at least leastSurface of the drawing's width, however it is placed.
    editor.setSize (184, 272);
    editor.getLayout().showPage (0);
    REQUIRE (editor.getTableView (0).isShowing());
    const auto stackWidth = [&]
    {
        const auto first = editor.getSliceBox (0, 0), last = editor.getSliceBox (0, editor.getNumSlicesDrawn (0) - 1);
        return last.getRight() - first.getX();
    };
    CHECK (stackWidth() >= (float) editor.getTableView (0).getWidth() * WavetableTint::leastSurface);

    // Where the cap would leave less than that (a drawing far wider than it is tall), the slices keep their share of the
    // width and the step its share beside them.
    editor.getTableView (0).setSize (600, 60);
    const auto wideFront = editor.getSliceBox (0, 0), wideBack = editor.getSliceBox (0, editor.getNumSlicesDrawn (0) - 1);
    CHECK (wideFront.getWidth() > wideFront.getHeight() * WavetableTint::boxAspect);
    CHECK (stackWidth() >= 600.0f * WavetableTint::leastSurface);
    CHECK ((wideBack.getX() - wideFront.getX()) / wideFront.getWidth()
           == doctest::Approx (WavetableTint::shift / (1.0f - WavetableTint::shift)));
}

TEST_CASE ("An oscillator's drawing draws as many slices as its height takes, within its least and most, whatever its table")
{
    Screen screen;
    auto& editor = *screen.editor;

    // A table of many frames (the last factory table).
    editor.stepTable (0, -1);
    const auto table = phazite::makeDeviceHandle (screen.getSong(), screen.synth).getWavetable (0);
    REQUIRE (table != nullptr);
    REQUIRE (table->getNumFrames() >= phazite::ui::WavetableTint::mostSlices);
    std::vector<int> counts;

    for (const auto& [width, height] :
         { std::pair { 552 / 3, 260 }, std::pair { 552, 260 }, std::pair { 1192, 398 }, std::pair { 1832, 560 }, std::pair { 1192, 1200 } })
    {
        CAPTURE (width);
        CAPTURE (height);
        editor.setSize (width, height);
        editor.showView (SynthEditor::soundView);
        auto& layout = editor.getLayout();

        if (layout.usesPages())
            layout.showPage (0);

        const auto drawn = editor.getTableView (0).getHeight();
        REQUIRE (editor.getTableView (0).isShowing());
        CAPTURE (drawn);
        const auto expected = std::clamp (drawn / phazite::ui::WavetableTint::sliceSpacing, phazite::ui::WavetableTint::leastSlices,
                                          phazite::ui::WavetableTint::mostSlices);
        CHECK (editor.getNumSlicesDrawn (0) == expected);
        counts.push_back (editor.getNumSlicesDrawn (0));
    }

    // Fewer for a shorter drawing, more for a taller one, the most for the tallest.
    CHECK (counts.front() < counts[2]);
    CHECK (counts.back() == phazite::ui::WavetableTint::mostSlices);

    // A table of fewer frames than that: as many slices, between its frames too.
    editor.stepTable (0, 1);
    const auto basic = phazite::makeDeviceHandle (screen.getSong(), screen.synth).getWavetable (0);
    REQUIRE (basic != nullptr);
    REQUIRE (basic->getNumFrames() < counts.back());
    CHECK (editor.getNumSlicesDrawn (0) == counts.back());
}

TEST_CASE ("The synth's Sub and Noise: the two levels in one column, Color on Noise's line after it, Shape after Octave or under "
           "it, and the shape buttons whole inside the part at every size")
{
    // At the dock (552), beside Osc 1 on its page, Shape wraps under Octave, after the levels' column; at a maximized window's
    // dock (1192) and a larger screen's (1832), each row on one line; at a third of the dock (184), on its own page, Shape on
    // a line of its own under the sub's level, from the part's left edge, as it doesn't fit after the levels' column.
    struct Size
    {
        int width, height, page; // the page that shows the part, where there are pages
    };

    const auto leastButton = phazite::ui::Space::xl + 2 * phazite::ui::Space::xs; // a picture's width and a margin each side

    for (const auto& [width, height, page] : { Size { 552, 272, 0 }, Size { 1192, 398, -1 }, Size { 1832, 560, -1 }, Size { 184, 272, 1 } })
    {
        CAPTURE (width);
        Screen screen;
        auto& editor = *screen.editor;
        editor.setSize (width, height);
        editor.showView (SynthEditor::soundView);

        if (page >= 0)
            editor.getLayout().showPage (page);

        const auto bounds = [&editor] (const char* id)
        {
            auto* control = editor.findControlForTests (id);
            REQUIRE (control != nullptr);
            REQUIRE (control->isShowing());
            return control->getScreenBounds();
        };
        const auto sub = bounds ("subLevel"), octave = bounds ("subOctave"), shape = bounds ("subShape"), noise = bounds ("noiseLevel"),
                   colour = bounds ("noiseColor");

        // The part: the innermost of the Shape's parents that holds the sub's level too.
        auto* shapeButtons = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("subShape"));
        REQUIRE (shapeButtons != nullptr);
        const juce::Component* part = shapeButtons->getParentComponent();

        while (part != nullptr && ! part->isParentOf (editor.findControlForTests ("subLevel")))
            part = part->getParentComponent();

        REQUIRE (part != nullptr);
        const auto partBounds = part->getScreenBounds();

        CHECK (sub.getX() == noise.getX());
        CHECK (noise.getY() >= sub.getBottom());
        CHECK (colour.getY() == noise.getY());
        CHECK (colour.getX() >= noise.getRight());
        CHECK (octave.getY() == sub.getY());
        CHECK (octave.getX() >= sub.getRight());

        if (width == 552)
        {
            CHECK (shape.getY() >= octave.getBottom());
            CHECK (shape.getX() == octave.getX());
        }
        else if (width == 184)
        {
            // Its cell at the part's left edge, where the sub's level's cell starts.
            CHECK (shapeButtons->getParentComponent()->getScreenX()
                   == editor.findControlForTests ("subLevel")->getParentComponent()->getScreenX());
            CHECK (shape.getX() < sub.getRight());
            CHECK (shape.getY() >= sub.getBottom());
            CHECK (noise.getY() >= shape.getBottom());
        }
        else
        {
            CHECK (shape.getY() == octave.getY());
            CHECK (shape.getX() >= octave.getRight());
        }

        // Each shape button at least its picture and a margin each side, inside the part.
        const auto buttons = phazite::test::findAll<juce::Button> (*shapeButtons);
        REQUIRE (buttons.size() == 4);

        for (auto* button : buttons)
        {
            const auto at = button->getScreenBounds();
            CAPTURE (at.toString());
            CHECK (at.getWidth() >= leastButton);
            CHECK (partBounds.contains (at));
        }
    }
}

TEST_CASE ("In any window's dock an oscillator's drawing keeps the height that shows its wave, its column taking tabs or a page rather "
           "than squeezing it")
{
    // Known fault until 2026-12-22: the least height counted the name's strip in it, so that between the sizes of a dock the
    // drawings were 43 pixels tall, 15 of them the wave's (a window of 1536 by 864, or of 1500 by 900 with the inspector).
    Screen screen;
    auto& editor = *screen.editor;
    editor.showView (SynthEditor::soundView);
    auto shown = 0;

    for (const auto width : { 552, 640, 712, 772, 902, 976, 1036, 1072, 1192, 1456, 1832 })
        for (const auto height : { 236, 260, 272, 301, 317, 340, 384, 398, 560 })
        {
            CAPTURE (width);
            CAPTURE (height);
            editor.setSize (width, height);

            for (int osc = 0; osc < 2; ++osc)
                if (const auto& drawing = editor.getTableView (osc); drawing.isShowing())
                {
                    ++shown;
                    CHECK (drawing.getHeight() >= phazite::ui::WavetableTint::minimumHeight);
                }
        }

    CHECK (shown > 100);
}

TEST_CASE ("At a maximized window's dock the oscillators' drawings and the filter's response are as tall, on one line, and an "
           "oscillator's slices take its drawing's height under its name's strip, which works as before")
{
    const phazite::test::ScopedDisplay display; // JUCE places the table's menu on its display
    Screen screen;
    auto& editor = *screen.editor;
    editor.showView (SynthEditor::soundView);
    namespace WavetableTint = phazite::ui::WavetableTint;
    namespace Space = phazite::ui::Space;
    constexpr auto stripFoot = (float) (Space::s + WavetableTint::nameHeight);

    // At 1920 and at 2560 wide: the three side by side, the two drawings and the response alike in top and height; the
    // filter's controls under the response, where they were.
    for (const auto size : { juce::Point<int> { 1192, 398 }, juce::Point<int> { 1832, 560 } })
    {
        CAPTURE (size.toString());
        editor.setSize (size.x, size.y);
        const auto first = editor.getTableView (0).getScreenBounds(), second = editor.getTableView (1).getScreenBounds();
        const auto response = editor.getFilter().getScreenBounds();
        REQUIRE (editor.getTableView (0).isShowing());
        REQUIRE (editor.getFilter().isShowing());
        CHECK (first.getY() == second.getY());
        CHECK (first.getHeight() == second.getHeight());
        CHECK (response.getY() == first.getY());
        CHECK (response.getHeight() == first.getHeight());
        CHECK (response.getX() > second.getRight());
        CHECK (screenBoundsOf (editor, "filterType").getY() > response.getBottom());
        CHECK (phazite::test::findCutControls (editor).isEmpty());

        // The slices under the strip's foot, the back one's peak whole under it (the frame played there), the front one's box
        // at the drawing's foot: taller than the slices were with the strip taking its own room over them.
        const auto drawingHeight = (float) first.getHeight();
        const auto count = editor.getNumSlicesDrawn (0);
        const auto front = editor.getSliceBox (0, 0), back = editor.getSliceBox (0, count - 1);
        CHECK (back.getY() + 0.05f * back.getHeight() == doctest::Approx (stripFoot + (float) Space::xs));
        CHECK (back.getY() < stripFoot + (float) Space::s);
        CHECK (front.getBottom() == doctest::Approx (drawingHeight - (float) Space::xs));
        const auto before = (1.0f - 0.35f) * (drawingHeight - (float) (stripFoot + Space::s + Space::xs));
        CHECK (front.getHeight() > before * 1.15f);
    }

    // Narrower, each in its own page: the filter's response takes its own height again, down to its controls.
    editor.setSize (552, 260);
    editor.getLayout().showPage (2);
    REQUIRE (editor.getFilter().isShowing());
    CHECK_FALSE (editor.getTableView (1).isShowing());
    auto* filterControls = editor.findControlForTests ("filterType");
    REQUIRE (filterControls != nullptr);

    while (filterControls != nullptr && dynamic_cast<phazite::ui::ParameterControls*> (filterControls) == nullptr)
        filterControls = filterControls->getParentComponent();

    REQUIRE (filterControls != nullptr);
    CHECK (editor.getFilter().getScreenBounds().getBottom() + Space::xs == filterControls->getScreenY());

    // The strip still whole and working at the dock: its arrows step through the tables, and its name opens their menu; the
    // response lined up with the drawings there again.
    editor.setSize (1192, 398);
    CHECK (editor.getFilter().getScreenY() == editor.getTableView (1).getScreenY());
    CHECK (editor.getFilter().getHeight() == editor.getTableView (1).getHeight());
    auto& name = editor.getTableButton (0);
    const auto basic = name.getButtonText();
    auto& next = editor.getTableStep (0, true);
    auto& view = editor.getTableView (0);
    CHECK (view.getComponentAt (name.getBounds().getCentre()) == &name);
    CHECK (view.getComponentAt (next.getBounds().getCentre()) == &next);
    phazite::test::Mouse (next).click (next.getLocalBounds().getCentre());
    editor.refresh();
    CHECK (name.getButtonText() != basic);
    auto& previous = editor.getTableStep (0, false);
    phazite::test::Mouse (previous).click (previous.getLocalBounds().getCentre());
    editor.refresh();
    CHECK (name.getButtonText() == basic);
    phazite::test::Mouse (name).click (name.getLocalBounds().getCentre());
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
}
