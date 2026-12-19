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
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/internal/ProjectContext.h"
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
    auto* scope = device.getScope();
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
    // A knob for each, but its mix, which is its header's, and its mode, its source and its high cut's slope, which are lists.
    CHECK (phazite::test::findAll<phazite::ui::Knob> (editor).size() == Reverb::info.parameters.size() - 4);
    CHECK (dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("diffusion")) != nullptr);
    phazite::test::checkChildrenApart (editor);

    // Its mode is a list, a room at first; a plate picked is one undo step, and the map says which it shows.
    auto* mode = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mode"));
    REQUIRE (mode != nullptr);
    CHECK (mode->getTitle() == juce::String ("Mode"));
    CHECK (mode->getNumItems() == 4);
    CHECK (mode->getText() == juce::String ("Room"));
    CHECK (editor.getModeText() == juce::String ("Room"));

    // A hall picked: the map names it, and draws its tail.
    mode->setSelectedItemIndex (Reverb::hall, juce::sendNotificationSync);
    editor.refresh();
    CHECK (valueOf ("mode") == (float) Reverb::hall);
    CHECK (editor.getModeText() == juce::String ("Hall"));
    mode->setSelectedItemIndex (Reverb::plate, juce::sendNotificationSync);
    editor.refresh();
    CHECK (valueOf ("mode") == (float) Reverb::plate);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Change Mode"));
    CHECK (editor.getModeText() == juce::String ("Plate"));

    // A plate's decay too short for its diffusion and its size: the map says what it holds them to.
    auto* decayKnob = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("decay"));
    auto* diffusion = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("diffusion"));
    REQUIRE (decayKnob != nullptr);
    REQUIRE (diffusion != nullptr);
    diffusion->setValue (1.0, juce::sendNotificationSync);
    decayKnob->setValue (0.5, juce::sendNotificationSync);
    editor.refresh();
    CHECK (editor.getModeText().startsWith ("Plate  Diffusion "));
    CHECK (editor.getModeText().contains ("  Size "));
    const auto shortTail = editor.getShownSeconds();
    decayKnob->setValue (2.0, juce::sendNotificationSync);
    diffusion->setValue (0.5, juce::sendNotificationSync);
    editor.refresh();
    CHECK (editor.getModeText() == juce::String ("Plate"));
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
    };

    phazite::ui::ReverbEditor editor (phazite::makeDeviceHandle (s, id));
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());

    // A room: its Source faint, its Diffusion and Damping not, and nothing to choose or drop.
    CHECK (editor.isFaint (Reverb::source));
    CHECK_FALSE (editor.isFaint (Reverb::diffusion));
    CHECK_FALSE (editor.isFaint (Reverb::damping));
    CHECK_FALSE (editor.getChooseButton().isVisible());
    CHECK_FALSE (editor.isWaitingForSound());

    // The Impulse space picked, with no sound yet: the map says where to drop one, and the button chooses one.
    auto* mode = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("mode"));
    auto* source = dynamic_cast<juce::ComboBox*> (editor.findControlForTests ("source"));
    REQUIRE (mode != nullptr);
    REQUIRE (source != nullptr);
    CHECK (source->getTitle() == juce::String ("Source"));
    CHECK (source->getNumItems() == 3);
    CHECK (source->getText() == juce::String ("Sound"));
    mode->setSelectedItemIndex (Reverb::impulse, juce::sendNotificationSync);
    settle (editor);
    CHECK (valueOf ("mode") == (float) Reverb::impulse);
    CHECK (editor.getModeText() == juce::String ("Impulse"));
    CHECK (editor.isWaitingForSound());
    CHECK (editor.getChooseButton().isShowing());
    CHECK (editor.isFaint (Reverb::diffusion));
    CHECK (editor.isFaint (Reverb::damping));
    CHECK_FALSE (editor.isFaint (Reverb::source));
    CHECK_FALSE (editor.isFaint (Reverb::size)); // a sound is read at its Size
    phazite::test::checkChildrenApart (editor);

    // A sound dropped on it: put on the reverb as one undo step, named at the map's top; what isn't a sound, refused.
    const auto sound = phazite::test::writeSound (temp.folder.getChildFile ("Drops/Hall.wav"), 0.5);
    REQUIRE (editor.dropFile (sound));
    phazite::test::waitForAudioWork(); // copied into the project in the background, as the sampler's sound is
    settle (editor);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Put Hall on the Reverb"));
    CHECK (editor.getModeText() == juce::String ("Impulse  Hall"));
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
    CHECK (editor.getReadout() == juce::String ("0.5 s, the whole sound  Pre-delay 10 ms"));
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

    // A shape: the map's top names it, its Size faint, and nothing to drop.
    source->setSelectedItemIndex ((int) phazite::devices::impulse::Source::reverse, juce::sendNotificationSync);
    settle (editor);
    CHECK (editor.getModeText() == juce::String ("Impulse  Reverse"));
    CHECK (editor.isFaint (Reverb::size));
    CHECK_FALSE (editor.isWaitingForSound());
    juce::ignoreUnused (map.createComponentSnapshot (map.getLocalBounds()));

    // Back to a hall: the Impulse space's controls faint again, and no button.
    mode->setSelectedItemIndex (Reverb::hall, juce::sendNotificationSync);
    settle (editor);
    CHECK (editor.isFaint (Reverb::source));
    CHECK_FALSE (editor.isFaint (Reverb::diffusion));
    CHECK_FALSE (editor.isFaint (Reverb::size));
    CHECK_FALSE (editor.getChooseButton().isVisible());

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
