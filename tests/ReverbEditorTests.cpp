// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's editor (src/ui/devices/ReverbEditor.h).
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/reverb/Reverb.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/ParameterControls.h"
#include "ui/devices/ReverbEditor.h"

#include <algorithm>
#include <vector>

using phazite::devices::Reverb;

TEST_CASE ("The reverb's map, hidden while a loud sound comes in and shown again in silence, shows no hit from meanwhile")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::ReverbEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    auto* scope = phazite::findScope (device);
    REQUIRE (scope != nullptr);
    ticker.tickNow(); // it listens

    const std::vector<float> loud (480, 0.8f);
    scope->pushInput (loud.data(), loud.data(), (int) loud.size());
    ticker.tickNow();
    CHECK (editor.getLoudestHit() == doctest::Approx (0.8f).epsilon (0.01));

    editor.setVisible (false);
    ticker.tickNow();
    scope->pushInput (loud.data(), loud.data(), (int) loud.size());
    editor.setVisible (true);
    ticker.tickNow();
    CHECK (editor.getLoudestHit() == doctest::Approx (0.0f));
}

TEST_CASE ("The reverb's editor shows a knob for each control, and its graph follows the decay")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto valueOf = [&s, id] (const char* parameter)
    { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, parameter }); };

    const auto device = phazite::makeDeviceHandle (s, id);
    CHECK (dynamic_cast<phazite::ui::ReverbEditor*> (phazite::ui::createDeviceEditor (device).get()) != nullptr);

    phazite::ui::ReverbEditor editor (device);
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    // A knob for each, but its mix, which is its header's, its mode, its tabs', and its source and its high cut's slope, which
    // are buttons.
    CHECK (phazite::test::findAll<phazite::ui::Knob> (editor).size() == Reverb::info.parameters.size() - 4);
    CHECK (dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("diffusion")) != nullptr);
    phazite::test::checkChildrenApart (editor);

    // Its modes are tabs along its top, a room's first, each with what it is for; the map's readout doesn't name the mode the
    // tab names.
    auto* modes = editor.getModeTabs();
    REQUIRE (modes != nullptr);
    REQUIRE (modes->getNumTabs() == 4);
    CHECK (modes->getTab (Reverb::room).getButtonText() == juce::String ("Room"));
    CHECK (modes->getTab (Reverb::impulse).getButtonText() == juce::String ("Impulse"));
    CHECK (modes->getTab (Reverb::room).getTooltip().startsWith ("Room: "));
    CHECK (modes->getTab (Reverb::plate).getTooltip().startsWith ("Plate: "));
    CHECK (editor.getShownMode() == Reverb::room);
    CHECK (editor.getModeText().isEmpty());
    const auto pick = [&editor] (int mode)
    {
        auto& tab = editor.getModeTabs()->getTab (mode);
        phazite::test::Mouse mouse (tab);
        mouse.click (tab.getLocalBounds().getCentre());
        editor.refresh();
    };

    // A hall picked, then a plate, each one undo step.
    pick (Reverb::hall);
    CHECK (valueOf ("mode") == (float) Reverb::hall);
    CHECK (editor.getShownMode() == Reverb::hall);
    CHECK (editor.getModeText().isEmpty());
    pick (Reverb::plate);
    CHECK (valueOf ("mode") == (float) Reverb::plate);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Mode"));
    CHECK (editor.getModeText().isEmpty());

    // A plate's decay too short for its diffusion and its size: the map says what it holds them to.
    auto* decayKnob = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("decay"));
    auto* diffusion = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("diffusion"));
    REQUIRE (decayKnob != nullptr);
    REQUIRE (diffusion != nullptr);
    diffusion->setValue (1.0, juce::sendNotificationSync);
    decayKnob->setValue (0.5, juce::sendNotificationSync);
    editor.refresh();
    CHECK (editor.getModeText().startsWith ("Diffusion "));
    CHECK (editor.getModeText().contains ("  Size "));
    const auto shortTail = editor.getShownSeconds();
    decayKnob->setValue (2.0, juce::sendNotificationSync);
    diffusion->setValue (0.5, juce::sendNotificationSync);
    editor.refresh();
    CHECK (editor.getModeText().isEmpty());
    CHECK (editor.getShownSeconds() > 2.0 * shortTail); // the map draws the plate's decay

    // Its high cut's slope is two buttons, their numbers without the unit their titles keep, 12 dB an octave at first.
    auto* slope = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("highCutSlope"));
    REQUIRE (slope != nullptr);
    REQUIRE (slope->getNumButtons() == 2);
    CHECK (slope->getButton (1).getButtonText() == juce::String ("12"));
    CHECK (slope->getButton (1).getTitle() == juce::String ("High Cut Slope: 12 dB"));
    CHECK (slope->getButton (1).getToggleState());
    slope->getButton (0).triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (valueOf ("highCutSlope") == 0.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change High Cut Slope"));

    // A longer decay, as an undo step the model names, and the map shows more time.
    const auto before = editor.getShownSeconds();
    auto* decay = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("decay"));
    REQUIRE (decay != nullptr);
    decay->setValue (8.0, juce::sendNotificationSync);
    editor.refresh();
    CHECK (valueOf ("decay") == doctest::Approx (8.0f));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Decay"));
    CHECK (editor.getShownSeconds() > 3.0 * before);

    // Dragging the gap at the tail's start to the right lengthens the pre-delay, as one undo step.
    auto& map = editor.getGraph();
    const auto gap = editor.getPredelayHandle().roundToInt();
    phazite::test::Mouse mouse (map);
    mouse.press (gap);
    mouse.dragTo (gap + juce::Point<int> (10, 0));
    mouse.dragTo (gap + juce::Point<int> (20, 0));
    mouse.release();
    CHECK (valueOf ("predelay") > 100.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pre-Delay"));

    // And its end to the left, a shorter decay.
    mouse.pause();
    const auto end = editor.getDecayHandle().roundToInt();
    mouse.press (end);
    mouse.dragTo (end - juce::Point<int> (40, 0));
    mouse.release();
    CHECK (valueOf ("decay") < 8.0f);
}

TEST_CASE ("Finding 1: a value changed costs the reverb's map its decays once, however often it paints or a pointer asks")
{
    // The map worked out the decay at each of its 40 pitches again for every point it placed: thousands of decay curves a
    // paint, each hundreds to tens of thousands of line updates. Now it works out its 43 once a change, and paints from them.
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    phazite::ui::ReverbEditor editor (phazite::makeDeviceHandle (s, id));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    const auto paintAndAsk = [&editor]
    {
        auto& map = editor.getGraph();
        juce::ignoreUnused (map.createComponentSnapshot (map.getLocalBounds()));
        juce::ignoreUnused (editor.getDecayHandle(), editor.getDampingHandle(), editor.getPredelayHandle(), editor.getShownSeconds());
    };

    editor.refresh();
    paintAndAsk();
    const auto once = editor.getDecayLineUpdates();
    CHECK (once > 0);
    CHECK (once <= 43 * 2500);

    paintAndAsk();
    paintAndAsk();
    CHECK (editor.getDecayLineUpdates() == once); // nothing changed: nothing worked out again

    auto* decay = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("decay"));
    REQUIRE (decay != nullptr);
    decay->setValue (12.0, juce::sendNotificationSync);
    editor.refresh();
    paintAndAsk();
    paintAndAsk();
    CHECK (editor.getDecayLineUpdates() > once);
    CHECK (editor.getDecayLineUpdates() - once <= 43 * 2500);
}

TEST_CASE ("The reverb's editor in its Impulse space: where to drop a sound, one dropped on it and named, its end and its gap "
           "dragged, what it doesn't use faint, and the default dock")
{
    phazite::test::TemporaryFolder temp;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    s.getHistory().clear();
    const auto valueOf = [&s, id] (const char* parameter)
    { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, parameter }); };
    const auto settle = [&song] (phazite::ui::ReverbEditor& shown)
    {
        phazite::getSession (song.context)->update();
        shown.refresh();
        juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow(); // its controls' grids
    };

    phazite::ui::ReverbEditor editor (phazite::makeDeviceHandle (s, id));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    const auto shows = [&editor] (const char* parameter)
    {
        const auto* control = editor.findControlForTests (parameter);
        return control != nullptr && control->isShowing();
    };
    const auto pick = [&editor, &settle] (int mode)
    {
        auto& tab = editor.getModeTabs()->getTab (mode);
        phazite::test::Mouse mouse (tab);
        mouse.click (tab.getLocalBounds().getCentre());
        settle (editor);
    };

    // A room: its Diffusion and Damping not faint, and no Source, nothing to choose and nothing to drop.
    CHECK_FALSE (editor.isFaint (Reverb::diffusion));
    CHECK_FALSE (editor.isFaint (Reverb::damping));
    CHECK_FALSE (shows ("source"));
    CHECK_FALSE (editor.getChooseButton().isShowing());
    CHECK_FALSE (editor.isWaitingForSound());

    // The Impulse space picked, with no sound yet: the map says where to drop one, and the button beside its Source's buttons
    // chooses one.
    pick (Reverb::impulse);
    CHECK (valueOf ("mode") == (float) Reverb::impulse);
    CHECK (editor.getShownMode() == Reverb::impulse);
    auto* source = dynamic_cast<phazite::ui::ChoiceButtons*> (editor.findControlForTests ("source"));
    REQUIRE (source != nullptr);
    CHECK (source->isShowing());
    REQUIRE (source->getNumButtons() == 3);
    CHECK (source->getButton (0).getButtonText() == juce::String ("Sound"));
    CHECK (source->getButton (0).getToggleState());
    CHECK (editor.getModeText().isEmpty());
    CHECK (editor.isWaitingForSound());
    CHECK (editor.getChooseButton().isShowing());
    const auto& chooseButton = editor.getChooseButton();
    CHECK (editor.getLocalArea (&chooseButton, chooseButton.getLocalBounds()).getY() >= editor.getGraph().getBottom()); // under the map
    CHECK (editor.isFaint (Reverb::diffusion));
    CHECK (editor.isFaint (Reverb::damping));
    CHECK_FALSE (editor.isFaint (Reverb::size)); // a sound is read at its Size
    phazite::test::checkChildrenApart (editor);

    // A sound dropped on it: put on the reverb as one undo step, named at the map's top; what isn't a sound, refused.
    const auto sound = phazite::test::writeSound (temp.folder.getChildFile ("Drops/Hall.wav"), 0.5);
    REQUIRE (editor.dropFile (sound));
    phazite::test::waitForAudioWork(); // copied into the project in the background, as the sampler's sound is
    settle (editor);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Put Hall on the Reverb"));
    CHECK (editor.getModeText() == juce::String ("Hall"));
    CHECK_FALSE (editor.isWaitingForSound());
    const auto text = temp.folder.getChildFile ("words.txt");
    REQUIRE (text.replaceWithText ("words"));
    CHECK_FALSE (editor.dropFile (text));

    // Dragged from Explorer, only one sound file lights the map up.
    CHECK (editor.takesFileDrag ({ sound.getFullPathName() }));
    CHECK_FALSE (editor.takesFileDrag ({ text.getFullPathName() }));
    CHECK_FALSE (editor.takesFileDrag ({ sound.getFullPathName(), sound.getFullPathName() }));

    // The sound is half a second long and the Decay 2 s: the response ends with the sound, its end drawn there and not at
    // the Decay, and the readout, the hint and the Decay knob say how long the sound is.
    CHECK (valueOf ("decay") == doctest::Approx (2.0f));
    CHECK (editor.getReadout() == juce::String ("Sound 0.5 s, played whole"));
    CHECK (editor.getDecayHint().contains ("The sound is 0.5 s long at this Size"));
    const auto mapWidth = (float) editor.getGraph().getWidth() - 2.0f;
    const auto endSeconds = (double) ((editor.getDecayHandle().x - editor.getPredelayHandle().x) / mapWidth) * editor.getShownSeconds();
    CHECK (endSeconds == doctest::Approx (0.5).epsilon (0.03));
    auto* decayKnob = dynamic_cast<juce::SettableTooltipClient*> (editor.findControlForTests ("decay"));
    REQUIRE (decayKnob != nullptr);
    CHECK (decayKnob->getTooltip().contains ("The sound is 0.5 s long at this Size"));

    // The response painted, its end dragged to the left for a shorter Decay and its gap to the right for a Pre-Delay, each
    // one undo step.
    auto& map = editor.getGraph();
    juce::ignoreUnused (map.createComponentSnapshot (map.getLocalBounds()));
    const auto decayBefore = valueOf ("decay");
    phazite::test::Mouse mouse (map);
    const auto end = editor.getDecayHandle().roundToInt();
    CHECK (end.y == editor.getPredelayHandle().roundToInt().y); // on the middle line
    mouse.press (end);
    mouse.dragTo (end - juce::Point<int> (10, 0));
    mouse.dragTo (end - juce::Point<int> (30, 0));
    mouse.release();
    CHECK (valueOf ("decay") < decayBefore);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Decay"));

    mouse.pause();
    const auto gap = editor.getPredelayHandle().roundToInt();
    mouse.press (gap);
    mouse.dragTo (gap + juce::Point<int> (10, 0));
    mouse.dragTo (gap + juce::Point<int> (20, 0));
    mouse.release();
    CHECK (valueOf ("predelay") > 10.0f);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Pre-Delay"));

    // A shape: its button names it, the map's readout doesn't again; its Size faint, and nothing to drop.
    source->getButton ((int) phazite::devices::impulse::Source::reverse).triggerClick();
    phazite::test::dispatchPendingMessages();
    settle (editor);
    CHECK (valueOf ("source") == (float) phazite::devices::impulse::Source::reverse);
    CHECK (editor.getModeText().isEmpty());
    CHECK (editor.isFaint (Reverb::size));
    CHECK_FALSE (editor.isWaitingForSound());
    juce::ignoreUnused (map.createComponentSnapshot (map.getLocalBounds()));

    // Back to a hall: no Source and no button, and its Diffusion and Size not faint.
    pick (Reverb::hall);
    CHECK_FALSE (shows ("source"));
    CHECK_FALSE (editor.isFaint (Reverb::diffusion));
    CHECK_FALSE (editor.isFaint (Reverb::size));
    CHECK_FALSE (editor.getChooseButton().isShowing());

    // It fits the default dock, each page's controls apart.
    constexpr int dockWidth = 552, dockHeight = 268; // beside the Devices view's column
    CHECK (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
    editor.setSize (dockWidth, dockHeight);

    for (int page = 0; page < std::max (1, editor.getLayout().getNumPages()); ++page)
    {
        CAPTURE (page);

        if (editor.getLayout().usesPages())
            editor.getLayout().showPage (page);

        phazite::test::checkChildrenApart (editor);
    }
}

TEST_CASE ("The reverb's editor shows each mode whole in the default dock: its map, every value its handles move, its Width at the "
           "right of the Decay and the Size, no corner, and the Impulse space's Source and button under its map, there alone")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    phazite::ui::ReverbEditor editor (phazite::makeDeviceHandle (s, id));
    constexpr int dockWidth = 552, dockHeight = 260; // the default dock's, as the frame's tests give it
    phazite::test::TestWindow window (editor, dockWidth, dockHeight);
    const auto areaOf = [&editor] (const juce::Component& c) { return editor.getLocalArea (&c, c.getLocalBounds()); };
    const auto shows = [&editor] (const char* parameter)
    {
        const auto* control = editor.findControlForTests (parameter);
        return control != nullptr && control->isShowing();
    };
    CHECK (editor.getCorner() == nullptr);
    REQUIRE (editor.getModeTabs() != nullptr);

    for (int mode = Reverb::room; mode <= Reverb::impulse; ++mode)
    {
        CAPTURE (mode);
        auto& tab = editor.getModeTabs()->getTab (mode);
        phazite::test::Mouse mouse (tab);
        mouse.click (tab.getLocalBounds().getCentre());
        editor.refresh();
        REQUIRE (editor.getShownMode() == mode);

        // Whole: no pages, no part under tabs, nothing More holds.
        CHECK_FALSE (editor.getLayout().usesPages());

        for (int column = 0; column < editor.getLayout().getNumColumns(); ++column)
            CHECK_FALSE (editor.getLayout().usesTabs (column));

        CHECK ((editor.getMoreButton() == nullptr || ! editor.getMoreButton()->isShowing()));
        CHECK (editor.getGraph().isShowing());
        CHECK (editor.getLocalBounds().contains (areaOf (editor.getGraph())));

        for (const auto* parameter : { "decay", "size", "predelay", "damping", "diffusion", "lowCut", "highCut", "highCutSlope", "width" })
        {
            CAPTURE (parameter);
            CHECK (shows (parameter));

            if (const auto* control = editor.findControlForTests (parameter))
                CHECK (editor.getLocalBounds().contains (areaOf (*control)));
        }

        // The Width at the right end of the Decay's and the Size's row, as far right as any control.
        const auto* widthKnob = editor.findControlForTests ("width");
        const auto* sizeKnob = editor.findControlForTests ("size");
        REQUIRE (widthKnob != nullptr);
        REQUIRE (sizeKnob != nullptr);
        CHECK (areaOf (*widthKnob).getX() >= areaOf (*sizeKnob).getRight());
        CHECK (areaOf (*widthKnob).getY() < areaOf (*sizeKnob).getBottom());

        for (const auto* parameter : { "decay", "size", "predelay", "damping", "diffusion", "lowCut", "highCut", "highCutSlope" })
        {
            CAPTURE (parameter);

            if (const auto* control = editor.findControlForTests (parameter))
                CHECK (areaOf (*widthKnob).getRight() >= areaOf (*control).getRight());
        }

        // The Source and the button that chooses a sound in the Impulse space alone, under the map.
        const auto impulse = mode == Reverb::impulse;
        CHECK (shows ("source") == impulse);
        CHECK (editor.getChooseButton().isShowing() == impulse);

        if (impulse)
        {
            CHECK (areaOf (editor.getChooseButton()).getY() >= areaOf (editor.getGraph()).getBottom());
            CHECK (editor.getLocalBounds().contains (areaOf (editor.getChooseButton())));
        }

        phazite::test::checkChildrenApart (editor);
    }

    // In a 1920 by 1080 window's dock, the map takes the width the controls leave it.
    const auto docked = editor.getGraph().getWidth();
    editor.setSize (1192, 398);
    CHECK (editor.getGraph().getWidth() > docked + 500);
    phazite::test::checkChildrenApart (editor);
}

TEST_CASE ("The reverb's controls follow the device where its map doesn't show: on the controls' page of a dock narrower than "
           "its narrowest, an Undo moves the Width's knob and the mode's faint controls")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::ReverbEditor editor (device);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto valueOf = [&s, id] (const char* parameter)
    { return phazite::getValueSetByHand (s, phazite::ParameterRef { id, parameter }); };

    // The Impulse space's Reverse shape with a Width of 30 %, then a room with 80 %, each change one undo step.
    device.getParameter ("mode").setValue ((float) Reverb::impulse);
    device.getParameter ("source").setValue ((float) phazite::devices::impulse::Source::reverse);
    device.getParameter ("width").setValue (0.3f);
    device.getParameter ("mode").setValue ((float) Reverb::room);
    device.getParameter ("width").setValue (0.8f);

    // Narrower than its narrowest, it shows pages: the controls' page, without the map, its parts under tabs where it is low.
    const auto narrowest = editor.getLayout().getNarrowestWidth();
    phazite::test::TestWindow window (editor, narrowest - 40, 260);
    REQUIRE (editor.getLayout().usesPages());
    auto* widthKnob = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("width"));
    REQUIRE (widthKnob != nullptr);
    auto* damping = editor.findControlForTests ("damping");
    REQUIRE (damping != nullptr);

    // Brings a control into view: its page, then its column's tab, in the layout of the mode shown.
    const auto bringIntoView = [&editor] (const juce::Component& control)
    {
        auto& layout = editor.getLayout();

        for (int page = 0; page < layout.getNumPages() && ! control.isShowing(); ++page)
        {
            layout.showPage (page);

            for (int column = 0; column < layout.getNumColumns() && ! control.isShowing(); ++column)
                for (int part = 0; layout.usesTabs (column) && part < layout.getNumParts (column) && ! control.isShowing(); ++part)
                    layout.showPart (column, part);
        }

        return control.isShowing();
    };

    REQUIRE (bringIntoView (*widthKnob));
    CHECK_FALSE (editor.getGraph().isShowing());
    phazite::getSession (song.context)->update(); // what plays, which the controls show
    ticker.tickNow();
    CHECK (valueOf ("width") == doctest::Approx (0.8f));
    CHECK (widthKnob->getValue() == doctest::Approx (0.8));
    CHECK_FALSE (editor.isFaint (Reverb::size));
    REQUIRE (bringIntoView (*damping));
    ticker.tickNow();
    CHECK_FALSE (editor.isFaint (Reverb::damping));

    // Undone twice: the Reverse shape and 30 % again, which the knob and the faint Size beside it show at the next tick on the
    // page without the map, and the faint Damping and Diffusion on theirs.
    phazite::undo (s);
    phazite::undo (s);
    phazite::getSession (song.context)->update();
    REQUIRE (valueOf ("mode") == (float) Reverb::impulse);
    CHECK (valueOf ("width") == doctest::Approx (0.3f));
    ticker.tickNow(); // the mode's tabs, which show the Impulse space's parts
    REQUIRE (bringIntoView (*widthKnob));
    ticker.tickNow();
    CHECK_FALSE (editor.getGraph().isShowing());
    CHECK (widthKnob->getValue() == doctest::Approx (0.3));
    CHECK (editor.isFaint (Reverb::size));
    REQUIRE (bringIntoView (*damping));
    ticker.tickNow();
    CHECK (editor.isFaint (Reverb::damping));
    CHECK (editor.isFaint (Reverb::diffusion));
}

TEST_CASE ("The reverb's mode and source changed by an Undo show the Impulse space's row or hide it, and what each leaves faint")
{
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto id = phazite::test::addOwnDevice (s, song.firstTrack, Reverb::typeID);
    REQUIRE (id.isValid());
    phazite::getSession (song.context)->update();
    const auto device = phazite::makeDeviceHandle (s, id);
    phazite::ui::ReverbEditor editor (device);
    phazite::test::TestWindow window (editor, 552, 260);
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto showsSource = [&editor]
    {
        const auto* control = editor.findControlForTests ("source");
        return control != nullptr && control->isShowing();
    };

    // The Impulse space, then a Reverse shape, each one undo step.
    device.getParameter ("mode").setValue ((float) Reverb::impulse);
    device.getParameter ("source").setValue ((float) phazite::devices::impulse::Source::reverse);
    phazite::getSession (song.context)->update(); // what plays, which the controls show
    ticker.tickNow();
    REQUIRE (editor.getShownMode() == Reverb::impulse);
    CHECK (showsSource());
    CHECK (editor.getChooseButton().isShowing());
    CHECK (editor.isFaint (Reverb::damping));
    CHECK (editor.isFaint (Reverb::diffusion));
    CHECK (editor.isFaint (Reverb::size));

    // The shape undone: a sound read at its Size, which is no longer faint.
    phazite::undo (s);
    phazite::getSession (song.context)->update(); // what plays, which the controls show
    ticker.tickNow();
    CHECK (editor.getShownMode() == Reverb::impulse);
    CHECK_FALSE (editor.isFaint (Reverb::size));
    CHECK (editor.isFaint (Reverb::damping));

    // The mode undone: a room, with no row under its map and nothing faint.
    phazite::undo (s);
    phazite::getSession (song.context)->update(); // what plays, which the controls show
    ticker.tickNow();
    CHECK (editor.getShownMode() == Reverb::room);
    CHECK_FALSE (showsSource());
    CHECK_FALSE (editor.getChooseButton().isShowing());
    CHECK_FALSE (editor.isFaint (Reverb::damping));
    CHECK_FALSE (editor.isFaint (Reverb::diffusion));
    CHECK_FALSE (editor.isFaint (Reverb::size));

    // Redone: the Impulse space and its row again.
    phazite::redo (s);
    phazite::getSession (song.context)->update(); // what plays, which the controls show
    ticker.tickNow();
    CHECK (editor.getShownMode() == Reverb::impulse);
    CHECK (showsSource());
    CHECK (editor.isFaint (Reverb::damping));
    phazite::test::checkChildrenApart (editor);
}
