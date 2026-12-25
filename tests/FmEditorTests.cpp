// SPDX-License-Identifier: AGPL-3.0-or-later
// The FM synth's editor (src/ui/devices/FmEditor.h), driven as the user would: a control for every parameter; its three views,
// each whole at a maximized window's size, and the Operators view's first page in the default dock; the algorithm's picture, a
// click on which shows all eight, a click on one of which plays it as one undo step and closes them, with the arrows beside
// its name and the arrow keys stepping through them; the overview, whose heads say what each operator does and whose rows a
// click selects, the selected operator's controls showing beside it, its stages named in full; a fixed operator's frequency in
// place of its ratio; an operator switched off shown faint; a strip dragged as one undo step; the Start Phase faint while the
// phases run free; the operator under the pointer lit; the filter's envelope with its switch, as the sampler's editor shows its
// own; and nothing cut at a third of the dock.
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/fm/FmSynth.h"
#include "model/base/Utf8.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/FmEditor.h"
#include "ui/devices/SynthParts.h"
#include "ui/theme/LookAndFeel.h"

namespace
{
using phazite::devices::FmSynth;
using phazite::ui::FmEditor;

// The FM synth on a project's first track, and its editor in a window.
struct Screen
{
    Screen()
    {
        synth = song.setInstrument (song.firstTrack, FmSynth::typeID);
        REQUIRE (synth.isValid());
        phazite::getSession (song.context)->update();
        getSong().getHistory().clear();
        editor = std::make_unique<FmEditor> (phazite::makeDeviceHandle (getSong(), synth));
        window = std::make_unique<phazite::test::TestWindow> (*editor, editor->getWidth(), editor->getHeight());
    }

    ~Screen()
    {
        window = nullptr;
        editor = nullptr;
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }
    float getValue (const char* id) const { return phazite::getValueSetByHand (getSong(), phazite::ParameterRef { synth, id }); }
    void setValue (const char* id, float value) { song.setParameter (synth, id, value); }
    juce::String describeUndo() const { return phazite::describeUndo (&getSong()); }

    // The editor at a size: the default dock's, beside the Devices view's column, or a maximized window's.
    void setSize (int width, int height)
    {
        REQUIRE (editor->getMinimumHeightAtWidth (width) <= height);
        window->setSize (width, height);
        editor->setSize (width, height);
    }

    void dock() { setSize (552, 260); }

    // Whether a control is in view, inside the editor.
    bool shows (const char* id) const
    {
        auto* control = editor->findControlForTests (id);
        return control != nullptr && control->isShowing()
               && editor->getLocalBounds().contains (editor->getLocalArea (control, control->getLocalBounds()));
    }

    // Whether a control is still and faint, as the grid it is in says, after the displays' tick that shows it.
    bool isStill (const char* id) const
    {
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
        auto* control = editor->findControlForTests (id);
        REQUIRE (control != nullptr);
        auto* grid = dynamic_cast<phazite::ui::ParameterControls*> (control->getParentComponent());
        REQUIRE (grid != nullptr);
        return grid->isStill (phazite::devices::DeviceParameter::atIndex (phazite::devices::findParameter (FmSynth::info, id)));
    }

    // The alpha the part around a control shows it at: its own, its grid's and its part's, multiplied.
    float getShownAlpha (const char* id) const
    {
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
        auto alpha = 1.0f;

        for (auto* component = editor->findControlForTests (id); component != nullptr && component != editor.get();
             component = component->getParentComponent())
            alpha *= component->getAlpha();

        return alpha;
    }

    phazite::test::TestSong song;
    phazite::DeviceID synth;
    std::unique_ptr<FmEditor> editor;
    std::unique_ptr<phazite::test::TestWindow> window;
};
} // namespace

TEST_CASE ("The FM synth's editor has a titled control for every parameter, an operator's own while it is selected")
{
    Screen screen;
    auto& editor = *screen.editor;
    CHECK (dynamic_cast<FmEditor*> (phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (screen.getSong(), screen.synth)).get())
           != nullptr);

    for (const auto& parameter : FmSynth::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        const auto id = juce::String (parameter.id.data(), parameter.id.size());

        // not user text: an operator's parameters' IDs start "op" and its number
        if (id.startsWith ("op") && juce::CharacterFunctions::isDigit (id[2]))
            editor.selectOperator (id.substring (2, 3).getIntValue() - 1);

        const auto* control = editor.findControlForTests (parameter.id);
        REQUIRE (control != nullptr);
        CHECK (control->getTitle() == phazite::toString (parameter.name));
    }
}

TEST_CASE ("The FM synth's editor has three views: Operators, Voice & Pitch Envelope, and Filter & LFO, each whole in a maximized "
           "window")
{
    Screen screen;
    auto& editor = *screen.editor;
    REQUIRE (editor.getNumViews() == 3);
    CHECK (editor.getViewName (0) == "Operators");
    CHECK (editor.getViewName (1) == "Voice & Pitch Envelope");
    CHECK (editor.getViewName (2) == "Filter & LFO");
    screen.setSize (1192, 398);

    const std::vector<std::vector<const char*>> inView {
        { "algorithm", "timbre", "op1On", "op1Level", "op4Ratio", "op3Fine", "op1Attack", "op1Release", "op1Wave", "op1Feedback",
          "op1Phase", "op1Fixed", "op1Detune", "op1AttackCurve", "op1ReleaseCurve", "op1Velocity", "op1KeyScale" },
        { "pitchAmount", "pitchDecay", "voiceMode", "glide", "bendRange", "keyTime", "phase", "spread", "level" },
        { "filterOn", "filterType", "cutoff", "filterVelocity", "filterEnvelopeOn", "filterAttack", "filterEnvelope", "lfoOn", "lfoRate",
          "lfoTarget" },
    };

    for (int view = 0; view < editor.getNumViews(); ++view)
    {
        CAPTURE (view);
        editor.showView (view);
        const auto& layout = editor.getViewLayout (view);
        CHECK_FALSE (layout.usesPages());

        for (int column = 0; column < layout.getNumColumns(); ++column)
            CHECK_FALSE (layout.usesTabs (column));

        for (const auto* id : inView[(size_t) view])
        {
            CAPTURE (std::string (id));
            CHECK (screen.shows (id));
        }

        CHECK (phazite::test::findCutControls (editor).isEmpty());
        phazite::test::checkChildrenApart (editor);
    }

    // The selected operator's envelope large: the width to spare is its picture's.
    editor.showView (0);
    phazite::ui::EnvelopeView* picture = nullptr;

    for (auto* view : phazite::test::findAll<phazite::ui::EnvelopeView> (editor))
        if (view->isShowing())
            picture = view;

    REQUIRE (picture != nullptr);
    MESSAGE ("The envelope's picture " << picture->getWidth() << " by " << picture->getHeight() << " in a maximized window");
    CHECK (picture->getWidth() >= 240);
    CHECK (picture->getHeight() >= 80);

    // Key Time with the voices, the level last.
    editor.showView (1);
    const auto& voice = editor.getViewLayout (1);
    CHECK (voice.getTitle (0, 0) == "Pitch Envelope");
    CHECK (voice.getTitle (1, 0) == "Voice");
}

TEST_CASE ("In the default dock the FM synth's Operators show the algorithm, the overview and the selected operator's envelope "
           "on their first page, its other controls on the next")
{
    Screen screen;
    screen.dock();
    auto& editor = *screen.editor;
    editor.showView (0);
    auto& layout = editor.getLayout();
    REQUIRE (layout.usesPages());
    CHECK (layout.getNumPages() == 2);
    layout.showPage (0);

    CHECK (editor.getAlgorithmView().isShowing());

    for (const auto* id : { "timbre", "op1On", "op2On", "op3On", "op4On", "op1Level", "op2Level", "op3Level", "op4Level", "op1Ratio",
                            "op2Ratio", "op3Ratio", "op4Ratio", "op1Fine", "op4Fine", "op1Attack", "op1Decay", "op1Sustain", "op1Release" })
    {
        CAPTURE (std::string (id));
        CHECK (screen.shows (id));
    }

    for (int op = 0; op < FmSynth::numOperators; ++op)
        CHECK (editor.getOperatorHead (op).isShowing());

    phazite::ui::EnvelopeView* picture = nullptr;

    for (auto* view : phazite::test::findAll<phazite::ui::EnvelopeView> (editor))
        if (view->isShowing())
            picture = view;

    REQUIRE (picture != nullptr);
    CHECK (picture->getTitle() == "Operator 1 envelope");
    CHECK (picture->getHeight() >= 40);
    CHECK (phazite::test::findCutControls (editor).isEmpty());
    phazite::test::checkChildrenApart (editor);

    // The next: the tone, the pitch, the curves and the scaling, named for the operator.
    layout.showPage (1);
    CHECK (layout.getPageName (1).contains ("Op 1 Tone"));

    for (const auto* id : { "op1Wave", "op1Feedback", "op1Phase", "op1Fixed", "op1Detune", "op1AttackCurve", "op1DecayCurve",
                            "op1ReleaseCurve", "op1Velocity", "op1KeyScale" })
    {
        CAPTURE (std::string (id));
        CHECK (screen.shows (id));
    }

    CHECK_FALSE (editor.getAlgorithmView().isShowing());
    CHECK (phazite::test::findCutControls (editor).isEmpty());
    phazite::test::checkChildrenApart (editor);
}

TEST_CASE ("A click on an FM operator in the overview selects it: its controls show beside the overview, named for it, until "
           "another is clicked")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    editor.showView (0);
    auto& layout = editor.getLayout();
    CHECK (editor.getSelectedOperator() == 0);
    CHECK (editor.getOperatorHead (0).getToggleState());
    CHECK (screen.shows ("op1Attack"));
    CHECK (layout.getTitle (2, 0) == "Op 1 Envelope");
    CHECK (layout.getTitle (3, 0) == "Op 1 Tone");

    // Its head.
    auto& second = editor.getOperatorHead (1);
    phazite::test::Mouse (second).click (second.getLocalBounds().getCentre());
    CHECK (editor.getSelectedOperator() == 1);
    CHECK (second.getToggleState());
    CHECK_FALSE (editor.getOperatorHead (0).getToggleState());
    CHECK (layout.getTitle (2, 0) == "Op 2 Envelope");
    CHECK (layout.getTitle (3, 0) == "Op 2 Tone");

    for (const auto* id : { "op2Attack", "op2Release", "op2Wave", "op2Feedback", "op2Fixed", "op2AttackCurve", "op2KeyScale" })
    {
        CAPTURE (std::string (id));
        CHECK (screen.shows (id));
    }

    CHECK_FALSE (screen.shows ("op1Attack"));

    for (auto* view : phazite::test::findAll<phazite::ui::EnvelopeView> (editor))
        if (view->isShowing())
            CHECK (view->getTitle() != "Operator 1 envelope");

    // A strip of another row, as it is pressed to drag.
    auto& level = *editor.findControlForTests ("op4Level");
    phazite::test::Mouse (level).click (level.getLocalBounds().getCentre());
    CHECK (editor.getSelectedOperator() == 3);
    CHECK (screen.shows ("op4Detune"));
    CHECK (layout.getTitle (2, 0) == "Op 4 Envelope");

    // The selection is what the editor shows, not an undo step.
    const auto undoBefore = screen.describeUndo();
    editor.selectOperator (2);
    CHECK (screen.describeUndo() == undoBefore);
    editor.selectOperator (3);

    // What a control changes is the operator selected's.
    screen.setValue ("op4Attack", 100.0f);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    auto* attack = dynamic_cast<juce::Slider*> (editor.findControlForTests ("op4Attack"));
    REQUIRE (attack != nullptr);
    CHECK (attack->getValue() == doctest::Approx (100.0));
}

TEST_CASE ("The FM operator's panel names its envelope's stages, its curves and its fine in full")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;

    const auto nameOf = [&editor] (const char* id)
    {
        auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        // A strip that carries its name, or a control the grid names.
        if (auto* strip = dynamic_cast<phazite::ui::ValueStrip*> (control); strip != nullptr && strip->getCaption().isNotEmpty())
            return strip->getCaption();

        auto* grid = dynamic_cast<phazite::ui::ParameterControls*> (control->getParentComponent());
        REQUIRE (grid != nullptr);
        return grid->getNameOf (*control);
    };

    CHECK (nameOf ("op1Attack") == "Attack");
    CHECK (nameOf ("op1Decay") == "Decay");
    CHECK (nameOf ("op1Sustain") == "Sustain");
    CHECK (nameOf ("op1Release") == "Release");
    CHECK (nameOf ("op1AttackCurve") == "Attack Curve");
    CHECK (nameOf ("op1DecayCurve") == "Decay Curve");
    CHECK (nameOf ("op1ReleaseCurve") == "Release Curve");
    CHECK (nameOf ("op1Level") == "Level");
    CHECK (nameOf ("op1Ratio") == "Ratio");
    CHECK (nameOf ("op1Fine") == "Fine");

    editor.selectOperator (2);
    CHECK (nameOf ("op3Attack") == "Attack");
    CHECK (nameOf ("op3ReleaseCurve") == "Release Curve");
}

TEST_CASE ("A click on the FM synth's algorithm shows all eight; a click on one plays it, as one undo step, and closes them")
{
    Screen screen;
    screen.dock();
    auto& editor = *screen.editor;
    auto& view = editor.getAlgorithmView();
    CHECK (screen.getValue ("algorithm") == 4.0f); // two pairs, the piano's
    CHECK (editor.getAlgorithmGrid() == nullptr);

    // The grid is there with the click, and is clicked with no turn of the message loop in between: JUCE's call-out closes
    // itself at its timer's tick (200 ms after it opens) where the program isn't the foreground one, which a test on a
    // machine without a screen never is (the grid was gone so once under CI's linux-asan, 2026-11-29).
    phazite::test::Mouse (view).click (view.getLocalBounds().getCentre());
    auto* grid = editor.getAlgorithmGrid();
    REQUIRE (grid != nullptr);
    CHECK (grid->isShowing());

    // The first, at the top left.
    phazite::test::Mouse (*grid).click ({ 30, 30 });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("algorithm") == 0.0f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Algorithm"));
    CHECK (phazite::test::dispatchMessagesUntil ([&editor] { return editor.getAlgorithmGrid() == nullptr; }));

    phazite::undo (screen.getSong());
    CHECK (screen.getValue ("algorithm") == 4.0f);
}

TEST_CASE ("The arrows beside the FM synth's algorithm and the arrow keys step through the eight, round and round")
{
    Screen screen;
    screen.dock();
    auto& editor = *screen.editor;
    screen.setValue ("algorithm", 0.0f);

    editor.getAlgorithmStep (true).triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("algorithm") == 1.0f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Algorithm"));

    editor.getAlgorithmStep (false).triggerClick();
    phazite::test::dispatchPendingMessages();
    editor.getAlgorithmStep (false).triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("algorithm") == 7.0f); // from the first back to the last

    editor.getAlgorithmView().grabKeyboardFocus();
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::rightKey));
    CHECK (screen.getValue ("algorithm") == 0.0f);
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (screen.getValue ("algorithm") == 1.0f);
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::leftKey));
    CHECK (screen.getValue ("algorithm") == 0.0f);
}

TEST_CASE ("Each FM operator's head says what the operator does in the algorithm played")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto arrow = juce::String::fromUTF8 ("\xe2\x86\x92");

    // Two pairs: 4 into 3 and 2 into 1, 3 and 1 heard.
    CHECK (editor.getRoleText (0) == "Heard");
    CHECK (editor.getRoleText (1) == arrow + " 1");
    CHECK (editor.getRoleText (2) == "Heard");
    CHECK (editor.getRoleText (3) == arrow + " 3");
    CHECK (editor.getOperatorHead (1).getTooltip().contains ("operator 1"));

    // One into three; then four side by side, all heard.
    screen.setValue ("algorithm", 6.0f);
    editor.refresh();
    CHECK (editor.getRoleText (3) == arrow + " 3 2 1");
    CHECK (editor.getRoleText (2) == "Heard");

    screen.setValue ("algorithm", 7.0f);
    editor.refresh();

    for (int op = 0; op < FmSynth::numOperators; ++op)
        CHECK (editor.getRoleText (op) == "Heard");
}

TEST_CASE ("An FM operator's wave and Fixed switch change it as one undo step; while fixed, its frequency takes its ratio's place")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    editor.selectOperator (1);

    // Its wave: the saw, the third of its pictures.
    auto& wave = *editor.findControlForTests ("op2Wave");
    REQUIRE (wave.getNumChildComponents() == 4);
    phazite::test::Mouse (*wave.getChildComponent (2)).click (wave.getChildComponent (2)->getLocalBounds().getCentre());
    CHECK (screen.getValue ("op2Wave") == (float) FmSynth::Wave::saw);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Op 2 Wave"));
    auto* saw = dynamic_cast<juce::Button*> (wave.getChildComponent (2));
    REQUIRE (saw != nullptr);
    CHECK (saw->getTooltip().startsWith ("Saw"));

    // Fixed: in the overview, its frequency in its ratio's place, and its fine faint.
    editor.selectOperator (0);
    CHECK (screen.shows ("op1Ratio"));
    CHECK_FALSE (screen.shows ("op1Frequency"));
    CHECK_FALSE (screen.isStill ("op1Fine"));
    auto* fixed = dynamic_cast<juce::Button*> (editor.findControlForTests ("op1Fixed"));
    REQUIRE (fixed != nullptr);
    fixed->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("op1Fixed") == 1.0f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Op 1 Fixed"));
    CHECK (screen.isStill ("op1Fine"));
    CHECK (screen.shows ("op1Frequency"));
    CHECK_FALSE (screen.shows ("op1Ratio"));

    // The column still named Ratio over it, whichever shows.
    auto* frequency = editor.findControlForTests ("op1Frequency");
    auto* table = dynamic_cast<phazite::ui::ParameterControls*> (frequency->getParentComponent());
    REQUIRE (table != nullptr);
    CHECK (phazite::test::findAll<juce::Label> (*table).size() >= 3);
    auto ratioNamed = false;

    for (auto* label : phazite::test::findAll<juce::Label> (*table))
        ratioNamed = ratioNamed || (label->isShowing() && label->getText() == "Ratio");

    CHECK (ratioNamed);

    phazite::undo (screen.getSong());
    CHECK (screen.getValue ("op1Fixed") == 0.0f);
    CHECK_FALSE (screen.isStill ("op1Fine"));
}

TEST_CASE ("Dragging an FM operator's strip changes it as one undo step; switched off, its head and its panel show faint")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    auto& level = *editor.findControlForTests ("op2Level");
    const auto before = screen.getValue ("op2Level");

    phazite::test::Mouse mouse (level);
    const auto middle = level.getLocalBounds().getCentre();
    mouse.press (middle);
    mouse.dragTo (middle.translated (0, -20));
    mouse.dragTo (middle.translated (0, -40));
    mouse.release();
    CHECK (screen.getValue ("op2Level") > before);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Op 2 Level"));
    CHECK (editor.getSelectedOperator() == 1); // pressed on its row

    // Which of the wave's buttons want the keys, as Tab reaches them.
    auto& wave = *editor.findControlForTests ("op2Wave");
    const auto wantingKeys = [&wave]
    {
        std::vector<bool> wanting;

        for (auto* button : wave.getChildren())
            wanting.push_back (button->getWantsKeyboardFocus());

        return wanting;
    };
    const auto keysBefore = wantingKeys();
    REQUIRE (keysBefore.size() >= 4);
    CHECK (keysBefore[0]);

    // Switched off: its strips still and faint, its head faint, and its panel faint while it is selected.
    auto* on = dynamic_cast<juce::Button*> (editor.findControlForTests ("op2On"));
    REQUIRE (on != nullptr);
    on->triggerClick();
    phazite::test::dispatchPendingMessages();
    editor.refresh();
    CHECK (screen.getValue ("op2On") == 0.0f);
    CHECK (screen.isStill ("op2Level"));
    CHECK (screen.isStill ("op2Ratio"));
    CHECK_FALSE (screen.isStill ("op1Level"));
    CHECK (editor.getOperatorHead (1).getAlpha() < 1.0f);
    CHECK (editor.getOperatorHead (0).getAlpha() == 1.0f);
    CHECK (screen.getShownAlpha ("op2Attack") < 1.0f);
    CHECK (screen.getShownAlpha ("op2Wave") < 1.0f);

    // Its panel as its strips: every control faint and still, the titles faint, the picture and the wave's buttons covered,
    // their keys taken, the wave's buttons' tooltips and its menu kept.
    const auto& layout = editor.getViewLayout (0);
    const std::vector<std::pair<int, int>> panelParts { { 2, 0 }, { 3, 0 }, { 4, 0 }, { 4, 1 }, { 5, 0 } };

    for (const auto* id :
         { "op2Attack", "op2Release", "op2Feedback", "op2Fixed", "op2Detune", "op2DecayCurve", "op2Velocity", "op2KeyScale" })
    {
        CAPTURE (std::string (id));
        CHECK (screen.isStill (id));
    }

    for (const auto& [column, part] : panelParts)
        CHECK (layout.isPartFaint (column, part));

    const auto componentAtMiddleOf = [&editor] (juce::Component& control)
    { return editor.getComponentAt (editor.getLocalArea (&control, control.getLocalBounds()).getCentre()); };
    phazite::ui::EnvelopeView* picture = nullptr;

    for (auto* view : phazite::test::findAll<phazite::ui::EnvelopeView> (editor))
        if (view->isShowing())
            picture = view;

    REQUIRE (picture != nullptr);
    auto* overPicture = componentAtMiddleOf (*picture); // the picture has no tooltip away from a handle, nor its cover
    REQUIRE (overPicture != nullptr);
    CHECK (overPicture != picture);
    CHECK_FALSE (picture->getWantsKeyboardFocus());

    auto* overWave = componentAtMiddleOf (wave);
    REQUIRE (overWave != nullptr);
    CHECK_FALSE (wave.isParentOf (overWave));
    CHECK (overWave != &wave);
    CHECK (phazite::test::findMenuItem (phazite::ui::ParameterMenuClicks::getMenuOf (*overWave), { "Automate" }) != nullptr);

    for (const auto wanting : wantingKeys())
        CHECK_FALSE (wanting);

    // The pointer over the covered Saw: Saw's tooltip, as over the button.
    auto* saw = wave.getChildComponent (2);
    REQUIRE (saw != nullptr);
    REQUIRE (dynamic_cast<juce::TooltipClient*> (saw) != nullptr);
    const auto sawTip = dynamic_cast<juce::TooltipClient*> (saw)->getTooltip();
    CHECK (sawTip.startsWith ("Saw"));
    phazite::test::Mouse (*saw).moveTo (saw->getLocalBounds().getCentre());
    REQUIRE (dynamic_cast<juce::TooltipClient*> (overWave) != nullptr);
    CHECK (dynamic_cast<juce::TooltipClient*> (overWave)->getTooltip() == sawTip);

    // A drag on the picture moves nothing.
    const auto attackBefore = screen.getValue ("op2Attack");
    phazite::test::Mouse onPicture (*picture);
    const auto peak = picture->getPointPosition (phazite::ui::EnvelopeView::Point::attack).roundToInt();
    onPicture.press (peak);
    onPicture.dragTo (peak.translated (30, 0));
    onPicture.release();
    CHECK (screen.getValue ("op2Attack") == doctest::Approx (attackBefore));

    // Operator 1, which is on, selected: nothing faint or covered.
    editor.selectOperator (0);
    CHECK (screen.getShownAlpha ("op1Attack") == 1.0f);
    CHECK_FALSE (screen.isStill ("op1Attack"));
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();

    for (const auto& [column, part] : panelParts)
        CHECK_FALSE (layout.isPartFaint (column, part));

    for (auto* view : phazite::test::findAll<phazite::ui::EnvelopeView> (editor))
        if (view->isShowing())
            CHECK (componentAtMiddleOf (*view) == view);

    CHECK (wantingKeys() == keysBefore);

    // Operator 2 again, still off and covered; Undo turns it on, which the next tick shows, the operator selected as it was.
    editor.selectOperator (1);
    CHECK (screen.isStill ("op2Feedback"));
    CHECK (componentAtMiddleOf (*picture) != picture);
    phazite::undo (screen.getSong());
    CHECK (screen.getValue ("op2On") == 1.0f);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (editor.getSelectedOperator() == 1);
    CHECK (screen.getShownAlpha ("op2Attack") == 1.0f);
    CHECK_FALSE (screen.isStill ("op2Level"));
    CHECK_FALSE (screen.isStill ("op2Feedback"));
    CHECK_FALSE (screen.isStill ("op2Attack"));

    for (const auto& [column, part] : panelParts)
        CHECK_FALSE (layout.isPartFaint (column, part));

    CHECK (componentAtMiddleOf (*picture) == picture);
    CHECK (screen.getShownAlpha ("op2Wave") == 1.0f);
    CHECK (wantingKeys() == keysBefore);
}

TEST_CASE ("A press on an FM operator's switch switches it and a right-click on its row shows a menu, the operator selected kept; "
           "its head takes the keys from Tab, not from a click")
{
    phazite::test::ScopedDisplay display; // for the menu
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    REQUIRE (editor.getSelectedOperator() == 0);

    // Operator 3's switch: off, the panel still operator 1's.
    auto* on = dynamic_cast<juce::Button*> (editor.findControlForTests ("op3On"));
    REQUIRE (on != nullptr);
    phazite::test::Mouse (*on).click (on->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("op3On") == 0.0f);
    CHECK (editor.getSelectedOperator() == 0);
    CHECK (editor.getViewLayout (0).getTitle (2, 0) == "Op 1 Envelope");

    // A right-click on operator 4's level.
    auto& level = *editor.findControlForTests ("op4Level");
    phazite::test::Mouse mouse (level);
    mouse.pause();
    mouse.click (level.getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    CHECK (editor.getSelectedOperator() == 0);

    // A click on a head selects it and leaves the keys where they were; it wants the keys, outlined while it has them.
    auto& head = editor.getOperatorHead (1);
    CHECK (head.getWantsKeyboardFocus());
    CHECK_FALSE (head.getMouseClickGrabsKeyboardFocus());
    phazite::test::Mouse (head).click (head.getLocalBounds().getCentre());
    CHECK (editor.getSelectedOperator() == 1);
    CHECK_FALSE (head.hasKeyboardFocus (false));
}

TEST_CASE ("The FM operator's Start Phase is in its tone, in degrees, dragged as one undo step, and still while the phases run free")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    editor.selectOperator (2);

    auto* phase = dynamic_cast<juce::Slider*> (editor.findControlForTests ("op3Phase"));
    REQUIRE (phase != nullptr);
    CHECK (screen.shows ("op3Phase"));
    auto* tip = dynamic_cast<juce::SettableTooltipClient*> (phase);
    REQUIRE (tip != nullptr);
    CHECK (tip->getTooltip().contains ("Reset"));

    // Its angle as it reads, and a drag up for more of a turn, one undo step.
    CHECK (screen.getValue ("op3Phase") == 0.0f);
    screen.setValue ("op3Phase", 180.0f);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (phase->getTextFromValue (phase->getValue()) == juce::String::fromUTF8 ("180\xc2\xb0"));

    phazite::test::Mouse mouse (*phase);
    const auto middle = phase->getLocalBounds().getCentre();
    mouse.press (middle);
    mouse.dragTo (middle.translated (0, -20));
    mouse.dragTo (middle.translated (0, -40));
    mouse.release();
    CHECK (screen.getValue ("op3Phase") > 180.0f);
    CHECK (screen.getValue ("op3Phase") <= 360.0f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Op 3 Start Phase"));

    // While the phases run free it means nothing; the feedback beside it as it was.
    CHECK_FALSE (screen.isStill ("op3Phase"));
    screen.setValue ("phase", (float) FmSynth::Phase::free);
    CHECK (screen.isStill ("op3Phase"));
    CHECK_FALSE (screen.isStill ("op3Feedback"));
    screen.setValue ("phase", (float) FmSynth::Phase::reset);
    CHECK_FALSE (screen.isStill ("op3Phase"));
}

TEST_CASE ("The FM synth's filter has its envelope beside it, switched at its title, faint while it or the filter is off, its "
           "picture showing a note's as it plays")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    editor.showView (2);

    for (const auto* id : { "filterType", "cutoff", "resonance", "keyTracking", "filterSlope", "filterVelocity", "filterAttack",
                            "filterDecay", "filterSustain", "filterRelease", "filterAttackCurve", "filterDecayCurve", "filterReleaseCurve",
                            "filterEnvelope", "filterEnvelopeOn" })
    {
        CAPTURE (std::string (id));
        CHECK (screen.shows (id));
    }

    const auto& layout = editor.getViewLayout (2);
    CHECK (layout.getTitle (0, 0) == "Filter");
    CHECK (layout.getTitle (1, 0) == "Filter Envelope");
    CHECK (layout.getTitleSwitch (1, 0) == editor.findControlForTests ("filterEnvelopeOn"));
    auto* switchTip = dynamic_cast<juce::SettableTooltipClient*> (editor.findControlForTests ("filterEnvelopeOn"));
    REQUIRE (switchTip != nullptr);
    CHECK (switchTip->getTooltip().contains ("Whether the filter's envelope moves the cutoff"));

    phazite::ui::EnvelopeView* picture = nullptr;

    for (auto* view : phazite::test::findAll<phazite::ui::EnvelopeView> (editor))
        if (view->getTitle() == "Filter envelope")
            picture = view;

    REQUIRE (picture != nullptr);
    CHECK (picture->isShowing());

    // Faint while the filter is off, as a new FM synth's is, with nothing for it to move.
    CHECK (screen.getValue ("filterOn") == 0.0f);
    CHECK (screen.getValue ("filterEnvelopeOn") == 1.0f);
    CHECK (screen.getShownAlpha ("filterAttack") < 1.0f);
    screen.setValue ("filterOn", 1.0f);
    CHECK (screen.getShownAlpha ("filterAttack") == 1.0f);

    // Its own switch off: faint, its title too; Undo brings it back.
    auto* envelopeOn = dynamic_cast<juce::Button*> (editor.findControlForTests ("filterEnvelopeOn"));
    REQUIRE (envelopeOn != nullptr);
    envelopeOn->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.getValue ("filterEnvelopeOn") == 0.0f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Filter Envelope On"));
    CHECK (screen.getShownAlpha ("filterAttack") < 1.0f);
    CHECK (screen.getShownAlpha ("filterEnvelope") < 1.0f);
    CHECK (layout.isPartOff (1, 0));

    phazite::undo (screen.getSong());
    CHECK (screen.getValue ("filterEnvelopeOn") == 1.0f);
    CHECK (screen.getShownAlpha ("filterAttack") == 1.0f);
    CHECK_FALSE (layout.isPartOff (1, 0));

    // A note held: the picture shows how far its envelope has got.
    auto* synth = phazite::findProcessor<FmSynth> (phazite::makeDeviceHandle (screen.getSong(), screen.synth));
    REQUIRE (synth != nullptr);
    synth->prepare (48000.0, 4800);
    std::vector<float> values;

    for (const auto& parameter : FmSynth::info.parameters)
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
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    CHECK (picture->getShownLevel() > 0.1f);
}

TEST_CASE ("The FM operator under the pointer is lit in the algorithm's picture")
{
    Screen screen;
    screen.setSize (1192, 398);
    auto& editor = *screen.editor;
    CHECK (editor.getHoveredOperator() == -1);

    auto& head = editor.getOperatorHead (2);
    phazite::test::Mouse (head).moveTo (head.getLocalBounds().getCentre());
    editor.refresh();
    CHECK (editor.getHoveredOperator() == 2);

    auto& ratio = *editor.findControlForTests ("op4Ratio");
    phazite::test::Mouse (ratio).moveTo (ratio.getLocalBounds().getCentre());
    editor.refresh();
    CHECK (editor.getHoveredOperator() == 3);

    phazite::test::Mouse (ratio).moveTo ({ -400, -400 });
    editor.refresh();
    CHECK (editor.getHoveredOperator() == -1);
}

TEST_CASE ("At a third of the default dock the FM synth cuts nothing, on any page of any view")
{
    Screen screen;
    screen.setSize (552 / 3, 260);
    auto& editor = *screen.editor;

    for (int view = 0; view < editor.getNumViews(); ++view)
    {
        editor.showView (view);
        auto& layout = editor.getLayout();

        for (int page = 0; page < std::max (1, layout.getNumPages()); ++page)
        {
            CAPTURE (view);
            CAPTURE (page);
            layout.showPage (page);

            for (int column = 0; column < layout.getNumColumns(); ++column)
            {
                for (int part = 0; part < (layout.usesTabs (column) ? layout.getNumParts (column) : 1); ++part)
                {
                    if (layout.usesTabs (column))
                        layout.showPart (column, part);

                    CHECK (phazite::test::findCutControls (editor).isEmpty());
                }
            }
        }
    }
}
