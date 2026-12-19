// SPDX-License-Identifier: AGPL-3.0-or-later
// The sampler's editor (src/ui/devices/SamplerEditor.h), driven as the user would: its sound named and drawn, a control for
// every parameter, the sound menu, a sound dropped on the drawing, its markers dragged as one undo step each (snapping to a
// zero crossing), the controls of the mode it plays in (those it doesn't use hidden), the root chip that plays the sound and
// the drawing's right-click menu, the chip moving the root only once dragged and its menu, the corner whole at a third of
// the dock, a control held while the mode changes, slices added under the drawing and taken away by a double-click, how it
// fits the default dock and shows Main and More side by side wider, where it shows Start Random, Key Time and the filter's
// Velocity, and Slice's Voice without the voices' mode and Glide.
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/sampler/FactorySamples.h"
#include "devices/sampler/Sampler.h"
#include "model/base/Utf8.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/SamplerEditor.h"
#include "ui/devices/SamplerInstrumentView.h"
#include "ui/theme/DesignTokens.h"

#include <vector>

namespace
{
using phazite::devices::Sampler;
using phazite::ui::SamplerEditor;

// The sampler on a project's first track, and its editor in a window.
struct Screen
{
    Screen()
    {
        sampler = song.setInstrument (song.firstTrack, Sampler::typeID);
        REQUIRE (sampler.isValid());
        phazite::getSession (song.context)->update();
        getSong().getHistory().clear();
        editor = std::make_unique<SamplerEditor> (phazite::makeDeviceHandle (getSong(), sampler));
        window = std::make_unique<phazite::test::TestWindow> (*editor, editor->getWidth(), editor->getHeight());
    }

    ~Screen()
    {
        window = nullptr;
        editor = nullptr;
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }
    float getValue (const char* id) const { return phazite::getValueSetByHand (getSong(), phazite::ParameterRef { sampler, id }); }
    juce::String describeUndo() const { return phazite::describeUndo (&getSong()); }

    void settle()
    {
        phazite::getSession (song.context)->update();
        editor->refresh();
    }

    phazite::test::TemporaryFolder temp;
    phazite::test::TestSong song;
    phazite::DeviceID sampler;
    std::unique_ptr<SamplerEditor> editor;
    std::unique_ptr<phazite::test::TestWindow> window;
};

// The voices the sampler plays after its next tenth of a second, at its defaults with its loop on and its release short, so
// that a note held plays on and a note let go stops within the block.
int playNext (Sampler& sampler)
{
    std::vector<float> values;

    for (const auto& parameter : Sampler::info.parameters)
        values.push_back (parameter.defaultValue);

    values[(size_t) Sampler::loopOn] = 1.0f;
    values[(size_t) Sampler::release] = 0.5f; // ms

    juce::AudioBuffer<float> buffer (2, 4800);
    buffer.clear();
    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    sampler.process (block);
    return sampler.getActiveVoices();
}
} // namespace

TEST_CASE ("The sampler's editor names its sound and has a titled control for every parameter")
{
    Screen screen;
    auto& editor = *screen.editor;
    CHECK (
        dynamic_cast<SamplerEditor*> (phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (screen.getSong(), screen.sampler)).get())
        != nullptr);
    CHECK (editor.getSoundButton().getButtonText() == juce::String ("808 Bass"));
    CHECK (editor.getSampleView().getTitle() == juce::String ("Sound"));

    for (const auto& parameter : Sampler::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        const auto* control = editor.findControlForTests (parameter.id);
        REQUIRE (control != nullptr);
        CHECK (control->getTitle() == phazite::toString (parameter.name));
    }
}

TEST_CASE ("The sampler's sound menu lists its factory sounds by kit, and puts the one chosen on it")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto menu = editor.getSoundMenu();
    const auto* bass = phazite::test::findMenuItem (menu, { "808 Bass" });
    REQUIRE (bass != nullptr);
    CHECK (bass->isTicked);
    CHECK (phazite::test::findMenuItem (menu, { "Load Sound File..." }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Find Root Key" }) == nullptr); // a button of its own, beside the root
    REQUIRE (phazite::test::findMenuItem (menu, { "808 Kit", "808 Kick" }) != nullptr);

    REQUIRE (phazite::test::runMenuItem (menu, { "808 Kit", "808 Kick" }));
    screen.settle();
    CHECK (editor.getSoundButton().getButtonText() == juce::String ("808 Kick"));
    CHECK (screen.describeUndo() == juce::String ("Undo Put 808 Kick on the Sampler"));

    // The sounds made to play across the keys are in the menu itself, the bass first; the kits' under their kits' names,
    // the default kit's first.
    menu = editor.getSoundMenu();
    const auto* wide = phazite::test::findMenuItem (menu, { "Wide Saw" });
    REQUIRE (wide != nullptr);
    CHECK_FALSE (wide->isTicked);
    CHECK (phazite::test::findMenuItem (menu, { "Default Kit", "Kick" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Default Kit", "Wide Saw" }) == nullptr);

    // Chosen, it plays looped, the whole of it: it is one seamless loop.
    REQUIRE (phazite::test::runMenuItem (menu, { "Wide Saw" }));
    screen.settle();
    CHECK (editor.getSoundButton().getButtonText() == juce::String ("Wide Saw"));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Wide Saw on the Sampler"));
    CHECK (screen.getValue ("loopOn") == 1.0f);
    CHECK (screen.getValue ("loopStart") == 0.0f);
    CHECK (screen.getValue ("loopEnd") == 1.0f);
    CHECK (editor.getMarkerX (Sampler::loopStart) < editor.getMarkerX (Sampler::loopEnd) - 300.0f); // the band across the drawing
    menu = editor.getSoundMenu();
    REQUIRE (phazite::test::findMenuItem (menu, { "Wide Saw" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Wide Saw" })->isTicked);
}

TEST_CASE ("A sound dropped on the sampler's drawing is put on it, as one undo step")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Drops/Vox.wav"), 0.5);
    REQUIRE (editor.dropFile (sound));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    screen.settle();
    CHECK (editor.getSoundButton().getButtonText() == juce::String ("Vox"));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Vox on the Sampler"));
    CHECK (screen.getValue ("root") == 57.0f); // the sine at 220 Hz: A3

    const auto text = screen.temp.folder.getChildFile ("words.txt");
    REQUIRE (text.replaceWithText ("words"));
    CHECK_FALSE (editor.dropFile (text));
}

TEST_CASE ("Dragging the sampler's start marker moves it as one undo step, onto a zero crossing")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = editor.getSampleView();
    const auto startX = editor.getMarkerX (Sampler::start);
    phazite::test::Mouse mouse (view);
    const auto from = juce::Point<float> (startX, (float) view.getHeight() / 2.0f).toInt();

    mouse.press (from);
    mouse.dragTo (from.translated (view.getWidth() / 4, 0));
    mouse.release();
    const auto start = screen.getValue ("start");
    CHECK (start > 0.2f);
    CHECK (start < 0.3f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Start"));

    // On a zero crossing of the 808.
    const auto sound = phazite::devices::getFactorySample (0);
    const auto at = (int) std::lround (start * (float) sound->audio.getNumSamples());
    CHECK (std::abs (sound->audio.getSample (0, at)) < 0.02f);

    phazite::undo (screen.getSong());
    CHECK (screen.getValue ("start") == 0.0f);
}

TEST_CASE ("The sampler's editor shows the controls of the mode it plays in, and hides those it doesn't use")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552, 260);
    const auto showing = [&editor] (const char* id)
    {
        const auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        return control->isShowing();
    };

    // Classic: its markers, the loop's group, the amp's envelope, the filter and the level; the root and Find Root Key in the
    // drawing's corner.
    CHECK (editor.getModeControls ((int) Sampler::Mode::classic).isShowing());
    CHECK_FALSE (editor.getModeControls ((int) Sampler::Mode::slice).isShowing());
    CHECK (showing ("loopOn"));
    CHECK (showing ("attack"));
    CHECK (showing ("cutoff"));
    CHECK (showing ("level"));
    CHECK (showing ("reverse"));
    CHECK (editor.getRootChip().isShowing());
    CHECK (editor.getFindRootKeyButton().isShowing());
    CHECK_FALSE (showing ("fadeIn"));
    CHECK_FALSE (showing ("choke"));

    // One-Shot: its markers, playback and fades; no loop, no amp envelope (the sound's length and the fades shape a note).
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::oneShot);
    screen.settle();
    CHECK (showing ("fadeIn"));
    CHECK (showing ("playback"));
    CHECK_FALSE (showing ("loopOn"));
    CHECK_FALSE (showing ("attack"));
    CHECK (editor.getRootChip().isShowing());

    // Slice: hidden, not faint, what it doesn't use: the root (each slice plays at its own pitch), the markers.
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::slice);
    screen.settle();
    CHECK (editor.getModeControls ((int) Sampler::Mode::slice).isShowing());
    CHECK_FALSE (editor.getModeControls ((int) Sampler::Mode::classic).isShowing());
    CHECK_FALSE (editor.getRootChip().isShowing());
    CHECK_FALSE (editor.getFindRootKeyButton().isShowing());
    CHECK_FALSE (showing ("start"));
    CHECK (showing ("choke"));
    CHECK (showing ("playThrough"));
    CHECK (showing ("cutoff"));
    CHECK (showing ("reverse"));

    // Instrument: its recordings play as they are, so no Reverse.
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::instrument);
    screen.settle();
    CHECK_FALSE (showing ("reverse"));
    CHECK (showing ("cutoff"));
    CHECK (showing ("level"));
}

TEST_CASE ("The sampler's Loop is a button in the loop's group, whose markers and crossfade are faint while it is off")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552, 260);
    screen.settle();
    const auto find = [&editor] (const char* id)
    {
        auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        return control;
    };

    // A button, not a knob, beside the loop's markers and crossfade in one group, apart from Start, Random and End.
    auto* loop = find ("loopOn");
    CHECK (dynamic_cast<juce::Button*> (loop) != nullptr);
    CHECK (loop->getParentComponent() == find ("loopStart")->getParentComponent());
    CHECK (loop->getParentComponent() == find ("loopCrossfade")->getParentComponent());
    CHECK (loop->getParentComponent() != find ("start")->getParentComponent());
    CHECK (loop->getX() < find ("loopStart")->getX());

    for (const auto* id : { "loopStart", "loopEnd", "loopCrossfade" })
        CHECK (find (id)->getAlpha() < 1.0f);

    // Clicked, the loop plays, as one undo step, and its group lights.
    phazite::test::Mouse (*loop).click (loop->getLocalBounds().getCentre());
    screen.settle();
    CHECK (screen.getValue ("loopOn") == 1.0f);
    CHECK (find ("loopStart")->getAlpha() == doctest::Approx (1.0f));

    phazite::undo (screen.getSong());
    screen.settle();
    CHECK (screen.getValue ("loopOn") == 0.0f);
    CHECK (find ("loopStart")->getAlpha() < 1.0f);
}

TEST_CASE ("The sampler's root chip plays the sound at the root as it is pressed; a right-click on the drawing opens its menu")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto* sampler = phazite::makeDeviceHandle (screen.getSong(), screen.sampler).getProcessor<Sampler>();
    REQUIRE (sampler != nullptr);
    sampler->prepare (48000.0, 4800);
    const phazite::test::HeldClock clock; // which a press can't wait too long for its block by

    auto& chip = editor.getRootChip();
    CHECK (chip.getTitle() == juce::String ("Root"));
    CHECK (chip.getTextFromValue (chip.getValue()).isNotEmpty());
    phazite::test::Mouse chipMouse (chip);
    chipMouse.press (chip.getLocalBounds().getCentre());
    CHECK (sampler->isWaitingToPlay());
    chipMouse.release();
    chipMouse.pause();
    CHECK_FALSE (screen.getSong().getHistory().canUndo()); // a press alone changes nothing

    // Find Root Key, beside it, sets the root from the sound's pitch, as one undo step.
    CHECK (editor.getFindRootKeyButton().getButtonText() == juce::String ("Find Root Key"));
    CHECK (editor.getFindRootKeyButton().getTooltip().isNotEmpty());
    const auto factoryRoot = screen.getValue ("root");
    screen.song.setParameter (screen.sampler, "root", factoryRoot + 5.0f);
    screen.settle();
    phazite::test::Mouse (editor.getFindRootKeyButton()).click (editor.getFindRootKeyButton().getLocalBounds().getCentre());
    screen.settle();
    CHECK (screen.getValue ("root") == factoryRoot);
    CHECK (screen.describeUndo() == juce::String ("Undo Find Root Key"));
    CHECK (chip.getValue() == (double) factoryRoot);
    screen.getSong().getHistory().clear();

    // A right-click on the drawing: the sound's menu, and nothing played or changed.
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    auto& view = editor.getSampleView();
    phazite::test::Mouse viewMouse (view);
    const auto waiting = sampler->isWaitingToPlay();
    viewMouse.click ({ view.getWidth() / 2, view.getHeight() / 4 }, juce::ModifierKeys::rightButtonModifier);
    // The menu is up, unless JUCE has already taken it down again where the program isn't the foreground one.
    CHECK ((juce::Component::getCurrentlyModalComponent() != nullptr || ! juce::Process::isForegroundProcess()));
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    CHECK (sampler->isWaitingToPlay() == waiting);
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
}

TEST_CASE ("The sampler's root chip moves the root only once dragged; a press that jitters plays, changes nothing and stops")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto* sampler = phazite::makeDeviceHandle (screen.getSong(), screen.sampler).getProcessor<Sampler>();
    REQUIRE (sampler != nullptr);
    sampler->prepare (48000.0, 4800);
    const phazite::test::HeldClock clock; // which a press can't wait too long for its block by

    auto& chip = editor.getRootChip();
    const auto root = screen.getValue ("root");
    const auto centre = chip.getLocalBounds().getCentre();
    phazite::test::Mouse mouse (chip);
    mouse.setEventInterval (400); // each event longer after the one before than JUCE's long press, which isn't a drag

    // Pressed, moved a pixel and let go: it plays while held and stops as it is let go, the root as it was, nothing to undo.
    mouse.press (centre);
    CHECK (playNext (*sampler) == 1);
    mouse.dragTo (centre.translated (0, -1));
    CHECK (playNext (*sampler) == 1);
    mouse.release();
    CHECK (playNext (*sampler) == 0);
    mouse.pause();
    screen.settle();
    CHECK (screen.getValue ("root") == root);
    CHECK_FALSE (screen.getSong().getHistory().canUndo());

    // Dragged up: the sound stops as the root moves, as one undo step.
    mouse.press (centre);
    CHECK (playNext (*sampler) == 1);
    mouse.dragTo (centre.translated (0, -10));
    mouse.dragTo (centre.translated (0, -30));
    CHECK (playNext (*sampler) == 0);
    mouse.release();
    mouse.pause();
    screen.settle();
    CHECK (screen.getValue ("root") > root);
    CHECK (screen.getSong().getHistory().canUndo());
    phazite::undo (screen.getSong());
    screen.settle();
    CHECK (screen.getValue ("root") == root);

    // A drag begun past the threshold reaches the range's ends, counted from where it began, not from the press.
    const auto dragFromTo = [&] (float from, int by)
    {
        screen.song.setParameter (screen.sampler, "root", from);
        screen.settle();
        mouse.press (centre);
        mouse.dragTo (centre.translated (0, by / 4));
        mouse.dragTo (centre.translated (0, by));
        mouse.release();
        mouse.pause();
        screen.settle();
        return screen.getValue ("root");
    };
    CHECK (dragFromTo (125.0f, -40) == 127.0f);
    CHECK (dragFromTo (2.0f, 40) == 0.0f);
    CHECK (playNext (*sampler) == 0);
    screen.song.setParameter (screen.sampler, "root", root);
    screen.settle();
    screen.getSong().getHistory().clear();

    // A right-click: its menu, and nothing played or changed.
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    mouse.setEventInterval (0);
    mouse.click (centre, juce::ModifierKeys::rightButtonModifier);
    // The menu is up, unless JUCE has already taken it down again where the program isn't the foreground one.
    CHECK ((juce::Component::getCurrentlyModalComponent() != nullptr || ! juce::Process::isForegroundProcess()));
    CHECK (playNext (*sampler) == 0);
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    CHECK (playNext (*sampler) == 0);
    CHECK (screen.getValue ("root") == root);
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
}

TEST_CASE ("A narrow sampler's drawing shows its root chip and Find Root Key whole, in rows, in its lower half at any height")
{
    Screen screen;
    auto& editor = *screen.editor;

    // The corner, where the drawing shows: the chip and Find Root Key whole inside the drawing, in its lower half (so that
    // its markers and loop band are reached above them), nothing over another; whether the sound's name shows too.
    auto namesShown = 0, namesHidden = 0;
    const auto checkCorner = [&]
    {
        auto& view = editor.getSampleView();

        if (! view.isShowing())
            return false;

        auto& chip = editor.getRootChip();
        auto* find = dynamic_cast<juce::TextButton*> (&editor.getFindRootKeyButton());
        REQUIRE (find != nullptr);
        CHECK (chip.isShowing());
        CHECK (find->isShowing());
        const auto drawing = view.getLocalBounds();
        const auto chipBounds = view.getLocalArea (&chip, chip.getLocalBounds());
        CHECK (drawing.contains (chipBounds));
        CHECK (drawing.contains (view.getLocalArea (find, find->getLocalBounds())));
        CHECK (find->getWidth() >= find->getBestWidthForHeight (find->getHeight()));
        auto& name = editor.getSoundButton();
        if (name.isVisible())
            CHECK (view.getLocalArea (&name, name.getLocalBounds()).getY() >= drawing.getCentreY());
        else
            CHECK (chipBounds.getY() >= drawing.getY() + phazite::ui::Space::s); // under the markers' flags

        ++(name.isVisible() ? namesShown : namesHidden);
        phazite::test::checkChildrenApart (view);
        return true;
    };

    for (const auto mode : { Sampler::Mode::classic, Sampler::Mode::oneShot })
    {
        CAPTURE ((int) mode);
        screen.song.setParameter (screen.sampler, "mode", (float) mode);
        screen.settle();

        // A third of the dock, in pages: the name over the chip and Find Root Key.
        screen.window->setSize (184, 260);
        editor.setSize (184, 260);
        auto seen = false;
        phazite::test::forEveryPage (editor.getLayout(), [&] { seen = checkCorner() || seen; });
        CHECK (seen);

        // Narrow and tall enough for the rows without pages, the drawing taking their shortfall: where it is too low for
        // the name over the others, the name goes (the right-click opens its menu) and the chip and Find Root Key stay.
        for (const auto width : { 184, 264 })
        {
            auto unpaged = 0;

            for (int height = 260; height <= 720; height += 4)
            {
                CAPTURE (width);
                CAPTURE (height);
                screen.window->setSize (width, height);
                editor.setSize (width, height);

                if (! editor.getLayout().usesPages() && checkCorner())
                    ++unpaged;
            }

            CHECK (unpaged > 0);
        }
    }

    CHECK (namesShown > 0);
    CHECK (namesHidden > 0);
}

TEST_CASE ("A sampler's control held while its mode changes, which hides it, ends its drag as one undo step when let go")
{
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552, 260);
    const auto start = screen.getValue ("start");
    const auto level = screen.getValue ("level");
    auto* knob = editor.findControlForTests ("start");
    REQUIRE (knob != nullptr);
    REQUIRE (knob->isShowing());

    // Start dragged; meanwhile Slice mode (from a key or an automation's curve), which hides it; then let go.
    phazite::test::Mouse mouse (*knob);
    const auto centre = knob->getLocalBounds().getCentre();
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -20));
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::slice);
    screen.settle();
    CHECK_FALSE (knob->isShowing());
    mouse.dragTo (centre.translated (0, -30));
    mouse.release();
    mouse.pause();
    screen.settle();
    CHECK (screen.getValue ("mode") == (float) Sampler::Mode::slice);
    CHECK (screen.getValue ("start") != start);

    // Nothing is left open: a change after it is a step of its own, which an Undo takes back alone.
    screen.song.setParameter (screen.sampler, "level", 0.25f);
    screen.settle();
    phazite::undo (screen.getSong());
    screen.settle();
    CHECK (screen.getValue ("level") == level);
    CHECK (screen.getValue ("start") != start);

    // Undone back to where it began, Classic again (a mode switched by Undo), the knob shows and drags again.
    for (int each = 0; each < 3 && screen.getSong().getHistory().canUndo(); ++each)
        phazite::undo (screen.getSong());

    screen.settle();
    CHECK (screen.getValue ("mode") == (float) Sampler::Mode::classic);
    CHECK (screen.getValue ("start") == start);
    REQUIRE (knob->isShowing());
    const auto before = screen.getValue ("start");
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -20));
    mouse.release();
    mouse.pause();
    screen.settle();
    CHECK (screen.getValue ("start") != before);
}

TEST_CASE ("In Slice mode, the sampler's Voice shows Bend and Velocity, without the voices' mode and Glide, which do nothing there")
{
    Screen screen;
    auto& editor = *screen.editor;
    screen.window->setSize (1192, 398);
    editor.setSize (1192, 398);
    REQUIRE (editor.areViewsSideBySide());
    const auto showing = [&editor] (const char* id)
    {
        const auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        return control->isShowing();
    };

    CHECK (showing ("voiceMode"));
    CHECK (showing ("glide"));
    CHECK (showing ("bendRange"));

    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::slice);
    screen.settle();
    CHECK_FALSE (showing ("voiceMode"));
    CHECK_FALSE (showing ("glide"));
    CHECK (showing ("bendRange"));
    CHECK (showing ("velocity"));
}

TEST_CASE ("In Slice mode, a click under the sampler's drawing adds a slice, and a double-click on one takes it away")
{
    Screen screen;
    auto& editor = *screen.editor;
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::slice);
    screen.song.setParameter (screen.sampler, "sliceBy", (float) Sampler::SliceBy::manual);
    screen.settle();
    REQUIRE (editor.getSliceXs().empty());

    auto& view = editor.getSampleView();
    phazite::test::Mouse mouse (view);
    const auto under = juce::Point<int> (view.getWidth() / 2, view.getHeight() - 5);
    mouse.click (under);
    screen.settle();
    REQUIRE (editor.getSliceXs().size() == 1);
    CHECK (screen.describeUndo() == juce::String ("Undo Add Slice"));
    CHECK (phazite::getSlicePositions (screen.getSong(), screen.sampler).size() == 1);

    const auto x = juce::roundToInt (editor.getSliceXs()[0]);
    mouse.doubleClick ({ x, view.getHeight() / 3 });
    screen.settle();
    CHECK (editor.getSliceXs().empty());
    CHECK (screen.describeUndo() == juce::String ("Undo Delete Slice"));
}

TEST_CASE ("The sampler's editor shows its Main whole at the default dock in every mode, and Main and More side by side wider")
{
    Screen screen;
    auto& editor = *screen.editor;
    constexpr int dockWidth = 552, dockHeight = 260; // beside the Devices view's column

    for (const auto mode : { Sampler::Mode::classic, Sampler::Mode::oneShot, Sampler::Mode::slice, Sampler::Mode::instrument })
    {
        for (auto sliceBy = 0; sliceBy < (mode == Sampler::Mode::slice ? 4 : 1); ++sliceBy)
        {
            CAPTURE ((int) mode);
            CAPTURE (sliceBy);
            screen.song.setParameter (screen.sampler, "mode", (float) mode);
            screen.song.setParameter (screen.sampler, "sliceBy", (float) sliceBy);
            screen.settle();

            REQUIRE (editor.getMinimumHeightAtWidth (dockWidth) <= dockHeight);
            editor.setSize (dockWidth, dockHeight);
            CHECK_FALSE (editor.isMoreView (editor.getShownView()));
            CHECK_FALSE (editor.getLayout().usesPages());

            for (int column = 0; column < editor.getLayout().getNumColumns(); ++column)
                CHECK_FALSE (editor.getLayout().usesTabs (column));

            if (mode == Sampler::Mode::instrument)
                CHECK (editor.getInstrumentView().isShowing());
            else
                CHECK (editor.getSampleView().getWidth() > 400); // the drawing takes the width
            phazite::test::checkChildrenApart (editor);
            CHECK (phazite::test::findCutOnEveryPage (editor, editor.getLayout()).joinIntoString (", ") == juce::String());

            // Wider and taller, Main and More side by side.
            editor.setSize (1192, 398);
            CHECK (editor.areViewsSideBySide());
            CHECK (editor.findControlForTests ("transpose")->isShowing());
            CHECK (editor.findControlForTests ("cutoff")->isShowing());
            phazite::test::checkChildrenApart (editor);
        }
    }
}

TEST_CASE ("The sampler's editor shows Start Random beside Start, Key Time with the amp envelope and Velocity with the filter")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto showing = [&editor] (const char* id)
    {
        const auto* control = editor.findControlForTests (id);
        REQUIRE (control != nullptr);
        return control->isShowing();
    };

    // In a window of its own, every part at once: Start Random in the row under the drawing, right of Start, in Classic and
    // in One-Shot, whose notes it moves, and not in Slice mode, where a slice starts where it is cut.
    const auto& classic = editor.getModeControls ((int) Sampler::Mode::classic);
    CHECK (classic.isShowing());
    const auto* start =
        dynamic_cast<phazite::ui::ParameterControls&> (editor.getModeControls ((int) Sampler::Mode::classic)).findControl (Sampler::start);
    const auto* random = dynamic_cast<phazite::ui::ParameterControls&> (editor.getModeControls ((int) Sampler::Mode::classic))
                             .findControl (Sampler::startRandom);
    const auto* end =
        dynamic_cast<phazite::ui::ParameterControls&> (editor.getModeControls ((int) Sampler::Mode::classic)).findControl (Sampler::end);
    REQUIRE (start != nullptr);
    REQUIRE (random != nullptr);
    REQUIRE (end != nullptr);
    CHECK (random->isShowing());
    CHECK (random->getTitle() == juce::String ("Start Random"));
    CHECK (start->getX() < random->getX());
    CHECK (random->getX() < end->getX());
    CHECK (random->getY() == start->getY());

    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::oneShot);
    screen.settle();
    auto& oneShot = dynamic_cast<phazite::ui::ParameterControls&> (editor.getModeControls ((int) Sampler::Mode::oneShot));
    REQUIRE (oneShot.findControl (Sampler::startRandom) != nullptr);
    CHECK (oneShot.findControl (Sampler::startRandom)->isShowing());

    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::slice);
    screen.settle();
    auto& slice = dynamic_cast<phazite::ui::ParameterControls&> (editor.getModeControls ((int) Sampler::Mode::slice));
    CHECK (slice.isShowing());
    CHECK (slice.findControl (Sampler::startRandom) == nullptr);

    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::classic);
    screen.settle();

    // On More, Key Time with the amp's curves, the filter's Velocity with its key amount. Each turns its parameter as one undo
    // step.
    editor.setSize (1192, 398);
    REQUIRE (editor.areViewsSideBySide());
    CHECK (showing ("keyTime"));
    CHECK (showing ("filterVelocity"));
    CHECK (editor.findControlForTests ("keyTime")->getParentComponent()
           == editor.findControlForTests ("attackCurve")->getParentComponent());
    CHECK (editor.findControlForTests ("filterVelocity")->getParentComponent()
           == editor.findControlForTests ("keyTracking")->getParentComponent());
    CHECK (editor.findControlForTests ("keyTime")->getTitle() == juce::String ("Key Time"));
    CHECK (editor.findControlForTests ("filterVelocity")->getTitle() == juce::String ("Filter Velocity"));

    auto* keyTime = dynamic_cast<phazite::ui::Knob*> (editor.findControlForTests ("keyTime"));
    REQUIRE (keyTime != nullptr);
    CHECK (keyTime->getValue() == 0.0);
    keyTime->setValue (1.0, juce::sendNotificationSync);
    CHECK (screen.getValue ("keyTime") == 1.0f);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Key Time"));

    // In the default dock, Main shows the drawing with Start Random and the amp; More, under its tab, Key Time and Velocity.
    editor.setSize (552, 260);
    REQUIRE_FALSE (editor.areViewsSideBySide());
    CHECK (showing ("startRandom"));
    CHECK (showing ("attack"));
    CHECK_FALSE (showing ("keyTime"));
    CHECK_FALSE (showing ("filterVelocity"));

    for (int view = 0; view < editor.getNumViews(); ++view)
        if (editor.isMoreView (view) && editor.getViewMode (view) == (int) Sampler::Mode::classic)
            editor.showView (view);

    CHECK_FALSE (editor.getSampleView().isShowing());

    // Each on a page of More, or under a tab of its column there.
    const auto showsOnMore = [&editor, &showing] (const char* id)
    {
        auto& layout = editor.getLayout();

        for (int page = 0; page < std::max (1, layout.getNumPages()); ++page)
        {
            if (layout.usesPages())
                layout.showPage (page);

            for (int column = 0; column < layout.getNumColumns(); ++column)
                for (int part = 0; part < (layout.usesTabs (column) ? layout.getNumParts (column) : 1); ++part)
                {
                    if (layout.usesTabs (column))
                        layout.showPart (column, part);

                    if (showing (id))
                        return true;
                }
        }

        return false;
    };
    CHECK (showsOnMore ("keyTime"));
    CHECK (showsOnMore ("filterVelocity"));
}
