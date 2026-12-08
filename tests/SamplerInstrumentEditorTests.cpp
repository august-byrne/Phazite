// SPDX-License-Identifier: AGPL-3.0-or-later
// The sampler's editor in Instrument mode (src/ui/devices/SamplerEditor.h, SamplerInstrumentView.h), driven as the user
// would: with no instrument, a sentence and a button to choose one; an instrument dropped on it or chosen from its menu,
// its load counted file by file while the rest of the editor works; its map of regions over a keyboard; how large it is and
// what it left out, in a counted line that opens a card; one that can't be read, with why; the menu's Reload, Show in
// Folder and Remove; the parts that do nothing in Instrument mode faint; the default dock; and what happens when the song
// changes under it (an Undo while it loads, the sampler removed, another project opened).
#include "AppScreen.h"
#include "EnginePlayback.h"
#include "InstrumentFiles.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/sampler/Sampler.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/SamplerInstruments.h"
#include "model/mixer/internal/Mixer.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playback.h"
#include "ui/devices/SamplerEditor.h"
#include "ui/devices/SamplerInstrumentView.h"
#include "ui/input/LibraryDrag.h"
#include "ui/mixer/DevicesView.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <atomic>
#include <set>
#include <string>
#include <vector>

namespace
{
using phazite::InstrumentInfo;
using phazite::devices::Sampler;
using phazite::ui::SamplerEditor;

// The sampler on a project's first track, in Instrument mode, and its editor in a window.
struct Screen
{
    Screen()
    {
        sampler = song.setInstrument (song.firstTrack, Sampler::typeID);
        REQUIRE (sampler.isValid());
        song.setParameter (sampler, "mode", (float) Sampler::Mode::instrument);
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
    juce::String describeUndo() const { return phazite::describeUndo (&getSong()); }
    phazite::ui::SamplerInstrumentView& getView() const { return editor->getInstrumentView(); }

    void settle()
    {
        phazite::getSession (song.context)->update();
        editor->refresh();
    }

    // Waits until the view shows the instrument loaded (or failed).
    void waitForInstrument()
    {
        REQUIRE (phazite::test::runTimersUntil (
            [this]
            {
                settle();
                const auto state = getView().getShown().state;
                return state == InstrumentInfo::State::loaded || state == InstrumentInfo::State::failed;
            }));
    }

    // Waits until no load's job is left, and ticks once more: a view that asked as the load ended may have read the loads'
    // version before the load's last move and the load after it, and so asks once more. At rest only after that.
    void waitForLoadsToEnd()
    {
        REQUIRE (phazite::test::runTimersUntil ([] { return phazite::countInstrumentLoadJobs() == 0; }));
        settle();
    }

    phazite::test::TemporaryFolder temp; // the instruments, outside the project
    phazite::test::TestSong song;
    phazite::DeviceID sampler;
    std::unique_ptr<SamplerEditor> editor;
    std::unique_ptr<phazite::test::TestWindow> window;
};

// Holds each load before it reads each file, and lets one file through at a time.
struct SteppedLoads
{
    SteppedLoads()
    {
        phazite::setInstrumentReadHook (
            [this] (const juce::File&)
            {
                ++arrived;

                if (! everything.load())
                    step.wait (phazite::test::hangTimeout);

                ++passed;
            });
    }

    ~SteppedLoads()
    {
        letGo();
        phazite::setInstrumentReadHook (nullptr);
    }

    // One file through, once a load waits before it: a pass counted (the next file may arrive at once after it).
    void next()
    {
        REQUIRE (phazite::test::runTimersUntil ([this] { return arrived.load() > passed.load(); }));
        const auto before = passed.load();
        step.signal();
        REQUIRE (phazite::test::runTimersUntil ([this, before] { return passed.load() > before; }));
    }

    void letGo()
    {
        everything.store (true);
        step.signal();
    }

    std::atomic<int> arrived { 0 }, passed { 0 };
    std::atomic<bool> everything { false };
    juce::WaitableEvent step { false };
};

// What a screen reader reads of a component's value (made afresh: a window on no screen has no handlers of its own).
juce::String readValue (juce::Component& component)
{
    const auto handler = component.createAccessibilityHandler();
    REQUIRE (handler != nullptr);
    REQUIRE (handler->getValueInterface() != nullptr);
    return handler->getValueInterface()->getCurrentValueAsString();
}

// Whether it is drawn faint: it, or a part it is in.
bool isFaint (const juce::Component* control)
{
    REQUIRE (control != nullptr);

    for (auto* each = control; each != nullptr; each = each->getParentComponent())
        if (each->getAlpha() < 1.0f)
            return true;

    return false;
}
} // namespace

TEST_CASE ("In Instrument mode without an instrument, the sampler's editor says how to choose one, where the sound was drawn")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = screen.getView();

    // The instrument's part in place of the drawing and the mode's controls; its name's button asks for one.
    CHECK (view.isShowing());
    CHECK_FALSE (editor.getSampleView().isShowing());
    CHECK_FALSE (editor.getSoundButton().isShowing());

    for (const auto mode : { Sampler::Mode::classic, Sampler::Mode::oneShot, Sampler::Mode::slice })
        CHECK_FALSE (editor.getModeControls ((int) mode).isShowing());

    CHECK (&editor.getModeControls ((int) Sampler::Mode::instrument) == &view); // its part in the controls' place

    CHECK (view.getMessage() == juce::String ("Choose an SFZ file, or drag one here"));
    CHECK (view.getChooseButton().isShowing());
    CHECK (editor.getInstrumentButton().isShowing());
    CHECK (editor.getInstrumentButton().getButtonText() == juce::String ("Choose an SFZ File..."));
    CHECK (editor.getInstrumentButton().getTitle() == juce::String ("Instrument Choice"));
    CHECK_FALSE (view.getLoadBar().isShowing());
    CHECK_FALSE (view.getMap().isShowing());

    // What does nothing in Instrument mode faint (sampler.md, "What applies in Instrument mode"): the root, Reverse, the amp
    // envelope and its Key Time; the voices' mode, glide, transpose and level as they are (the filter faint while it is off).
    CHECK (isFaint (editor.findControlForTests ("root")));
    CHECK (isFaint (editor.findControlForTests ("reverse")));
    CHECK (isFaint (editor.findControlForTests ("attack")->getParentComponent()));
    CHECK_FALSE (isFaint (editor.findControlForTests ("voiceMode")));
    CHECK_FALSE (isFaint (editor.findControlForTests ("glide")));
    CHECK_FALSE (isFaint (editor.findControlForTests ("transpose")));
    CHECK_FALSE (isFaint (editor.findControlForTests ("level")));

    // Its button chooses a file, as its Choose does.
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    editor.chooseInstrumentFile = [&grand] (std::function<void (const juce::File&)> put) { put (grand); };
    phazite::test::Mouse (view.getChooseButton()).click (view.getChooseButton().getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    CHECK (screen.describeUndo() == juce::String ("Undo Put Grand on the Sampler"));
    screen.waitForInstrument();
    CHECK (editor.getInstrumentButton().getButtonText() == juce::String ("Grand"));

    // In another mode, the drawing again.
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::classic);
    screen.settle();
    CHECK_FALSE (view.isShowing());
    CHECK (editor.getSampleView().isShowing());
    CHECK (editor.getSoundButton().isShowing());
    CHECK_FALSE (isFaint (editor.findControlForTests ("root")));
}

TEST_CASE ("An instrument loading shows its files read of how many, moving file by file, and the rest of the editor works meanwhile")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = screen.getView();
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    SteppedLoads loads;

    REQUIRE (editor.dropFile (grand));
    screen.settle();
    CHECK (screen.describeUndo() == juce::String ("Undo Put Grand on the Sampler"));
    CHECK (view.getShown().state == InstrumentInfo::State::loading);
    CHECK (view.getMessage() == juce::String ("Loading \"Grand\"..."));
    CHECK (view.getLoadBar().isShowing());
    CHECK (view.getLoadBar().getTitle() == juce::String ("Instrument loading"));
    CHECK (readValue (view.getLoadBar()) == juce::String ("0 of 1 file read"));

    // Its text read, the count of its recordings known; then each recording.
    loads.next();
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            screen.settle();
            return readValue (view.getLoadBar()) == juce::String ("1 of 4 files read");
        }));

    loads.next();
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            screen.settle();
            return readValue (view.getLoadBar()) == juce::String ("2 of 4 files read");
        }));

    // A knob turns meanwhile, as one step.
    auto* transpose = dynamic_cast<juce::Slider*> (editor.findControlForTests ("transpose"));
    REQUIRE (transpose != nullptr);
    transpose->setValue (transpose->getValue() + 1.0, juce::sendNotificationSync);
    CHECK (screen.describeUndo() == juce::String ("Undo Change Transpose"));

    loads.letGo();
    screen.waitForInstrument();
    CHECK (view.getShown().state == InstrumentInfo::State::loaded);
    CHECK_FALSE (view.getLoadBar().isShowing());
    CHECK (view.getMap().isShowing());
    CHECK (view.getMessage().isEmpty());
    CHECK (view.getSizeText().startsWith ("3 regions, 3 recordings, "));
}

TEST_CASE ("A loaded instrument's map draws each region at its keys and velocities, what plays as a key comes up along its top")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = screen.getView();
    const auto upright = phazite::test::writeUpright (screen.temp.folder);
    REQUIRE (editor.dropFile (upright));
    screen.waitForInstrument();
    REQUIRE (view.getShown().state == InstrumentInfo::State::loaded);
    REQUIRE (view.getShown().regions.size() == 3); // soft, loud and the release: the sine and the two files not found left out

    auto& map = view.getMap();
    CHECK (map.getTitle() == juce::String ("Instrument map"));
    CHECK (map.getDescription() == juce::String ("3 regions on 8 keys in 2 velocity layers, 1 release sound"));

    // C3 to B3: the C at or below and the B at or above the keys its regions play (48 to 55, from C3: one octave).
    const auto soft = view.getRegionArea (0), loud = view.getRegionArea (1), release = view.getRegionArea (2);
    const auto inside = map.getLocalBounds().toFloat().reduced (1.0f);
    const auto column = inside.getWidth() / 12.0f;
    CHECK (soft.getX() == doctest::Approx (inside.getX()));
    CHECK (soft.getRight() == doctest::Approx (inside.getX() + 8.0f * column));
    CHECK (release.getRight() == doctest::Approx (inside.getX() + 6.0f * column));
    CHECK (loud.getX() == doctest::Approx (soft.getX()));
    CHECK (loud.getBottom() == doctest::Approx (soft.getY()).epsilon (0.01)); // velocity up: loud above soft, meeting at 64
    CHECK (soft.getHeight() == doctest::Approx (loud.getHeight()).epsilon (0.05));
    CHECK (release.getBottom() < loud.getY()); // in the band along the top
    CHECK (release.getHeight() < soft.getHeight() / 4.0f);

    // Painted: the regions' columns differ from those no region plays (keys 56 to 59; 54 to 59 along the top).
    const auto picture = map.createComponentSnapshot (map.getLocalBounds(), true, 1.0f);
    const auto colourAt = [&picture] (juce::Point<float> at)
    { return picture.getPixelAt (juce::roundToInt (at.x), juce::roundToInt (at.y)); };
    const auto empty = juce::Point<float> (inside.getX() + 10.5f * column, soft.getCentreY());
    CHECK (colourAt (soft.getCentre()) != colourAt (empty));
    CHECK (colourAt (loud.getCentre()) != colourAt (empty));
    CHECK (colourAt (release.getCentre()) != colourAt ({ empty.x, release.getCentreY() }));

    // Drawn once, and not again at rest or as the editor shows what didn't change.
    screen.waitForLoadsToEnd();
    const auto made = view.countMapsMade();
    const auto asked = view.countAsked();
    CHECK (made == 1);

    for (int i = 0; i < 10; ++i)
        screen.settle();

    map.createComponentSnapshot (map.getLocalBounds(), true, 1.0f);
    CHECK (view.countMapsMade() == made);
    CHECK (view.countAsked() == asked);
}

TEST_CASE ("What an instrument left out is a counted line that opens a card listing it by group, which closes with Escape or Close")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = screen.getView();
    REQUIRE (editor.dropFile (phazite::test::writeUpright (screen.temp.folder)));
    screen.waitForInstrument();

    auto& line = view.getLeftOutButton();
    CHECK (line.isShowing());
    CHECK (line.getButtonText().endsWith ("3 regions left out and 2 files not found"));
    CHECK (line.getButtonText() == phazite::ui::describeInstrumentLeftOut (view.getShown()));
    CHECK_FALSE (line.getButtonText().contains ("xfin")); // no opcode outside the card
    CHECK (view.getSizeText().startsWith ("3 regions, 3 recordings, "));

    phazite::test::Mouse (line).click (line.getLocalBounds().getCentre());
    REQUIRE (view.isCardOpen());
    auto& card = view.getCard();
    CHECK (card.isShowing());
    CHECK (card.isReadOnly());
    CHECK (card.getTitle() == juce::String ("What the instrument left out"));
    CHECK_FALSE (view.getMap().isShowing());
    CHECK (view.getCopyButton().isShowing());
    CHECK (view.getCloseButton().isShowing());

    const auto text = card.getText();
    CHECK (text.contains ("Regions left out (3)"));
    CHECK (text.contains ("1 plays a sound another player makes itself (a sine or noise), which Phazite doesn't make"));
    CHECK (text.contains ("2 name recordings that weren't found"));
    CHECK (text.contains (
        "Files not found (2)\nThese recordings aren't where the instrument says, from its folder:\n    gone/one.wav\n    gone/two.wav"));
    CHECK (text == phazite::ui::describeInstrumentLeftOutCard (view.getShown()));

    // Escape closes it, the line focused again; Close too.
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK_FALSE (view.isCardOpen());
    CHECK (view.getMap().isShowing());
    CHECK (line.hasKeyboardFocus (false));

    phazite::test::Mouse (line).click (line.getLocalBounds().getCentre());
    REQUIRE (view.isCardOpen());
    phazite::test::Mouse (view.getCloseButton()).click (view.getCloseButton().getLocalBounds().getCentre());
    CHECK_FALSE (view.isCardOpen());

    // Open while the song changes under it: an Undo takes the instrument off, and the card goes with it.
    phazite::test::Mouse (line).click (line.getLocalBounds().getCentre());
    REQUIRE (view.isCardOpen());
    phazite::undo (screen.getSong());
    screen.settle();
    CHECK_FALSE (view.isCardOpen());
    CHECK (view.getShown().state == InstrumentInfo::State::none);
    CHECK (view.getMessage() == juce::String ("Choose an SFZ file, or drag one here"));
}

TEST_CASE ("An instrument that can't be read says why with its file and line, beside Reload and Choose")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = screen.getView();
    const auto broken = phazite::test::writeBroken (screen.temp.folder);
    REQUIRE (editor.dropFile (broken));
    screen.waitForInstrument();
    REQUIRE (view.getShown().state == InstrumentInfo::State::failed);

    CHECK (view.getMessage()
           == juce::String ("\"Broken\" couldn't be read: it includes \"parts/missing.sfz\", which isn't there (Broken.sfz, line 2)."));
    CHECK (view.getReloadButton().isShowing());
    CHECK (view.getChooseButton().isShowing());
    CHECK_FALSE (view.getMap().isShowing());
    phazite::test::checkChildrenApart (view);

    // The missing part written, Reload reads it.
    phazite::test::writeTone (broken.getSiblingFile ("a.wav"), 220.0, 0.1);
    phazite::test::writeText (broken.getSiblingFile ("parts/missing.sfz"), "<region> sample=a.wav key=61\n");
    phazite::test::Mouse (view.getReloadButton()).click (view.getReloadButton().getLocalBounds().getCentre());
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            screen.settle();
            return view.getShown().state == InstrumentInfo::State::loaded;
        }));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Broken on the Sampler")); // Reload is no step
    CHECK (view.getShown().regions.size() == 2);
}

TEST_CASE ("The instrument's menu chooses a file, reloads it, shows it in its folder and removes it")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    const auto upright = phazite::test::writeUpright (screen.temp.folder);

    // With none: Choose alone does anything.
    auto menu = editor.getInstrumentMenu();
    REQUIRE (phazite::test::findMenuItem (menu, { "Choose an SFZ File..." }) != nullptr);
    REQUIRE (phazite::test::findMenuItem (menu, { "Reload" }) != nullptr);
    REQUIRE (phazite::test::findMenuItem (menu, { "Remove" }) != nullptr);
    CHECK_FALSE (phazite::test::findMenuItem (menu, { "Reload" })->isEnabled);
    CHECK_FALSE (phazite::test::findMenuItem (menu, { "Remove" })->isEnabled);

    editor.chooseInstrumentFile = [&grand] (std::function<void (const juce::File&)> put) { put (grand); };
    REQUIRE (phazite::test::runMenuItem (menu, { "Choose an SFZ File..." }));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Grand on the Sampler"));
    screen.waitForInstrument();

    // Another chosen in its place; Reload reads it again, no step; Remove takes it off, one step.
    menu = editor.getInstrumentMenu();
    CHECK (phazite::test::findMenuItem (menu, { "Reload" })->isEnabled);
    CHECK (phazite::test::findMenuItem (menu, { "Remove" })->isEnabled);
    auto showsInFolder = false;

    for (juce::PopupMenu::MenuItemIterator items (menu); items.next();)
        showsInFolder = showsInFolder || (items.getItem().text.startsWith ("Show in ") && items.getItem().isEnabled);

    CHECK (showsInFolder);

    editor.chooseInstrumentFile = [&upright] (std::function<void (const juce::File&)> put) { put (upright); };
    REQUIRE (phazite::test::runMenuItem (menu, { "Choose an SFZ File..." }));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Upright on the Sampler"));
    screen.waitForInstrument();
    CHECK (editor.getInstrumentButton().getButtonText() == juce::String ("Upright"));

    const auto read = phazite::countInstrumentFilesRead();
    REQUIRE (phazite::test::runMenuItem (editor.getInstrumentMenu(), { "Reload" }));
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            screen.settle();
            return phazite::countInstrumentFilesRead() > read && screen.getView().getShown().state == InstrumentInfo::State::loaded;
        }));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Upright on the Sampler"));

    REQUIRE (phazite::test::runMenuItem (editor.getInstrumentMenu(), { "Remove" }));
    screen.settle();
    CHECK (screen.describeUndo() == juce::String ("Undo Take the Instrument off the Sampler"));
    CHECK (screen.getView().getShown().state == InstrumentInfo::State::none);
    CHECK (editor.getInstrumentButton().getButtonText() == juce::String ("Choose an SFZ File..."));
}

TEST_CASE ("An SFZ file dropped on the sampler's editor in any mode plays it in Instrument mode; another file is the sound")
{
    Screen screen;
    auto& editor = *screen.editor;
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::classic);
    screen.settle();
    REQUIRE (editor.getSampleView().isShowing());

    // From the browser, onto the drawing.
    phazite::LibraryItem item { .kind = phazite::LibraryItem::Kind::instrumentFile, .name = "Grand", .file = grand };
    auto& drawing = dynamic_cast<juce::DragAndDropTarget&> (editor.getSampleView());
    const juce::DragAndDropTarget::SourceDetails details { phazite::ui::toDragDescription (item), nullptr, {} };
    REQUIRE (drawing.isInterestedInDragSource (details));
    drawing.itemDropped (details);
    CHECK (phazite::ui::wasPlaced (details.description));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Grand on the Sampler"));
    screen.settle();
    CHECK (screen.getView().isShowing());

    // Onto the instrument's part: an SFZ file, or a sound, one at a time.
    auto& part = screen.getView();
    const auto low = grand.getSiblingFile ("samples/low.wav");
    CHECK (part.isInterestedInFileDrag ({ grand.getFullPathName() }));
    CHECK (part.isInterestedInFileDrag ({ low.getFullPathName() }));
    CHECK_FALSE (part.isInterestedInFileDrag ({ grand.getFullPathName(), low.getFullPathName() }));
}

TEST_CASE ("A sound dropped on the sampler's editor in Instrument mode plays in the mode it was in before, or Classic, one undo "
           "step its Undo takes back")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& part = screen.getView();
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    const auto low = grand.getSiblingFile ("samples/low.wav");
    const auto modeIs = [&screen] (Sampler::Mode expected)
    {
        return juce::roundToInt (phazite::makeDeviceHandle (screen.getSong(), screen.sampler).getParameter ("mode").getValue())
               == static_cast<int> (expected);
    };

    const auto dropSound = [&]
    {
        part.fileDragEnter ({ low.getFullPathName() }, 10, 10);
        CHECK (part.isDropping());
        part.filesDropped ({ low.getFullPathName() }, 10, 10);
        CHECK_FALSE (part.isDropping());
        REQUIRE (phazite::test::runTimersUntil (
            [&]
            {
                screen.settle();
                return screen.describeUndo() == juce::String ("Undo Put low on the Sampler");
            }));
    };

    SUBCASE ("The mode before Instrument, when the editor saw it")
    {
        screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::oneShot);
        screen.settle();
        REQUIRE (editor.dropFile (grand));
        screen.settle();
        REQUIRE (modeIs (Sampler::Mode::instrument));

        dropSound();
        CHECK (modeIs (Sampler::Mode::oneShot));
        CHECK (phazite::findSamplerInstrument (screen.getSong(), screen.sampler) == grand); // still named, for Instrument again
        CHECK (editor.getSampleView().isShowing());

        phazite::undo (screen.getSong());
        screen.settle();
        CHECK (modeIs (Sampler::Mode::instrument));
        CHECK (part.isShowing());
    }

    SUBCASE ("Classic, for an editor opened in Instrument mode")
    {
        REQUIRE (modeIs (Sampler::Mode::instrument));
        dropSound();
        CHECK (modeIs (Sampler::Mode::classic));

        phazite::undo (screen.getSong());
        screen.settle();
        CHECK (modeIs (Sampler::Mode::instrument));
    }
}

TEST_CASE ("A file dragged over a loaded instrument's map shows its outline and what dropping does over the map")
{
    Screen screen;
    auto& view = screen.getView();
    const auto grand = phazite::test::writeGrand (screen.temp.folder);
    REQUIRE (screen.editor->dropFile (grand));
    screen.waitForInstrument();
    REQUIRE (view.getMap().isShowing());

    // Pixels inside the map, with and without a file over it.
    const auto mapArea = view.getMap().getBoundsInParent();
    const auto paintMap = [&view, &mapArea] { return view.createComponentSnapshot (mapArea, true, 1.0f); };
    const auto countDiffering = [] (const juce::Image& a, const juce::Image& b)
    {
        auto differing = 0;

        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    ++differing;

        return differing;
    };

    const auto before = paintMap();
    view.fileDragEnter ({ grand.getFullPathName() }, 10, 10);
    REQUIRE (view.isDropping());
    const auto over = paintMap();
    CHECK (countDiffering (before, over) > 100); // the outline along the map's edges and the hint's words in its corner

    // A sound over it says it plays in the instrument's place: other words.
    view.fileDragExit ({});
    view.fileDragEnter ({ grand.getSiblingFile ("samples/low.wav").getFullPathName() }, 10, 10);
    CHECK (countDiffering (over, paintMap()) > 0);

    view.fileDragExit ({});
    CHECK_FALSE (view.isDropping());
    CHECK (countDiffering (before, paintMap()) == 0);

    // What the sampler doesn't take lights up nothing, from Explorer or the browser: a MIDI file, a preset, another file.
    const auto midi = screen.temp.folder.getChildFile ("Riff.mid");
    const auto preset = screen.temp.folder.getChildFile (juce::String ("Lead") + phazite::presetExtension);
    const auto text = screen.temp.folder.getChildFile ("Notes.txt");

    auto& drawing = dynamic_cast<juce::FileDragAndDropTarget&> (screen.editor->getSampleView()); // in the other modes

    for (const auto& file : { midi, preset, text })
    {
        const auto name = file.getFileName().toStdString();
        CAPTURE (name);
        REQUIRE (file.replaceWithText ("not read"));
        CHECK_FALSE (view.isInterestedInFileDrag ({ file.getFullPathName() }));
        CHECK_FALSE (drawing.isInterestedInFileDrag ({ file.getFullPathName() }));
    }

    for (const auto& item : { phazite::LibraryItem { .kind = phazite::LibraryItem::Kind::midi, .name = "Riff", .file = midi },
                              phazite::LibraryItem { .kind = phazite::LibraryItem::Kind::preset, .name = "Lead", .file = preset } })
    {
        const auto name = item.name.toStdString();
        CAPTURE (name);
        const juce::DragAndDropTarget::SourceDetails details { phazite::ui::toDragDescription (item), nullptr, {} };
        CHECK_FALSE (view.isInterestedInDragSource (details));
    }

    CHECK_FALSE (view.isDropping());
    CHECK (countDiffering (before, paintMap()) == 0); // no outline, no words
}

TEST_CASE ("The sampler's editor in Instrument mode fits the default dock at every width, its controls apart and named")
{
    Screen screen;
    auto& editor = *screen.editor;
    auto& view = screen.getView();
    constexpr int dockHeight = 268, thirdOfTheDock = 552 / 3;

    // The controls showing, of every kind (whatever takes the keyboard, and every button, knob, list, text and label), that
    // aren't whole inside what holds them and the editor.
    const auto findCut = [&editor]
    {
        std::vector<juce::Component*> cut;

        for (auto* control : phazite::test::findAll<juce::Component> (editor))
        {
            const auto isControl = control->getWantsKeyboardFocus() || dynamic_cast<juce::Button*> (control) != nullptr
                                   || dynamic_cast<juce::Slider*> (control) != nullptr || dynamic_cast<juce::ComboBox*> (control) != nullptr
                                   || dynamic_cast<juce::TextEditor*> (control) != nullptr
                                   || dynamic_cast<juce::Label*> (control) != nullptr;

            if (! control->isShowing() || ! isControl)
                continue;

            const auto inParent = control->getBoundsInParent();

            if (! control->getParentComponent()->getLocalBounds().contains (inParent)
                || ! editor.getLocalBounds().contains (editor.getLocalArea (control->getParentComponent(), inParent)))
                cut.push_back (control);
        }

        return cut;
    };

    // What is cut a third as wide in Classic mode, on any page, the same components of the same editor: the parts every mode
    // shares (Pitch, Voice, the filter...), which this round doesn't lay out (a known bug: Classic's Loop Start, Loop End and
    // Crossfade, and every mode's Level and Key Tracking, cut at that width).
    std::set<const juce::Component*> cutInClassic;
    juce::StringArray cutInClassicNames;
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::classic);
    screen.settle();
    editor.setSize (thirdOfTheDock, dockHeight);

    for (int page = 0; page < editor.getLayout().getNumPages(); ++page)
    {
        editor.getLayout().showPage (page);

        for (auto* control : findCut())
        {
            cutInClassic.insert (control);
            cutInClassicNames.addIfNotAlreadyThere (control->getTitle());
        }
    }

    MESSAGE ("Cut a third as wide in Classic mode: " << cutInClassicNames.joinIntoString (", ").toStdString());
    screen.song.setParameter (screen.sampler, "mode", (float) Sampler::Mode::instrument);
    screen.settle();

    // At each width, a third of the default dock's to the widest, each page: no scrolling, the parts apart, every control
    // whole inside what holds it and the editor (but what Classic mode cuts too, a third as wide, outside the instrument's
    // part), the instrument's part on one page, the map tall enough to read.
    const auto checkEveryWidth = [&] (const std::string& state)
    {
        CAPTURE (state);

        for (const auto width : { thirdOfTheDock, 552, 760, 1100 })
        {
            CAPTURE (width);
            REQUIRE (editor.getMinimumHeightAtWidth (width) <= dockHeight);
            editor.setSize (width, dockHeight);
            auto viewShown = false;

            for (int page = 0; page < editor.getLayout().getNumPages(); ++page)
            {
                CAPTURE (page);
                editor.getLayout().showPage (page);
                phazite::test::checkChildrenApart (editor);

                if (view.isShowing())
                {
                    viewShown = true;
                    phazite::test::checkChildrenApart (view);

                    if (view.getMap().isShowing())
                        CHECK (view.getMap().getHeight() >= 40);
                }

                for (auto* control : findCut())
                {
                    const auto title = control->getTitle().toStdString();
                    CAPTURE (title);
                    CHECK (width == thirdOfTheDock);
                    CHECK (control != &view);
                    CHECK_FALSE (view.isParentOf (control)); // nothing of the instrument's own part
                    CHECK (cutInClassic.count (control) == 1);
                }
            }

            CHECK (viewShown);
        }
    };

    checkEveryWidth ("none");

    REQUIRE (editor.dropFile (phazite::test::writeBroken (screen.temp.folder)));
    screen.waitForInstrument();
    REQUIRE (view.getShown().state == InstrumentInfo::State::failed);
    checkEveryWidth ("failed");

    {
        SteppedLoads loads;
        REQUIRE (editor.dropFile (phazite::test::writeUpright (screen.temp.folder)));
        screen.settle();
        REQUIRE (view.getShown().state == InstrumentInfo::State::loading);
        checkEveryWidth ("loading");
        loads.letGo();
        screen.waitForInstrument();
    }

    REQUIRE (view.getShown().state == InstrumentInfo::State::loaded);
    checkEveryWidth ("loaded");

    view.openCard();
    REQUIRE (view.isCardOpen());
    checkEveryWidth ("card open");
    view.closeCard();

    // Every control has a name and a hint, the card's too.
    screen.getView().openCard();

    for (auto* button : phazite::test::findAll<juce::Button> (screen.getView()))
    {
        const auto text = button->getButtonText().toStdString();
        CAPTURE (text);
        CHECK (button->getTitle().isNotEmpty());
        CHECK (button->getTooltip().isNotEmpty());
    }

    CHECK (screen.getView().getCard().getTooltip().isNotEmpty());
}

TEST_CASE ("The instrument's part is reached by the keyboard alone: Tab to its line, Enter opens the card, Escape closes it")
{
    Screen screen;
    auto& editor = *screen.editor;
    REQUIRE (editor.dropFile (phazite::test::writeUpright (screen.temp.folder)));
    screen.waitForInstrument();
    auto& view = screen.getView();
    auto& line = view.getLeftOutButton();
    CHECK (line.getWantsKeyboardFocus());

    // From the instrument's button at the editor's top, Tab moves on until the line has the focus.
    editor.getInstrumentButton().grabKeyboardFocus();
    REQUIRE (editor.getInstrumentButton().hasKeyboardFocus (false));

    for (int presses = 0; presses < 60 && ! line.hasKeyboardFocus (false); ++presses)
        screen.window->pressKey (juce::KeyPress (juce::KeyPress::tabKey));

    REQUIRE (line.hasKeyboardFocus (false));
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (view.isCardOpen());
    CHECK (view.getCard().hasKeyboardFocus (true));
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK_FALSE (view.isCardOpen());
}

TEST_CASE ("Each of the instrument part's states paints in each theme")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    Screen screen;
    auto& editor = *screen.editor;
    editor.setSize (552, 268);

    const auto paintAll = [&screen]
    {
        for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::highContrast })
        {
            dynamic_cast<phazite::ui::LookAndFeel&> (juce::LookAndFeel::getDefaultLookAndFeel()).setTheme (theme);
            phazite::ui::refreshTheme (*screen.window);
            const auto picture = screen.window->paintEverything (juce::SoftwareImageType());
            CHECK (picture.isValid());
        }
    };

    paintAll(); // none
    REQUIRE (editor.dropFile (phazite::test::writeBroken (screen.temp.folder)));
    screen.waitForInstrument();
    paintAll(); // failed
    REQUIRE (editor.dropFile (phazite::test::writeUpright (screen.temp.folder)));
    screen.waitForInstrument();
    const auto made = screen.getView().countMapsMade();
    paintAll(); // loaded: the map drawn again for each theme
    CHECK (screen.getView().countMapsMade() > made);
}

TEST_CASE ("An Undo while an instrument loads, or the sampler removed, leaves the editor's part showing nothing of it")
{
    Screen screen;
    auto& editor = *screen.editor;
    SteppedLoads loads;
    REQUIRE (editor.dropFile (phazite::test::writeGrand (screen.temp.folder)));
    screen.settle();
    REQUIRE (screen.getView().getShown().state == InstrumentInfo::State::loading);

    // Undo while it loads: none named, nothing loading.
    phazite::undo (screen.getSong());
    screen.settle();
    CHECK (screen.getView().getShown().state == InstrumentInfo::State::none);
    CHECK (phazite::getInstrumentsLoading (screen.song.context).isEmpty());

    // Again, and the sampler removed: its editor, still there until the dock lets it go, shows none and asks nothing more.
    phazite::redo (screen.getSong());
    screen.settle();
    REQUIRE (screen.getView().getShown().state == InstrumentInfo::State::loading);
    phazite::removeDevice (screen.song.context, screen.sampler);
    phazite::getSession (screen.song.context)->update();
    screen.getView().refresh();
    CHECK (screen.getView().getShown().state == InstrumentInfo::State::none);
    CHECK (phazite::getInstrumentsLoading (screen.song.context).isEmpty());
    loads.letGo();

    for (int i = 0; i < 3; ++i)
    {
        phazite::getSession (screen.song.context)->update();
        screen.getView().refresh();
    }

    CHECK (screen.getView().getShown().state == InstrumentInfo::State::none);
}

TEST_CASE ("Words: an instrument's size, its map and its problems read as sentences")
{
    InstrumentInfo info;
    info.name = "Grand";
    info.file = juce::File::getCurrentWorkingDirectory().getChildFile ("Grand.sfz");
    info.recordings = 96;
    info.bytes = std::int64_t (310) * 1024 * 1024;
    info.regions.resize (412);
    CHECK (phazite::ui::describeInstrumentSize (info) == juce::String ("412 regions, 96 recordings, 310 MB"));

    info.recordings = 1;
    info.bytes = 512 * 1024;
    info.regions.resize (1);
    CHECK (phazite::ui::describeInstrumentSize (info) == juce::String ("1 region, 1 recording, 0.5 MB"));

    info.state = InstrumentInfo::State::failed;
    info.problem = phazite::sfz::Problem::notText;
    CHECK (phazite::ui::describeInstrumentProblem (info)
           == juce::String ("\"Grand\" couldn't be read: it isn't text (it may be another kind of file, or text saved as UTF-16)."));
    info.problem = phazite::sfz::Problem::fileMissing;
    CHECK (phazite::ui::describeInstrumentProblem (info) == juce::String ("\"Grand\" couldn't be read: the file isn't there."));
    info.problem = phazite::sfz::Problem::includeLoop;
    info.problemInclude = "a.sfz";
    info.problemFile = "a.sfz";
    info.problemLine = 3;
    CHECK (phazite::ui::describeInstrumentProblem (info)
           == juce::String ("\"Grand\" couldn't be read: it includes itself, through \"a.sfz\" (a.sfz, line 3)."));

    // The file's own name, which the view reads itself, made fit to show: its bidirectional controls taken out
    // (sfz::makeShowable()), as what the model hands over is already.
    info.problem = phazite::sfz::Problem::notText;
    info.problemInclude = {};
    info.problemFile = {};
    info.problemLine = 3;
    info.file = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (juce::CharPointer_UTF8 ("Gr\xe2\x80\xae"
                                                                                                             "and.sfz")));
    CHECK (phazite::ui::describeInstrumentProblem (info)
           == juce::String ("\"Grand\" couldn't be read: it isn't text (it may be another kind of file, or text saved as UTF-16) "
                            "(Grand.sfz, line 3)."));

    // Counts past a thousand with their thousands apart, as the browser and the settings write them.
    info.regions.resize (4096);
    info.recordings = 1200;
    CHECK (phazite::ui::describeInstrumentSize (info).startsWith ("4,096 regions, 1,200 recordings, "));

    // Nothing left out: no line, no card.
    InstrumentInfo whole;
    CHECK (phazite::ui::describeInstrumentLeftOut (whole).isEmpty());
    CHECK (phazite::ui::describeInstrumentLeftOutCard (whole).isEmpty());

    // The files not found past the first hundred, counted.
    whole.notFound = { "a.wav", "b.wav" };
    whole.notFoundCount = 5;
    whole.leftOutLoading.notFound = 5;
    whole.unread = { { "xfin_lovel", 2 } };
    whole.unreadOthers = 3;
    CHECK (phazite::ui::describeInstrumentLeftOut (whole)
           == juce::String ("4 settings not read, 5 regions left out and 5 files not found"));
    const auto card = phazite::ui::describeInstrumentLeftOutCard (whole);
    CHECK (card.contains ("Settings not read (4)"));
    CHECK (card.contains ("    xfin_lovel, 2 times\n    and 3 more"));
    CHECK (card.contains ("    a.wav\n    b.wav\n    and 3 more"));

    // Read from disk as it plays: what it keeps in memory, then what it reads from disk.
    InstrumentInfo large;
    large.regions.resize (428);
    large.recordings = 226;
    large.bytes = std::int64_t (31) * 1024 * 1024;
    large.recordingsOnDisk = 226;
    large.bytesOnDisk = std::int64_t (74) * 1024 * 1024;
    CHECK (phazite::ui::describeInstrumentSize (large) == juce::String ("428 regions, 226 recordings, 31 MB in memory, 74 MB on disk"));
    CHECK (phazite::ui::describeInstrumentLeftOut (large).isEmpty());

    // The notes the disk cut short and the recordings unreadable as it played, once there are any, each a group of the card.
    large.notesCutShort = 1;
    CHECK (phazite::ui::describeInstrumentLeftOut (large) == juce::String ("1 note cut short"));
    large.notesCutShort = 1200;
    large.recordingsUnreadable = 1;
    CHECK (phazite::ui::describeInstrumentLeftOut (large) == juce::String ("1,200 notes cut short and 1 recording unreadable"));
    const auto played = phazite::ui::describeInstrumentLeftOutCard (large);
    CHECK (played.contains ("Notes cut short (1,200)\nThe disk was late"));
    CHECK (played.contains ("Recordings that couldn't be read (1)\nTheir files were moved"));
    large.recordingsUnreadable = 2;
    CHECK (phazite::ui::describeInstrumentLeftOut (large).endsWith ("2 recordings unreadable"));
}

TEST_CASE ("An instrument read from disk shows what it keeps in memory and reads from disk, and a recording that failed as it "
           "played once it did, asked of the model at the ticks alone")
{
    Screen screen;
    auto& song = screen.getSong();

    // A recording of 3 s, which keeps its head in memory and reads the rest from disk as it plays.
    const auto folder = screen.temp.folder.getChildFile ("Long");
    const auto recording = phazite::test::writeTone (folder.getChildFile ("long.wav"), 220.0, 3.0);
    const auto instrument = phazite::test::writeText (folder.getChildFile ("Long.sfz"),
                                                      "<region> sample=long.wav hikey=60 pitch_keycenter=60 ampeg_release=0.05\n");
    REQUIRE (screen.editor->dropFile (instrument));
    screen.waitForInstrument();
    auto& view = screen.getView();
    REQUIRE (view.getShown().recordingsOnDisk == 1);
    CHECK (view.getSizeText().startsWith ("1 region, 1 recording, "));
    CHECK (view.getSizeText().contains (" in memory, "));
    CHECK (view.getSizeText().endsWith (" on disk"));
    CHECK_FALSE (view.getLeftOutButton().isVisible());

    // At rest the ticks ask nothing more.
    screen.waitForLoadsToEnd();
    const auto asked = view.countAsked();
    screen.settle();
    screen.settle();
    CHECK (view.countAsked() == asked);

    // Its recording deleted, then played past its head: it fails, which a tick shows, with no load moved on.
    REQUIRE (recording.deleteFile());
    const auto clip = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 8.0);
    screen.song.addNote (clip, 60, 0.0, 4.0);
    phazite::getSession (screen.song.context)->update();
    {
        phazite::test::EnginePlayback playback;
        phazite::playOrStop (song);
        playback.play (2.5);
        phazite::playOrStop (song);
    }

    REQUIRE (phazite::getInstrumentInfo (song, screen.sampler).recordingsUnreadable == 1);
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            screen.settle();
            return view.getLeftOutButton().isVisible();
        }));
    CHECK (view.getLeftOutButton().getButtonText() == juce::String ("1 recording unreadable"));
    CHECK (view.getShown().recordingsUnreadable == 1);
    CHECK (view.countAsked() == asked);
    view.openCard();
    CHECK (view.getCard().getText().contains ("Recordings that couldn't be read (1)"));
}

TEST_CASE ("Another project opened while the Devices view shows a sampler's instrument loading takes its editor away, and the load "
           "ends unheard")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    screen.session.askToSave =
        [] (const juce::File&, const juce::String&, std::function<void (phazite::ProjectSession::UnsavedChanges)> answer)
    { answer (phazite::ProjectSession::UnsavedChanges::discard); };

    phazite::test::HeldLoads held;
    const auto grand = phazite::test::writeGrand (screen.temp.folder.getChildFile ("Instruments"));
    const auto sampler = phazite::addInstrumentTrack (screen.session.getContext(), grand, {});
    REQUIRE (sampler.isValid());
    auto& devices = screen.showInDevicesView (sampler);
    const auto editors = phazite::test::findAll<SamplerEditor> (devices);
    REQUIRE (editors.size() == 1);
    const juce::Component::SafePointer<SamplerEditor> editor (editors[0]);
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.entered.load(); }));
    REQUIRE (phazite::test::runTimersUntil (
        [&editor]
        {
            editor->refresh();
            return editor->getInstrumentView().getShown().state == InstrumentInfo::State::loading;
        }));

    // Another project, opened while the load is held.
    juce::File otherFile;

    {
        juce::String error;
        const auto other = phazite::Project::create (screen.temp.folder.getChildFile ("Other"), "Other", error);
        INFO (error.toStdString());
        REQUIRE (other != nullptr);
        otherFile = other->getFile();
    }

    screen.session.openProject (otherFile);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen, &otherFile] { return screen.session.getProject() != nullptr && screen.session.getProject()->getFile() == otherFile; }));
    CHECK ((editor == nullptr || ! editor->isShowing()));

    // The load let go of ends with nothing to tell, and the window paints the new project.
    held.letGo();
    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::countInstrumentLoadsAlive() == 0; }));
    phazite::test::dispatchPendingMessages();
    screen.window.paintEverything();
}